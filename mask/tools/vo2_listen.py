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
    if line.startswith("EV "):
        line = line[3:]
        if not raw and '"breath"' in line:
            return  # one per breath: too chatty, use --raw to see them
        print(line)
        return
    if raw or not line.startswith("{"):
        print(line)
        return
    try:
        m = json.loads(line)
    except ValueError:
        print("?", line)
        return
    g = lambda k, f: format(m[k], f) if k in m else "--"
    print(f"[{m.get('st', '?'):6}] VO2 {g('vo2', '5.0f')} mL/min {g('vo2kg', '5.1f')} mL/kg/min  "
          f"VE {g('ve', '5.1f')}  RER {g('rer', '.2f')}  RF {g('rf', '4.1f')}  VT {g('vt', '.2f')}  "
          f"FeO2 {g('feo2', '5.2f')} %  FeCO2 {g('feco2', '4.2f')} %  O2 {g('o2mv', '.3f')} mV  "
          f"{m.get('msg', '')} {m.get('flags', '')}")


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
