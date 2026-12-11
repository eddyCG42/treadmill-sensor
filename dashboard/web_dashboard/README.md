# Treadmill Dashboard — Web edition (v12.1)

Single UI, served from the Pi to a Chromium kiosk window. The Pi also runs the
**cadence detector** (band-pass + autocorrelation on the Feather's `$RAW` accel
stream) and pushes speed / cadence / grade to the Feather for the Garmin BLE
broadcast. Fastest deploy: `bash deploy.sh` (see the coupled guide in
`../DEPLOY_v12.md`); the manual steps below are the equivalent longhand.

```
┌──────────────────────────────────────────────────────────────────┐
│  Pi 4 (always on)                                                │
│                                                                  │
│   Feather (USB serial)  ─────┐                                   │
│   HR monitor (BLE)      ─────┤                                   │
│                              ▼                                   │
│                  treadmill_server.py  ◄── systemd service        │
│                  · reads sensors, smooths, logs CSV              │
│                  · detects cadence, pushes speed/cadence/grade   │
│                  · /api/state  (4 Hz polled)                     │
│                  · /api/cmd    (POST actions)                    │
│                  · serves /static/*                              │
│                              │                                   │
│                              │ HTTP localhost:8080               │
│                              ▼                                   │
│                  Chromium --kiosk (autostart)                    │
│                  · displays dashboard.html fullscreen            │
│                  · touch input → fetch /api/cmd                  │
└──────────────────────────────────────────────────────────────────┘
```

## Layout

```
web_dashboard/
├── treadmill_server.py     # HTTP server + sensor threads + business logic
├── static/                 # served at /static/* (and root file fallbacks)
│   ├── dashboard.html      # main page (live polling)
│   ├── tokens.jsx          # design tokens + formatters
│   ├── primitives.jsx      # Btn, Panel, Label, HR ring…
│   ├── layouts.jsx         # CockpitLayout (run screen) + StatusBar
│   └── screens.jsx         # IdleScreen, SaveScreen, CalibrationPage
└── kiosk/
    ├── treadmill-server.service   # systemd unit for the server
    ├── treadmill-kiosk.sh         # Chromium kiosk launcher
    └── treadmill-kiosk.desktop    # autostart entry
```

## Quick test on dev machine

```bash
cd web_dashboard
python3 treadmill_server.py --port 8080
# open http://localhost:8080 in any browser
```

The server still works if the Feather isn't connected — `/api/state`
just returns zeros and `usb_connected: false`.

## Deploy on the Pi

Adjust `pi` to your username if different.

```bash
# 1. Copy the project
mkdir -p ~/treadmill_dashboard
rsync -a /path/to/this/repo/  ~/treadmill_dashboard/

# 2. System packages
sudo apt update
sudo apt install -y python3-serial chromium-browser unclutter curl

# 3. (Optional but recommended) Python deps for HR monitor
pip3 install bleak    # if treadmill_hr.py needs it

# 4. Install the systemd service
sudo cp ~/treadmill_dashboard/web_dashboard/kiosk/treadmill-server.service \
        /etc/systemd/system/
sudo systemctl daemon-reload
sudo systemctl enable --now treadmill-server.service

# 5. Verify the server
curl http://localhost:8080/api/health   # ok=false + tick_age_s if the 1 Hz tick is stuck
#  → {"ok": true, "ts": ...}

# 6. Install the Chromium autostart
mkdir -p ~/.config/autostart
cp ~/treadmill_dashboard/web_dashboard/kiosk/treadmill-kiosk.desktop \
   ~/.config/autostart/
chmod +x ~/treadmill_dashboard/web_dashboard/kiosk/treadmill-kiosk.sh

# 7. Reboot
sudo reboot
```

After reboot:
- the systemd service starts the HTTP server at boot,
- LXDE autostart launches Chromium kiosk pointing at `http://localhost:8080`,
- the dashboard is on screen full-bleed 800×480, touch-ready.

## Logs / debug

```bash
# Server logs
sudo journalctl -u treadmill-server.service -f

# Kiosk crashes? Run it manually from a terminal to see Chromium output:
~/treadmill_dashboard/web_dashboard/kiosk/treadmill-kiosk.sh

# Test the API by hand
curl http://localhost:8080/api/state | jq
curl -X POST -H 'Content-Type: application/json' \
  -d '{"action":"start"}' http://localhost:8080/api/cmd
```

## Exit kiosk during dev

`Alt+F4` closes Chromium. SSH from another machine and stop the autostart:
```bash
pkill -f "chromium.*kiosk"
```

## API reference

### `GET /api/state`
Returns the full snapshot used by the page. Polled every 250 ms. Notable fields:

| field | type | meaning |
|---|---|---|
| `screen` | `idle\|running\|paused\|save\|calibration` | controller-driven |
| `mode` | `piste\|random` | persisted in config |
| `live_speed` | km/h, smoothed + corrected | |
| `live_speed_raw` | km/h, raw from feather | |
| `live_incline` | %, smoothed + corrected | |
| `live_incline_raw` | %, raw — used by calibration UI | |
| `distance_m`, `elapsed_sec`, `cadence`, `elev_gain` | session stats | |
| `cad_det_conf` | 0–1 | Pi cadence-detector confidence (≥0.5 = locked) |
| `fw_version` | Feather firmware string (e.g. `v12.1`) | |
| `pace_factor`, `inclin_offset`, `inclin_points` | calibration values | |
| `auto_paused` | true if paused by inactivity | |
| `calib_state`, `calib_progress` | speed-calibration recording | |
| `usb_connected`, `ble_connected`, `hr_connected` | connection flags (`usb_connected` = Feather port open **and** `$DATA` < 3 s old) | |
| `sensor_age_s` | seconds since the last Feather `$DATA` line | |
| `hr_state` | `starting` / `scanning` / `connecting` / `connected` / `adapter_error` / `dead` | drives the HR status chip |

