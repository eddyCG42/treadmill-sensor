#!/bin/bash
# ----------------------------------------------------------------------
# Treadmill Pi — full restore onto a freshly flashed SD card.
# Runs ON THE PC (Git Bash), from anywhere:
#
#   bash restore/restore_to_pi.sh [user@host] [options]
#
#   user@host           default: eddycg@eddypi.local
#   --with-history      also copy the past run logs/exports kept on the PC
#   --wifi-5g           passed to pi_bootstrap.sh (lock Wi-Fi to 5 GHz)
#   --pin-bssid <mac>   passed to pi_bootstrap.sh
#   --no-display        passed to pi_bootstrap.sh
#   --copy-only         stop after the copies (do not run anything on the Pi)
#
# What it does:
#   1. checks SSH access to the Pi
#   2. copies the dashboard code        → ~/treadmill_dashboard/
#   3. copies the GPX routes            → ~/treadmill_routes/
#   4. copies treadmill_config.json and strava_config.json to ~ (only if the
#      Pi does not already have them — never overwrites)
#   5. runs restore/pi_bootstrap.sh, then web_dashboard/deploy.sh on the Pi
#
# It does NOT copy strava_token.json: Strava rotates the refresh token at
# every refresh, so the PC copy is dead. Re-authorize once on the Pi with
#   python3 ~/treadmill_dashboard/treadmill_strava.py setup
#
# Safe to re-run.
# ----------------------------------------------------------------------

set -euo pipefail

HOST="eddycg@eddypi.local"
WITH_HISTORY=0
COPY_ONLY=0
BOOT_ARGS=()
while [ $# -gt 0 ]; do
  case "$1" in
    --with-history) WITH_HISTORY=1 ;;
    --copy-only) COPY_ONLY=1 ;;
    --wifi-5g|--no-display) BOOT_ARGS+=("$1") ;;
    --pin-bssid) BOOT_ARGS+=("$1" "${2:-}"); shift ;;
    -*) echo "Unknown option: $1"; exit 2 ;;
    *) HOST="$1" ;;
  esac
  shift
done

HERE="$(cd "$(dirname "$0")" && pwd)"
DASH="$(dirname "$HERE")"          # …/treadmill_dashboard
PROJ="$(dirname "$DASH")"          # project root (routes, config, secrets)
SSH=(ssh -o ConnectTimeout=10)

echo "===================================================================="
echo " Treadmill restore → $HOST"
echo "===================================================================="

# -------- 1. SSH --------
echo "[1/5] Checking SSH access…"
if ! "${SSH[@]}" -o BatchMode=yes "$HOST" true; then
  cat <<EOF
  ERROR: cannot log in to $HOST without a password.
  - New SD card = new host key. If SSH complains that the host identification
    has changed, forget the old key, then retry:
        ssh-keygen -R ${HOST#*@}
  - The key must have been given to Raspberry Pi Imager (see the guide), or
    install it now with:   ssh-copy-id $HOST
  - If the name does not resolve, pass the IP:  bash $0 eddycg@192.168.2.x
EOF
  exit 1
fi
echo "  OK"

# -------- 2. Code --------
echo "[2/5] Copying dashboard code…"
tar -C "$DASH" --exclude='__pycache__' --exclude='.claude' --exclude='rtk' \
    --exclude='*.bak*' -czf - . \
  | "${SSH[@]}" "$HOST" 'mkdir -p ~/treadmill_dashboard && tar -xzf - -C ~/treadmill_dashboard'
echo "  OK"

# -------- 3. Routes --------
echo "[3/5] Copying GPX routes…"
if [ -d "$PROJ/treadmill_routes" ]; then
  tar -C "$PROJ/treadmill_routes" -czf - . \
    | "${SSH[@]}" "$HOST" 'mkdir -p ~/treadmill_routes && tar -xzf - -C ~/treadmill_routes --skip-old-files'
  echo "  OK"
else
  echo "  WARN: $PROJ/treadmill_routes not found — skipped."
fi

# -------- 4. Config + Strava app credentials --------
echo "[4/5] Copying config files (never overwriting)…"
for f in treadmill_config.json strava_config.json; do
  if [ ! -f "$PROJ/$f" ]; then
    echo "  WARN: $f not found on the PC — skipped."
  elif "${SSH[@]}" "$HOST" "test -e ~/$f"; then
    echo "  kept  ~/$f already on the Pi"
  else
    "${SSH[@]}" "$HOST" "umask 077 && cat > ~/$f" < "$PROJ/$f"
    echo "  sent  $f"
  fi
done

if [ "$WITH_HISTORY" = "1" ]; then
  echo "      Copying past runs (logs + exports)…"
  for pair in "treadmill_logs:treadmill_logs" "tmp_logs/treadmill_logs:treadmill_logs" \
              "treadmill_exports:treadmill_exports" "tmp_logs/treadmill_exports:treadmill_exports"; do
    src="$PROJ/${pair%%:*}"; dst="${pair##*:}"
    [ -d "$src" ] || continue
    tar -C "$src" --exclude='.upload_queue.json' --exclude='.upload_errors.log' -czf - . \
      | "${SSH[@]}" "$HOST" "mkdir -p ~/$dst && tar -xzf - -C ~/$dst --skip-old-files"
    echo "  sent  ${pair%%:*}"
  done
fi

[ "$COPY_ONLY" = "1" ] && { echo "Copies done (--copy-only)."; exit 0; }

# -------- 5. Pi-side setup --------
echo "[5/5] Running bootstrap + deploy on the Pi…"
"${SSH[@]}" -t "$HOST" \
  "bash ~/treadmill_dashboard/restore/pi_bootstrap.sh ${BOOT_ARGS[*]:-} \
   && bash ~/treadmill_dashboard/web_dashboard/deploy.sh"

cat <<EOF

====================================================================
 Restore complete. Still to do by hand:

   1. Strava (once):   ssh -t $HOST python3 treadmill_dashboard/treadmill_strava.py setup
   2. Reboot:          ssh $HOST sudo reboot
   3. Check the screen orientation, touch, then the calibration values.

 Details: treadmill_dashboard/RESTAURATION_PI.md
====================================================================
EOF
