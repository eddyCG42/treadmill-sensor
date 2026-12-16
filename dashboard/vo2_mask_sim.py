#!/usr/bin/env python3
"""
VO2 mask simulator: lets you try the whole dashboard flow (live strip, graded
test, analysis, Nolio prompt) before the mask exists.

It sends one protocol-v1 JSON message per second over UDP, so on the Pi set
"vo2_udp_port": 5005 in ~/treadmill_config.json (restart the server), then:

    python3 vo2_mask_sim.py                       # follows the real belt speed
    python3 vo2_mask_sim.py --speed 10            # fixed speed
    python3 vo2_mask_sim.py --no-co2              # O2-only module

By default it reads the live belt speed from /api/state, so you can walk the
protocol on the real treadmill. The physiology model is deliberately simple:
first-order VO2 kinetics towards the ACSM cost, capped at --vo2max, with
ventilatory thresholds at --sv1 / --sv2 (mL/kg/min).
"""

from __future__ import annotations

import argparse
import json
import math
import random
import socket
import time
import urllib.request


def acsm(kmh: float, grade: float) -> float:
    v = kmh * 1000.0 / 60.0
    return 0.2 * v + 0.9 * v * max(grade, 0.0) / 100.0 + 3.5


class Model:
    def __init__(self, mass=83.7, vo2max=54.0, sv1=38.0, sv2=48.0, co2=True, noise=0.03, seed=None):
        self.mass, self.vo2max, self.sv1, self.sv2 = mass, vo2max, sv1, sv2
        self.co2, self.noise = co2, noise
        self.rel = 5.0
        self.rng = random.Random(seed)

    def step(self, kmh: float, grade: float, dt: float = 1.0) -> dict:
        target = min(acsm(kmh, grade) * 0.95, self.vo2max) if kmh > 0.5 else 5.0
        self.rel += (target - self.rel) * (1 - math.exp(-dt / 30.0))
        n = lambda: 1.0 + self.rng.gauss(0.0, self.noise)
        vo2 = self.rel * self.mass                      # mL/min
        v1 = self.sv1 * self.mass
        vco2 = 0.85 * vo2 if vo2 < v1 else 0.85 * v1 + 1.25 * (vo2 - v1)
        vc2 = 0.85 * v1 + 1.25 * (self.sv2 * self.mass - v1)
        ve = 27.0 * vco2 / 1000.0 if vco2 < vc2 else 27.0 * vc2 / 1000.0 + 50.0 * (vco2 - vc2) / 1000.0
        vo2, vco2, ve = vo2 * n(), vco2 * n(), ve * n()
        msg = {"v": 1, "ve": round(ve, 1), "vo2": round(vo2), "feo2": round(20.93 - 100.0 * (vo2 / 1000.0) / max(ve, 1.0), 2),
               "rf": round(20 + ve / 4), "vt": round(ve / (20 + ve / 4), 2), "bat": 90, "st": "ok"}
        if self.co2:
            msg.update({"vco2": round(vco2), "rer": round(vco2 / vo2, 2),
                        "feco2": round(100 * vco2 / 1000 / max(ve, 1), 2)})
        return msg


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--host", default="127.0.0.1")
    ap.add_argument("--port", type=int, default=5005)
    ap.add_argument("--api", default="http://127.0.0.1:8080/api/state")
    ap.add_argument("--speed", type=float, default=None, help="fixed km/h instead of the belt")
    ap.add_argument("--grade", type=float, default=1.0)
    ap.add_argument("--mass", type=float, default=83.7)
    ap.add_argument("--vo2max", type=float, default=54.0)
    ap.add_argument("--sv1", type=float, default=38.0)
    ap.add_argument("--sv2", type=float, default=48.0)
    ap.add_argument("--no-co2", action="store_true")
    a = ap.parse_args()

    model = Model(a.mass, a.vo2max, a.sv1, a.sv2, co2=not a.no_co2)
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    seq = 0
    while True:
        kmh, grade = a.speed, a.grade
        if kmh is None:
            try:
                with urllib.request.urlopen(a.api, timeout=1) as r:
                    st = json.loads(r.read())
                kmh, grade = st.get("live_speed", 0.0), st.get("live_incline", a.grade)
            except Exception:
                kmh = 0.0
        msg = model.step(kmh, grade)
        msg["seq"] = seq
        seq += 1
        sock.sendto(json.dumps(msg).encode(), (a.host, a.port))
        print(f"{kmh:5.1f} km/h  VO2 {msg['vo2'] / a.mass:5.1f}  VE {msg['ve']:5.1f}  RER {msg.get('rer', '--')}")
        time.sleep(1.0)


if __name__ == "__main__":
    main()