### `POST /api/cmd`
Body: `{"action": "<name>", "args": {...}}`. All actions return `{ok: true}` or `{ok: false, error: ...}`.

| action | args | effect |
|---|---|---|
| `start` | — | start a new activity, switch to `running` |
| `pause` / `resume` / `stop` | — | session controls |
| `save` / `discard` | — | from save screen → idle |
| `resume_from_save` | — | go back to running |
| `set_screen` | `{screen}` | navigate to `idle` or `calibration` |
| `set_mode` | `{mode}` | persist piste/random |
| `toggle_ble` | — | flip BLE on/off |
| `pace_delta` | `{delta}` | adjust pace_factor live |
| `incline_delta` | `{delta}` | adjust inclin_offset live |
| `ref_speed_delta` | `{delta}` | calibration reference value |
| `start_speed_calibration` | — | begin 10s recording |
| `reset_pace` | — | pace_factor → 1.000 |
| `reset_incline` | — | clear offset + points |
| `capture_incline_point` | `{target}` | memorise raw at target (−3/0/3/6/9/12 %) |
| `clear_incline_points` | — | wipe interpolation table |
| `cad_record_start` / `cad_record_stop` | — | record the `$RAW` accel stream for offline cadence calibration |
| `cad_threshold_delta` / `cad_refract_delta` | `{delta}` | tune the Feather fallback detector |
| `feather_diag` | — | dump Feather `STATUS`/`DIAG`/`CFG_DUMP` to the logs |
| `retry_strava` | — | force a Strava upload-queue drain |

## VO2 mask (v13)

The mask module (ESP32-S3 in the mixing chamber at the treadmill) is plugged
into the Pi over USB and prints **one JSON line per second**; the ESP32 does all
the gas-exchange maths, the Pi only records and displays. Protocol, commands
and field ranges: top of `../treadmill_vo2.py` and the firmware's
`mask/PROTOCOL.md`. The Pi sends `PING` every 10 s (otherwise the mask starts
its stand-alone Wi-Fi after 60 s), `time`/`mass` on connect, and
`start`/`stop`/`mark palier N` so the mask's own recording matches the run. The Feather lookup skips the
Espressif VID (0x303A) so the two USB devices can never be swapped.

- **CSV**: every run gains `stage, ve, vo2, vco2, rer, feo2, feco2, rf`
  (blank when the mask is off). TCX/FIT export and Strava are unchanged.
- **Graded test**: idle screen → `VO₂` → *Démarrer le test*. Free warm-up
  (`vo2_test_warmup_s`, 300 s), then 1-minute stages from 8 km/h, +0.5 km/h,
  1 % grade (all in `~/treadmill_config.json`). The Pi does not drive the belt:
  the run screen shows the speed to set, the countdown and turns red when the
  belt is off target. Finish with PAUSE → STOP → SAUVER.
- **Casual tracking**: a normal START with the mask on. Steady stretches
  (≥ 3 min at constant speed) give VO2, HR and running economy (mL/kg/km).
- **Analysis** (after Save, background thread, < 1 s): VO2max = best 30 s,
  criteria (plateau < 2.1 mL/kg/min, HR ≥ HRmax − 10, RER ≥ 1.10), SV1/SV2
  (V-slope + VE/VCO2, or VE/VO2 breakpoints without CO2), 3 HR zones, ACSM
  cross-check. Saved to `~/treadmill_logs/vo2_<run>.json` and appended to
  `vo2_history.jsonl`.
- **Live leak watch**: mask leak flag, or VO2 < 75 % of the ACSM prediction for
  60 s at ≥ 7 km/h.
- **Nolio** (optional): create an API key in Nolio (Settings > Personal
  application, scopes `metrics:read metrics:write`) and save
  `{"token": "nolio_sk_..."}` to `~/nolio_config.json` (chmod 600). The Pi
  reads weight / HRmax / resting HR at boot and every 6 h. After a maximal
  test, the result screen asks before writing the VO2MAX metric: nothing is
  sent without a tap on *ENVOYER*, one value at a time.
- **Without the mask**: `python3 ../vo2_mask_sim.py` sends simulated data over
  UDP; set `"vo2_udp_port": 5005` in the config to listen for it.
- **Tests**: `cd .. && python3 -m unittest discover -s tests -v`.

| endpoint / action | effect |
|---|---|
| `GET /api/state` → `vo2` | live values, protocol, alert, last result summary, Nolio prompt |
| `GET /api/vo2/result` | last full analysis (with the 10 s chart series) |
| `GET /api/vo2/history` | last 50 VO2 sessions |
| `GET /api/vo2/csv?name=run_….csv` | download a run CSV (iPad archive) |
| `vo2_start_test` | start a run in graded-test mode (mask must be connected) |
| `vo2_cal_o2` / `vo2_leak_test` | ask the mask for a room-air O2 cal / a leak test |
| `vo2_nolio_confirm` / `vo2_nolio_dismiss` | send / drop the pending VO2max |
| `vo2_result_seen`, `nolio_sync` | close the result, re-read the Nolio profile |
