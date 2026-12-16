#!/usr/bin/env python3
"""
Minimal Nolio client for the treadmill dashboard (standard library only).

* Reads the runner's profile (weight, HRmax, resting HR) so VO2 is computed
  per kg with the real body mass instead of the 70 kg default.
* Writes a measured VO2max to the Nolio VO2MAX metric, ONLY when the runner
  confirms it on the dashboard (one tap per result, never automatic).

Setup: create an API key in Nolio (Settings > Personal application) with the
scopes metrics:read and metrics:write, then on the Pi:

    ~/nolio_config.json   (chmod 600)
    {"token": "nolio_sk_..."}

Optional keys: "base_url" (default https://www.nolio.io/api/v2) and
"metrics" to override the metric ids below.
"""

from __future__ import annotations

import json
import logging
import os
import urllib.error
import urllib.parse
import urllib.request
from typing import Any, Optional

LOGGER = logging.getLogger("treadmill_nolio")

CONFIG_FILE = os.path.expanduser("~/nolio_config.json")
DEFAULT_BASE = "https://www.nolio.io/api/v2"
TIMEOUT_S = 10

# Nolio-provided metric items (same ids for every account).
DEFAULT_METRICS = {
    "weight": "mti_kNYHjuEzDJRiYCX",    # POIDS, kg
    "hr_max": "mti_8Wkfia7SvLrqmHc",    # FCMAX, bpm
    "hr_rest": "mti_rmyBEtmSf3yaZ2A",   # FCREPOS, bpm
    "vo2max": "mti_nVHlFsVMQ95bYkx",    # VO2MAX, mL/min/kg
}


def _load() -> dict[str, Any]:
    try:
        with open(CONFIG_FILE, "r", encoding="utf-8") as f:
            cfg = json.load(f)
        return cfg if isinstance(cfg, dict) else {}
    except FileNotFoundError:
        return {}
    except Exception:
        LOGGER.warning("Unreadable %s", CONFIG_FILE, exc_info=True)
        return {}


def is_configured() -> bool:
    return bool(str(_load().get("token", "")).strip())


def _request(method: str, path: str, query: Optional[dict] = None,
             body: Optional[dict] = None) -> Any:
    cfg = _load()
    token = str(cfg.get("token", "")).strip()
    if not token:
        raise RuntimeError("Nolio non configuré (~/nolio_config.json)")
    base = str(cfg.get("base_url") or DEFAULT_BASE).rstrip("/")
    url = f"{base}/{path.lstrip('/')}"
    if query:
        url += "?" + urllib.parse.urlencode(query)
    data = json.dumps(body).encode("utf-8") if body is not None else None
    req = urllib.request.Request(url, data=data, method=method, headers={
        "Authorization": f"Bearer {token}",
        "Accept": "application/json",
        "Content-Type": "application/json",
        "User-Agent": "treadmill-dashboard",
    })
    try:
        with urllib.request.urlopen(req, timeout=TIMEOUT_S) as resp:
            raw = resp.read()
    except urllib.error.HTTPError as exc:
        detail = ""
        try:
            detail = json.loads(exc.read()).get("error", {}).get("message", "")
        except Exception:
            pass
        raise RuntimeError(f"Nolio HTTP {exc.code} {detail}".strip()) from None
    return json.loads(raw) if raw else {}


def _metric_id(name: str) -> str:
    return (_load().get("metrics") or {}).get(name) or DEFAULT_METRICS[name]


def latest_value(name: str) -> Optional[float]:
    """Newest value of one metric, or None if there is none."""
    data = _request("GET", "metrics/values/", {"item": _metric_id(name), "limit": 1})
    items = data.get("data") if isinstance(data, dict) else None
    if not items:
        return None
    val = items[0].get("value")
    return float(val) if isinstance(val, (int, float)) else None


def fetch_profile() -> dict[str, float]:
    """{'weight': kg, 'hr_max': bpm, 'hr_rest': bpm}, whichever Nolio has."""
    out: dict[str, float] = {}
    for name in ("weight", "hr_max", "hr_rest"):
        try:
            val = latest_value(name)
        except Exception as exc:
            LOGGER.warning("Nolio %s: %s", name, exc)
            continue
        if val is not None:
            out[name] = val
    return out


def push_vo2max(value: float, date_iso: str, hour: str, note: str) -> dict[str, Any]:
    """Create the VO2MAX value. Only called after an explicit tap."""
    return _request("POST", "metrics/values/", body={
        "item": _metric_id("vo2max"),
        "value": round(float(value), 1),
        "date_start": date_iso,
        "hour": hour,
        "description": note[:200],
    })
