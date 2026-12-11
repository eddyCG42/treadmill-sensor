"""VO2 mask link + analysis tests (stdlib only).

    cd dashboard && python3 -m unittest discover -s tests -v
"""

import csv
import os
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))

import treadmill_vo2 as link  # noqa: E402
import treadmill_vo2_analysis as an  # noqa: E402
from vo2_mask_sim import Model  # noqa: E402

MASS = 83.7


def graded_test_rows(co2=True, seed=1, warm=300, top=16.0):
    """1 Hz rows of a full graded test: warm-up at 7 km/h, then 8 km/h
    +0.5 km/h per minute, 1 % grade, until `top`."""
    m = Model(MASS, 54.0, 38.0, 48.0, co2=co2, seed=seed)
    rows, t = [], 0
    while True:
        if t < warm:
            speed, stage = 7.0, 0
        else:
            k = (t - warm) // 60
            speed, stage = 8.0 + 0.5 * k, k + 1
            if speed > top:
                break
        msg = m.step(speed, 1.0)
        rows.append({"t": float(t), "speed": speed, "grade": 1.0,
                     "hr": min(198.0, 60 + 138 * m.rel / 54.0), "stage": float(stage),
                     "vo2": msg["vo2"], "vco2": msg.get("vco2", 0.0),
                     "ve": msg["ve"], "rer": msg.get("rer", 0.0)})
        t += 1
    return rows


class ParseTests(unittest.TestCase):
    def test_valid(self):
        m = link.parse_message(b'{"v":1,"vo2":3000,"vco2":2850,"ve":70,"st":"ok"}')
        self.assertEqual(m["vo2"], 3000.0)
        self.assertAlmostEqual(m["rer"], 0.95)

    def test_rejects(self):
        self.assertIsNone(link.parse_message(b"not json"))
        self.assertIsNone(link.parse_message(b'{"v":2,"vo2":1}'))
        m = link.parse_message(b'{"v":1,"vo2":1e9,"ve":true,"st":"weird"}')
        self.assertNotIn("vo2", m)
        self.assertNotIn("ve", m)
        self.assertEqual(m["st"], "ok")

    def test_link_window(self):
        lk = link.Vo2Link()
        for v in (3000, 3100, 3200):
            lk.feed(('{"v":1,"vo2":%d,"ve":60}' % v).encode(), "serial")
        g = lk.get()
        self.assertTrue(g["connected"])
        self.assertAlmostEqual(g["vo2_s"], 3100)
        self.assertFalse(lk.send_command("REBOOT"))
        self.assertFalse(lk.send_command("mass 83.7\nCAL_O2"))

    def test_hello_on_connect(self):
        class FakePort:
            def __init__(self):
                self.out = []
            def write(self, b):
                self.out.append(b.decode())
        lk = link.Vo2Link()
        lk.mass_provider = lambda: 83.7
        sp = FakePort()
        lk._hello(sp)
        self.assertEqual(sp.out[0], "PING\n")
        self.assertIn("mass 83.7\n", sp.out)
        self.assertTrue(any(x.startswith("time ") for x in sp.out))
        # Non-JSON lines from the firmware (events, pong) are ignored.
        self.assertIsNone(link.parse_message(b'EV {"type":"mark"}'))


class AnalysisTests(unittest.TestCase):
    def test_graded_with_co2(self):
        r = an.analyse(graded_test_rows(), MASS, 198, "test", 300)
        self.assertTrue(r["ok"])
        self.assertAlmostEqual(r["vo2peak_rel"], 54.0, delta=2.0)
        self.assertTrue(r["criteria"]["plateau"])
        self.assertTrue(r["maximal"])
        self.assertAlmostEqual(r["sv1"]["vo2_rel"], 38.0, delta=4.0)
        self.assertAlmostEqual(r["sv2"]["vo2_rel"], 48.0, delta=4.0)
        self.assertLess(r["sv1"]["hr"], r["sv2"]["hr"])
        self.assertEqual(len(r["zones"]), 3)

    def test_graded_o2_only(self):
        r = an.analyse(graded_test_rows(co2=False), MASS, 198, "test", 300)
        self.assertFalse(r["has_co2"])
        self.assertIsNone(r["criteria"]["rer"])
        self.assertIsNotNone(r["sv1"])
        self.assertIsNotNone(r["sv2"])
        self.assertAlmostEqual(r["sv1"]["vo2_rel"], 38.0, delta=6.0)
        self.assertAlmostEqual(r["sv2"]["vo2_rel"], 48.0, delta=6.0)

    def test_steady_run_economy(self):
        m = Model(MASS, 54.0, 38.0, 48.0, seed=3)
        rows = []
        for t in range(900):
            msg = m.step(11.0, 1.0)
            rows.append({"t": float(t), "speed": 11.0, "grade": 1.0, "hr": 150.0, "stage": 0.0,
                         "vo2": msg["vo2"], "vco2": msg["vco2"], "ve": msg["ve"], "rer": msg["rer"]})
        r = an.analyse(rows, MASS, 198, "suivi")
        self.assertEqual(len(r["steady"]), 1)
        seg = r["steady"][0]
        expected = an.acsm_vo2(11.0, 1.0) * 0.95
        self.assertAlmostEqual(seg["vo2_rel"], expected, delta=1.5)
        self.assertAlmostEqual(seg["economy_ml_kg_km"], expected * 60 / 11.0, delta=10)
        self.assertNotIn("sv1", r)

    def test_too_short(self):
        r = an.analyse(graded_test_rows()[:30], MASS, 198, "test")
        self.assertFalse(r["ok"])

    def test_csv_roundtrip(self):
        rows = graded_test_rows()
        with tempfile.TemporaryDirectory() as d:
            path = os.path.join(d, "run_20261211_180000.csv")
            with open(path, "w", newline="") as f:
                w = csv.writer(f)
                w.writerow(["elapsed_s", "speed_corr_kmh", "inclin_corr", "heart_rate", "stage",
                            "ve", "vo2", "vco2", "rer"])
                for r in rows:
                    w.writerow([r["t"], r["speed"], r["grade"], int(r["hr"]), int(r["stage"]),
                                r["ve"], r["vo2"], r["vco2"], r["rer"]])
                w.writerow([len(rows), 0, 0, 0, 0, "", "", "", ""])  # mask off at the end
            res = an.analyse_file(path, MASS, 198, "test", 300)
        self.assertTrue(res["maximal"])
        self.assertEqual(res["csv"], "run_20261211_180000.csv")


if __name__ == "__main__":
    unittest.main()
