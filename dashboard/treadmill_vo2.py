#!/usr/bin/env python3
"""
VO2 mask link for the treadmill dashboard.

The mask's ESP32 does the gas-exchange maths itself (flow integration, O2/CO2
fractions, Haldane, STPD/BTPS). The Pi only receives one small JSON summary
per second, keeps the latest values, and hands them to the 1 Hz tick for the
CSV and the dashboard. Nothing here is heavier than the HR thread.

Transport (same message format either way, one JSON object per line):

  * USB serial, the default (mixing chamber at the treadmill, ESP32 plugged
    into the Pi): newline-terminated JSON lines on the first Espressif CDC
    port (VID 0x303A). Commands are written back as lines.
  * UDP on the LAN, off unless `vo2_udp_port` > 0 in the config (kept for a
    Wi-Fi module later). Commands go to the sender's IP, port 5008.

Message, protocol v1 (unknown keys ignored, every value optional but `v`):

  {"v":1, "seq":123,
   "ve":   62.4,   # minute ventilation, L/min BTPS
   "vo2":  3120,   # mL/min STPD
   "vco2": 2950,   # mL/min STPD (absent when no CO2 sensor)
   "rer":  0.95,
   "feo2": 16.80,  # mixed expired O2, %
   "feco2": 3.95,  # mixed expired CO2, %
   "rf":   38,     # breaths/min
   "vt":   1.64,   # tidal volume, L
   "bat":  82,     # battery, %
   "st":   "ok",   # warmup | cal | ok | leak | err
   "msg":  "",     # short human text for st=err/leak/cal
   "leak": null}   # last leak-test result: true = sealed, false = leaking

Commands sent to the mask (plain text, see mask/PROTOCOL.md): `CAL_O2`,
`LEAK_TEST`, `PING` (every 10 s: without it the mask starts its stand-alone
Wi-Fi after 60 s), `time <epoch>` and `mass <kg>` on connect, and
`start` / `stop` / `mark <text>` for the mask's own recording.
Lines that are not JSON (`EV {...}` events, `$PONG`) are ignored.
"""

from __future__ import annotations

import ipaddress
import json
import re
import logging
import math
import socket
import threading
import time
from collections import deque
from typing import Any, Callable, Optional

LOGGER = logging.getLogger("treadmill_vo2")

ESPRESSIF_USB_VID = 0x303A
STALE_AFTER_S = 3.0
MAX_DATAGRAM = 1024
SMOOTH_WINDOW_S = 15.0   # live display only; the CSV keeps the raw 1 Hz values

# field -> (min, max). Anything outside is dropped (sensor glitch / bad packet).
FIELD_RANGES = {
    "ve": (0.0, 300.0),
    "vo2": (0.0, 8000.0),
    "vco2": (0.0, 9000.0),
    "rer": (0.4, 2.0),
    "feo2": (10.0, 21.5),
    "feco2": (0.0, 10.0),
    "rf": (0.0, 120.0),
    "vt": (0.0, 6.0),
    "bat": (0.0, 100.0),
}
STATES = {"warmup", "cal", "ok", "leak", "err"}
# Commands the firmware accepts (mask/PROTOCOL.md). Anything else is refused
# here so a bad string can never reach the mask.
COMMAND_RE = re.compile(
    r"^(CAL_O2|LEAK_TEST|PING|start|stop|time \d{9,11}|mass \d{2,3}(\.\d)?"
    r"|mark [\w .,/:%+\-]{0,40})$")
MASK_UDP_CMD_PORT = 5008   # the mask listens for commands here (not the source port)
KEEPALIVE_S = 10.0   # firmware starts its stand-alone Wi-Fi after 60 s without a command


