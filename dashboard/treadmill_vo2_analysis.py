#!/usr/bin/env python3
"""
Post-run VO2 analysis (pure standard library, runs once after Save).

Input is the run CSV written by the dashboard (1 Hz rows with speed, grade,
heart rate and the mask columns). Output is one JSON-able dict:

  * VO2max / VO2peak = best 30 s rolling mean, with the classic criteria
    (VO2 plateau between the last two stages, HR near HRmax, RER >= 1.10).
  * Ventilatory thresholds on 10 s bins:
      - with CO2: SV1 = V-slope breakpoint (VCO2 vs VO2),
                  SV2 = respiratory compensation (VE vs VCO2 breakpoint);
      - O2 only : SV1 / SV2 = the two breakpoints of VE vs VO2.
    Each threshold is reported with HR, speed, pace, VO2 and %VO2max.
  * ACSM running equation cross-check (calibration sanity check).
  * Steady-state segments (casual runs): VO2, HR and running economy
    in mL/kg/km.

Breakpoints are found by exhaustive piecewise-linear fitting using prefix
sums, so each candidate split costs O(1): ~100 bins x 3 segments stays well
under a second on a Pi 3B+.
"""

from __future__ import annotations

import csv
import math
from typing import Any, Optional

BIN_S = 10
ROLL_S = 30
MIN_SEG_BINS = 3
PLATEAU_REL = 2.1          # mL/kg/min: classic Taylor plateau criterion
RER_CRITERION = 1.10
HR_MARGIN = 10             # bpm below HRmax still counts as "maximal"
ACSM_TOLERANCE = 0.10


def _f(row: dict, key: str) -> float:
    try:
        v = float(row.get(key) or 0.0)
    except (TypeError, ValueError):
        return 0.0
    return v if math.isfinite(v) else 0.0


def load_rows(path: str) -> list[dict[str, float]]:
    rows = []
    with open(path, "r", encoding="utf-8") as f:
        for r in csv.DictReader(f):
            rows.append({
                "t": _f(r, "elapsed_s"),
                "speed": _f(r, "speed_corr_kmh"),
                "grade": _f(r, "inclin_corr"),
                "hr": _f(r, "heart_rate"),
                "stage": _f(r, "stage"),
                "vo2": _f(r, "vo2"),
                "vco2": _f(r, "vco2"),
                "ve": _f(r, "ve"),
                "rer": _f(r, "rer"),
            })
    return rows


# ------------------------------------------------------------------ helpers

def _mean(vals: list[float]) -> float:
    return sum(vals) / len(vals) if vals else 0.0


def pace_str(kmh: float) -> str:
    if kmh <= 0.5:
        return "--:--"
    sec = round(3600.0 / kmh)
    return f"{sec // 60}:{sec % 60:02d}"


def acsm_vo2(kmh: float, grade_pct: float) -> float:
    """ACSM running equation, mL/kg/min."""
    v = kmh * 1000.0 / 60.0
    return 0.2 * v + 0.9 * v * max(grade_pct, 0.0) / 100.0 + 3.5


