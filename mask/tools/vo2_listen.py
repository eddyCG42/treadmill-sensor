#!/usr/bin/env python3
"""Show the VO2 mask stream for bench tests.

    python3 vo2_listen.py /dev/ttyACM1        # USB serial (needs pyserial)
    python3 vo2_listen.py udp                 # UDP on port 5007
    python3 vo2_listen.py /dev/ttyACM1 --raw  # every line as received

Type a command (e.g. `status`, `cal o2`) and Enter to send it (serial only).
"""
import json
import socket
import sys
import threading


def show(line, raw):
    line = line.strip()
    if not line:
        return
    if raw or not line.startswith("{"):
        print(line)
        return
    try:
        m = json.loads(line)
    except ValueError:
        print("?", line)
        return
    t = m.get("type")
    if t == "vo2":
        ok = "OK " if m.get("valid") else "-- "
        print(f"{ok}VO2 {m['vo2']:5.0f} mL/min {m['vo2kg']:5.1f} mL/kg/min  VE {m['ve']:5.1f}  "
              f"RER {m['rer']:.2f}  RF {m['rf']:4.1f}  VT {m['vt']:.2f}  "
              f"FeO2 {m['feo2']*100:5.2f}  FeCO2 {m['feco2']*100:4.2f}  O2 {m['o2mv']:.3f} mV  "
              f"{m.get('flags', '')}")
    elif t == "breath":
        pass  # one per breath: too chatty, use --raw to see them
    else:
        print(line)


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return
    raw = "--raw" in sys.argv
    if sys.argv[1] == "udp":
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.bind(("", 5007))
        while True:
            data, _ = s.recvfrom(2048)
            show(data.decode(errors="replace"), raw)
    import serial  # pyserial
    port = serial.Serial(sys.argv[1], 115200, timeout=1)

    def reader():
        while True:
            show(port.readline().decode(errors="replace"), raw)

    threading.Thread(target=reader, daemon=True).start()
    port.write(b"hello\n")
    for cmd in sys.stdin:
        port.write(cmd.strip().encode() + b"\n")


if __name__ == "__main__":
    main()