def parse_message(payload: bytes | str) -> Optional[dict[str, Any]]:
    """Validate one mask message. Returns the clean dict or None."""
    try:
        if isinstance(payload, bytes):
            payload = payload.decode("utf-8", errors="strict")
        obj = json.loads(payload)
    except (UnicodeDecodeError, ValueError):
        return None
    if not isinstance(obj, dict) or obj.get("v") != 1:
        return None
    out: dict[str, Any] = {}
    for key, (lo, hi) in FIELD_RANGES.items():
        val = obj.get(key)
        if isinstance(val, bool) or not isinstance(val, (int, float)):
            continue
        val = float(val)
        if math.isfinite(val) and lo <= val <= hi:
            out[key] = val
    if "rer" not in out and out.get("vo2", 0) > 0 and "vco2" in out:
        rer = out["vco2"] / out["vo2"]
        if 0.4 <= rer <= 2.0:
            out["rer"] = rer
    seq = obj.get("seq")
    if isinstance(seq, int) and not isinstance(seq, bool):
        out["seq"] = seq
    st = obj.get("st")
    out["st"] = st if st in STATES else "ok"
    msg = obj.get("msg")
    out["msg"] = msg[:60] if isinstance(msg, str) else ""
    leak = obj.get("leak")
    if isinstance(leak, bool):
        out["leak"] = leak
    return out