def bin_rows(rows: list[dict], width: int = BIN_S) -> list[dict[str, float]]:
    bins: dict[int, list[dict]] = {}
    for r in rows:
        bins.setdefault(int(r["t"] // width), []).append(r)
    out = []
    for k in sorted(bins):
        rs = bins[k]
        gas = [r for r in rs if r["vo2"] > 0]
        if len(gas) < width // 2:
            continue
        hrs = [r["hr"] for r in rs if r["hr"] > 0]
        co2 = [r["vco2"] for r in gas if r["vco2"] > 0]
        out.append({
            "t": (k + 0.5) * width,
            "speed": _mean([r["speed"] for r in rs]),
            "grade": _mean([r["grade"] for r in rs]),
            "hr": _mean(hrs),
            "stage": max(r["stage"] for r in rs),
            "vo2": _mean([r["vo2"] for r in gas]),
            "vco2": _mean(co2),
            "ve": _mean([r["ve"] for r in gas]),
        })
    return out


class _Prefix:
    """Prefix sums so the least-squares SSE of any slice is O(1)."""

    def __init__(self, xs: list[float], ys: list[float]) -> None:
        self.n = [0]
        self.sx = [0.0]
        self.sy = [0.0]
        self.sxx = [0.0]
        self.sxy = [0.0]
        self.syy = [0.0]
        for x, y in zip(xs, ys):
            self.n.append(self.n[-1] + 1)
            self.sx.append(self.sx[-1] + x)
            self.sy.append(self.sy[-1] + y)
            self.sxx.append(self.sxx[-1] + x * x)
            self.sxy.append(self.sxy[-1] + x * y)
            self.syy.append(self.syy[-1] + y * y)

    def fit(self, i: int, j: int) -> tuple[float, float]:
        """(slope, sse) of the regression over points [i, j)."""
        n = self.n[j] - self.n[i]
        sx = self.sx[j] - self.sx[i]
        sy = self.sy[j] - self.sy[i]
        sxx = self.sxx[j] - self.sxx[i]
        sxy = self.sxy[j] - self.sxy[i]
        syy = self.syy[j] - self.syy[i]
        dxx = sxx - sx * sx / n
        dyy = syy - sy * sy / n
        dxy = sxy - sx * sy / n
        if dxx <= 1e-12:
            return 0.0, max(dyy, 0.0)
        slope = dxy / dxx
        return slope, max(dyy - slope * dxy, 0.0)


def breakpoints(xs: list[float], ys: list[float], segments: int) -> Optional[list[int]]:
    """Indices where segments 2.. start, for the best piecewise-linear fit with
    slopes increasing segment to segment (ventilation only ever steepens)."""
    n = len(xs)
    m = MIN_SEG_BINS
    if n < segments * m:
        return None
    p = _Prefix(xs, ys)
    best: Optional[tuple[float, list[int]]] = None
    if segments == 2:
        for a in range(m, n - m + 1):
            s1, e1 = p.fit(0, a)
            s2, e2 = p.fit(a, n)
            if s2 > s1 and (best is None or e1 + e2 < best[0]):
                best = (e1 + e2, [a])
    elif segments == 3:
        for a in range(m, n - 2 * m + 1):
            s1, e1 = p.fit(0, a)
            for b in range(a + m, n - m + 1):
                s2, e2 = p.fit(a, b)
                if s2 <= s1:
                    continue
                s3, e3 = p.fit(b, n)
                if s3 > s2 and (best is None or e1 + e2 + e3 < best[0]):
                    best = (e1 + e2 + e3, [a, b])
    return best[1] if best else None


def rolling_peak(rows: list[dict], key: str, width: int = ROLL_S) -> tuple[float, float]:
    """(best mean of `key` over `width` s, time at end of that window)."""
    best, best_t = 0.0, 0.0
    window: list[tuple[float, float]] = []
    total = 0.0
    for r in rows:
        if r[key] <= 0:
            continue
        window.append((r["t"], r[key]))
        total += r[key]
        while window and r["t"] - window[0][0] >= width:
            total -= window.pop(0)[1]
        if len(window) >= width * 0.8:
            mean = total / len(window)
            if mean > best:
                best, best_t = mean, r["t"]
    return best, best_t


def _point(b: dict, mass: float, vo2max_rel: float) -> dict[str, Any]:
    rel = b["vo2"] / mass
    return {
        "t_s": round(b["t"]),
        "hr": round(b["hr"]),
        "speed_kmh": round(b["speed"], 1),
        "pace": pace_str(b["speed"]),
        "grade_pct": round(b["grade"], 1),
        "vo2_rel": round(rel, 1),
        "pct_vo2max": round(100.0 * rel / vo2max_rel) if vo2max_rel else 0,
    }


def steady_segments(rows: list[dict], mass: float, min_s: int = 180,
                    settle_s: int = 120) -> list[dict[str, Any]]:
    """Constant speed/grade stretches; values over the part after `settle_s`."""
    segs = []
    start = 0
    for i in range(1, len(rows) + 1):
        end_seg = i == len(rows)
        if not end_seg:
            r0, r = rows[start], rows[i]
            end_seg = abs(r["speed"] - r0["speed"]) > 0.25 or abs(r["grade"] - r0["grade"]) > 0.6
        if not end_seg:
            continue
        seg = rows[start:i]
        start = i
        if not seg or seg[-1]["t"] - seg[0]["t"] < min_s or seg[0]["speed"] < 4.0:
            continue
        tail = [r for r in seg if r["t"] - seg[0]["t"] >= settle_s and r["vo2"] > 0]
        if len(tail) < 30:
            continue
        speed = _mean([r["speed"] for r in tail])
        grade = _mean([r["grade"] for r in tail])
        rel = _mean([r["vo2"] for r in tail]) / mass
        hrs = [r["hr"] for r in tail if r["hr"] > 0]
        rers = [r["rer"] for r in tail if r["rer"] > 0]
        segs.append({
            "t_start_s": round(seg[0]["t"]),
            "duration_s": round(seg[-1]["t"] - seg[0]["t"]),
            "speed_kmh": round(speed, 1),
            "pace": pace_str(speed),
            "grade_pct": round(grade, 1),
            "vo2_rel": round(rel, 1),
            "hr": round(_mean(hrs)) if hrs else 0,
            "rer": round(_mean(rers), 2) if rers else None,
            "economy_ml_kg_km": round(rel * 60.0 / speed) if speed > 0 else 0,
            "acsm_ratio": round(rel / acsm_vo2(speed, grade), 2),
        })
    return segs


# --------------------------------------------------------------------- main

def analyse(rows: list[dict], mass_kg: float, hr_max: float,
            kind: str = "suivi", warmup_s: float = 0.0) -> dict[str, Any]:
    gas_rows = [r for r in rows if r["vo2"] > 0]
    res: dict[str, Any] = {"kind": kind, "mass_kg": mass_kg, "ok": False}
    if len(gas_rows) < 60:
        res["error"] = "Moins d'une minute de données du masque"
        return res
    has_co2 = sum(1 for r in gas_rows if r["vco2"] > 0) > 0.8 * len(gas_rows)
    res["has_co2"] = has_co2

    peak_vo2, peak_t = rolling_peak(rows, "vo2")
    peak_rel = peak_vo2 / mass_kg
    peak_hr = max((r["hr"] for r in rows), default=0.0)
    rer_peak = rolling_peak(rows, "rer")[0] if has_co2 else 0.0
    ve_peak = rolling_peak(rows, "ve")[0]
    res.update({
        "ok": True,
        "vo2peak_ml_min": round(peak_vo2),
        "vo2peak_rel": round(peak_rel, 1),
        "vo2peak_t_s": round(peak_t),
        "hr_peak": round(peak_hr),
        "ve_peak": round(ve_peak, 1),
        "rer_peak": round(rer_peak, 2) if has_co2 else None,
    })

    bins = bin_rows(rows)
    # ACSM cross-check: only running bins (walking does not fit the equation).
    ratios = [b["vo2"] / mass_kg / acsm_vo2(b["speed"], b["grade"])
              for b in bins if b["speed"] >= 7.5]
    if ratios:
        ratios.sort()
        med = ratios[len(ratios) // 2]
        res["acsm_ratio"] = round(med, 2)
        res["acsm_warning"] = abs(med - 1.0) > ACSM_TOLERANCE

    res["steady"] = steady_segments(rows, mass_kg)

    # Compact series for the result chart (10 s bins).
    res["series"] = [[round(b["t"]), round(b["vo2"] / mass_kg, 1), round(b["ve"], 1),
                      round(b["hr"]), round(b["speed"], 1)] for b in bins]

    if kind != "test":
        return res

    # ---- maximal-test criteria
    stage_means: dict[int, list[float]] = {}
    stage_end: dict[int, float] = {}
    for r in gas_rows:
        s = int(r["stage"])
        if s >= 1:
            stage_end[s] = max(stage_end.get(s, 0.0), r["t"])
    for r in gas_rows:
        s = int(r["stage"])
        if s >= 1 and stage_end[s] - r["t"] < 30:
            stage_means.setdefault(s, []).append(r["vo2"])
    full = [s for s in sorted(stage_means) if len(stage_means[s]) >= 20]
    plateau = None
    if len(full) >= 2:
        delta = (_mean(stage_means[full[-1]]) - _mean(stage_means[full[-2]])) / mass_kg
        plateau = delta < PLATEAU_REL
        res["plateau_delta_rel"] = round(delta, 1)
    criteria = {
        "plateau": plateau,
        "hr": peak_hr >= hr_max - HR_MARGIN if hr_max else None,
        "rer": rer_peak >= RER_CRITERION if has_co2 else None,
    }
    res["criteria"] = criteria
    met = sum(1 for v in criteria.values() if v)
    res["maximal"] = met >= 2
    res["vo2max_rel"] = round(peak_rel, 1) if res["maximal"] else None
    res["stages_completed"] = len(full)
    last = max(stage_end) if stage_end else 0
    res["last_stage_speed_kmh"] = round(_mean([r["speed"] for r in gas_rows if int(r["stage"]) == last]), 1) if last else 0

    # ---- ventilatory thresholds (test part only, up to the VO2 peak)
    tb = [b for b in bins if b["t"] >= warmup_s and b["t"] <= peak_t + BIN_S]
    sv1 = sv2 = None
    method = ""
    if has_co2 and len(tb) >= 4 * MIN_SEG_BINS:
        bp1 = breakpoints([b["vo2"] for b in tb], [b["vco2"] for b in tb], 2)
        if bp1:
            sv1 = tb[bp1[0]]
            rest = tb[bp1[0]:]
            bp2 = breakpoints([b["vco2"] for b in rest], [b["ve"] for b in rest], 2)
            if bp2:
                sv2 = rest[bp2[0]]
        method = "V-slope + VE/VCO2"
    elif len(tb) >= 3 * MIN_SEG_BINS:
        bp = breakpoints([b["vo2"] for b in tb], [b["ve"] for b in tb], 3)
        if bp:
            sv1, sv2 = tb[bp[0]], tb[bp[1]]
        method = "VE/VO2 (sans CO2)"
    res["threshold_method"] = method
    res["sv1"] = _point(sv1, mass_kg, peak_rel) if sv1 else None
    res["sv2"] = _point(sv2, mass_kg, peak_rel) if sv2 else None
    if sv1 and sv2:
        res["zones"] = [
            {"name": "Z1 (sous SV1)", "hr_max": round(sv1["hr"]) - 1, "speed_max": round(sv1["speed"], 1)},
            {"name": "Z2 (SV1-SV2)", "hr_min": round(sv1["hr"]), "hr_max": round(sv2["hr"]) - 1,
             "speed_min": round(sv1["speed"], 1), "speed_max": round(sv2["speed"], 1)},
            {"name": "Z3 (au-dessus de SV2)", "hr_min": round(sv2["hr"]), "speed_min": round(sv2["speed"], 1)},
        ]
    return res


def analyse_file(path: str, mass_kg: float, hr_max: float, kind: str = "suivi",
                 warmup_s: float = 0.0) -> dict[str, Any]:
    res = analyse(load_rows(path), mass_kg, hr_max, kind, warmup_s)
    res["csv"] = path.rsplit("/", 1)[-1]
    return res