class Vo2Link:
    """Latest mask values + a short window for the live display."""

    def __init__(self) -> None:
        self._lock = threading.Lock()
        self._last: dict[str, Any] = {}
        self._last_t = 0.0             # monotonic
        self._window: deque = deque()  # (t, vo2, ve, rer)
        self._transport = ""
        self._peer: Optional[tuple[str, int]] = None
        self._sock: Optional[socket.socket] = None
        self._serial = None
        self._serial_lock = threading.Lock()
        self.packets = 0
        self.rejected = 0
        self.mass_provider: Callable[[], float] = lambda: 0.0

    # ---------------------------------------------------------------- input
    def feed(self, payload: bytes | str, transport: str,
             peer: Optional[tuple[str, int]] = None) -> bool:
        msg = parse_message(payload)
        now = time.monotonic()
        with self._lock:
            if msg is None:
                self.rejected += 1
                return False
            self.packets += 1
            self._last = msg
            self._last_t = now
            self._transport = transport
            if peer is not None:
                self._peer = peer
            if msg.get("vo2", 0) > 0:
                self._window.append((now, msg["vo2"], msg.get("ve", 0.0), msg.get("rer", 0.0)))
            while self._window and now - self._window[0][0] > SMOOTH_WINDOW_S:
                self._window.popleft()
        return True

    # --------------------------------------------------------------- output
    def get(self) -> dict[str, Any]:
        """Snapshot for the tick / dashboard. `fresh` = a packet < 3 s old."""
        now = time.monotonic()
        with self._lock:
            age = now - self._last_t if self._last_t else 1e9
            fresh = age <= STALE_AFTER_S
            data = dict(self._last) if fresh else {}
            win = [w for w in self._window if now - w[0] <= SMOOTH_WINDOW_S]
            smooth = {}
            if fresh and win:
                n = len(win)
                smooth = {
                    "vo2_s": sum(w[1] for w in win) / n,
                    "ve_s": sum(w[2] for w in win) / n,
                }
                rers = [w[3] for w in win if w[3] > 0]
                if rers:
                    smooth["rer_s"] = sum(rers) / len(rers)
            return {
                "connected": fresh,
                "age_s": round(min(age, 9999.0), 1),
                "transport": self._transport if fresh else "",
                "packets": self.packets,
                **data,
                **smooth,
            }

    # ------------------------------------------------------------- commands
    def send_command(self, cmd: str) -> bool:
        if not COMMAND_RE.fullmatch(cmd):
            return False
        line = (cmd + "\n").encode("ascii")
        with self._lock:
            transport, peer, sock = self._transport, self._peer, self._sock
        if transport == "serial":
            with self._serial_lock:
                sp = self._serial
                if sp is None:
                    return False
                try:
                    sp.write(line)
                    return True
                except Exception:
                    LOGGER.warning("VO2 serial write failed", exc_info=True)
                    return False
        if transport == "udp" and sock is not None and peer is not None:
            try:
                sock.sendto(line, (peer[0], MASK_UDP_CMD_PORT))
                return True
            except OSError:
                LOGGER.warning("VO2 UDP send failed", exc_info=True)
        return False

    # ------------------------------------------------------------ transports
    def run_udp(self, port: int, allow: Callable[[str], bool]) -> None:
        while True:
            try:
                sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
                sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
                sock.bind(("0.0.0.0", port))
                sock.settimeout(2.0)
                with self._lock:
                    self._sock = sock
                LOGGER.info("VO2 mask: listening on UDP %d", port)
                while True:
                    try:
                        data, addr = sock.recvfrom(MAX_DATAGRAM)
                    except socket.timeout:
                        continue
                    if not allow(addr[0]):
                        continue
                    self.feed(data, "udp", addr)
            except Exception:
                LOGGER.warning("VO2 UDP listener failed, retrying", exc_info=True)
                time.sleep(5)

    def run_serial(self, baud: int = 115200) -> None:
        try:
            import serial  # type: ignore
            from serial.tools import list_ports  # type: ignore
        except ImportError:
            LOGGER.info("pyserial missing: VO2 serial transport disabled")
            return
        while True:
            port = None
            for p in list_ports.comports():
                if getattr(p, "vid", None) == ESPRESSIF_USB_VID:
                    port = p.device
                    break
            if not port:
                time.sleep(3)
                continue
            try:
                sp = serial.Serial(port, baud, timeout=1, write_timeout=0.5)
                with self._serial_lock:
                    self._serial = sp
                LOGGER.info("VO2 mask: serial on %s", port)
                self._hello(sp)
                last_ping = time.monotonic()
                buf = b""
                while True:
                    if time.monotonic() - last_ping >= KEEPALIVE_S:
                        self._write(sp, "PING")
                        last_ping = time.monotonic()
                    chunk = sp.read(sp.in_waiting or 1)
                    if not chunk:
                        continue
                    buf += chunk
                    while b"\n" in buf:
                        line, buf = buf.split(b"\n", 1)
                        line = line.strip()
                        if line.startswith(b"{"):
                            self.feed(line, "serial")
                    if len(buf) > 4096:
                        buf = b""
            except Exception:
                LOGGER.info("VO2 serial link closed (%s)", port, exc_info=True)
            with self._serial_lock:
                try:
                    if self._serial:
                        self._serial.close()
                except Exception:
                    pass
                self._serial = None
            time.sleep(2)


    def _write(self, sp, cmd: str) -> None:
        with self._serial_lock:
            sp.write((cmd + "\n").encode("ascii"))

    def _hello(self, sp) -> None:
        """On every (re)connect: clock and body mass for the mask's own files."""
        self._write(sp, "PING")
        if time.time() > 1700000000:            # NTP synced
            self._write(sp, f"time {int(time.time())}")
        mass = self.mass_provider()
        if 30.0 <= mass <= 200.0:
            self._write(sp, f"mass {mass:.1f}")


def lan_only(ip: str) -> bool:
    """Accept datagrams from loopback / private LAN only."""
    try:
        addr = ipaddress.ip_address(ip)
    except ValueError:
        return False
    return addr.is_loopback or addr.is_private or addr.is_link_local


vo2_link = Vo2Link()


def start_vo2_link(udp_port: int = 0) -> None:
    if udp_port > 0:
        threading.Thread(target=vo2_link.run_udp, args=(udp_port, lan_only),
                         name="vo2-udp", daemon=True).start()
    threading.Thread(target=vo2_link.run_serial, name="vo2-serial",
                     daemon=True).start()


def get_vo2() -> dict[str, Any]:
    return vo2_link.get()
