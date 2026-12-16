#!/bin/bash
# ----------------------------------------------------------------------
# Treadmill Pi — system settings that deploy.sh does NOT handle.
# Runs ON THE PI, on a fresh Raspberry Pi OS, before web_dashboard/deploy.sh.
# Normally launched by restore/restore_to_pi.sh from the PC.
#
#   bash ~/treadmill_dashboard/restore/pi_bootstrap.sh [options]
#
# Options:
#   --no-display        do not write the HyperPixel rotation (kanshi) config
#   --wifi-5g           lock the active Wi-Fi connection to the 5 GHz band
#                       (2.4 GHz Wi-Fi breaks BLE heart-rate links on the 3B+)
#   --pin-bssid <mac>   also pin that connection to one access point
#
# Idempotent: re-running changes nothing that is already in place.
# Every file it edits is backed up first (*.bak-YYYYMMDD).
# ----------------------------------------------------------------------

set -euo pipefail

DISPLAY_SETUP=1
WIFI_5G=0
PIN_BSSID=""
while [ $# -gt 0 ]; do
  case "$1" in
    --no-display) DISPLAY_SETUP=0 ;;
    --wifi-5g)    WIFI_5G=1 ;;
    --pin-bssid)  PIN_BSSID="${2:-}"; shift ;;
    *) echo "Unknown option: $1"; exit 2 ;;
  esac
  shift
done

STAMP="$(date +%Y%m%d)"
REBOOT_NEEDED=0

echo "===================================================================="
echo " Treadmill Pi bootstrap — $(id -un)@$(hostname)"
echo "===================================================================="

# -------- 1. Python version --------
# treadmill_cadence.py uses math.sumprod (Python 3.12+). Pi OS Bookworm ships
# 3.11 and the server would crash at the first cadence window.
echo "[1/5] Python…"
if ! python3 -c 'import sys, math; sys.exit(0 if sys.version_info >= (3, 12) and hasattr(math, "sumprod") else 1)'; then
  echo "  ERROR: $(python3 --version) is too old (need 3.12+)."
  echo "         Flash the current Raspberry Pi OS (Trixie), not Bookworm/Legacy."
  exit 1
fi
echo "  OK    $(python3 --version)"

# -------- 2. /boot/firmware/config.txt --------
echo "[2/5] Boot config…"
CFG=/boot/firmware/config.txt
[ -f "$CFG" ] || { echo "  ERROR: $CFG not found."; exit 1; }
MISSING=()
grep -q '^dtoverlay=vc4-kms-dpi-hyperpixel4' "$CFG" || MISSING+=("dtoverlay=vc4-kms-dpi-hyperpixel4")
# Soft throttle moved from 60 °C to 70 °C (3B+ only): the Pi sat at 59–62 °C
# in its enclosure and throttled during runs.
grep -q '^temp_soft_limit=' "$CFG" || MISSING+=("temp_soft_limit=70")
if [ ${#MISSING[@]} -gt 0 ]; then
  [ -f "$CFG.bak-$STAMP" ] || sudo cp "$CFG" "$CFG.bak-$STAMP"
  {
    printf '\n# --- treadmill (pi_bootstrap.sh) ---\n[all]\n'
    printf '%s\n' "${MISSING[@]}"
  } | sudo tee -a "$CFG" > /dev/null
  printf '  added %s\n' "${MISSING[@]}"
  echo "  backup: $CFG.bak-$STAMP"
  REBOOT_NEEDED=1
else
  echo "  OK    HyperPixel overlay + temp_soft_limit already set"
fi

# -------- 3. Screen rotation (HyperPixel is a 480x800 portrait panel) --------
echo "[3/5] Screen rotation…"
KANSHI="$HOME/.config/kanshi/config"
if [ "$DISPLAY_SETUP" = "0" ]; then
  echo "  skipped (--no-display)"
elif [ -s "$KANSHI" ]; then   # Pi OS ships an empty file
  echo "  $KANSHI already exists — left untouched:"
  sed 's/^/      /' "$KANSHI"
else
  mkdir -p "$(dirname "$KANSHI")"
  cat > "$KANSHI" <<'EOF'
profile {
	output DPI-1 enable mode 480x800 position 0,0 transform 270
}
EOF
  echo "  wrote $KANSHI (DPI-1, transform 270 → 800x480 landscape)"
  echo "  NOTE: not verified on hardware. If the picture or the touch is"
  echo "        upside down after reboot, change 270 to 90 in that file."
  REBOOT_NEEDED=1
fi

# -------- 4. Audio services (unused; they cost CPU and RAM on a 3B+) --------
echo "[4/5] Masking unused audio services…"
for u in wireplumber.service pipewire.service pipewire.socket \
         pipewire-pulse.service pipewire-pulse.socket \
         filter-chain.service mpris-proxy.service; do
  if systemctl --user cat "$u" > /dev/null 2>&1; then
    if [ "$(systemctl --user is-enabled "$u" 2>/dev/null)" != "masked" ]; then
      systemctl --user mask --now "$u" > /dev/null 2>&1 && echo "  masked $u" \
        || echo "  WARN: could not mask $u"
    fi
  fi
done
echo "  done (undo: systemctl --user unmask <unit>, then reboot)"

# -------- Bluetooth radio --------
# Fresh images can boot with Bluetooth soft-blocked (seen 2026-12); the
# heart-rate scan then fails with "No powered Bluetooth adapters found".
# systemd-rfkill remembers the new state across reboots.
for r in /sys/class/rfkill/*; do
  if [ "$(cat "$r/type" 2>/dev/null)" = "bluetooth" ] && [ "$(cat "$r/soft")" = "1" ]; then
    echo 0 | sudo tee "$r/soft" > /dev/null && echo "  Bluetooth unblocked"
  fi
done

# -------- 5. Wi-Fi band --------
echo "[5/5] Wi-Fi…"
if [ "$WIFI_5G" = "1" ] || [ -n "$PIN_BSSID" ]; then
  CON="$(nmcli -t -f NAME,TYPE con show --active | awk -F: '$2=="802-11-wireless"{print $1; exit}')"
  if [ -z "$CON" ]; then
    echo "  WARN: no active Wi-Fi connection — nothing changed."
  else
    [ "$WIFI_5G" = "1" ] && sudo nmcli con modify "$CON" 802-11-wireless.band a \
      && echo "  '$CON' locked to 5 GHz"
    [ -n "$PIN_BSSID" ] && sudo nmcli con modify "$CON" 802-11-wireless.bssid "$PIN_BSSID" \
      && echo "  '$CON' pinned to $PIN_BSSID"
    echo "  Applies at the next reconnect/reboot. If the Pi then stays off Wi-Fi,"
    echo "  plug Ethernet and run:"
    echo "    sudo nmcli con modify \"$CON\" 802-11-wireless.band \"\" 802-11-wireless.bssid \"\""
    REBOOT_NEEDED=1
  fi
else
  echo "  unchanged (use --wifi-5g if the heart-rate strap fails to connect)"
fi

echo ""
if [ "$REBOOT_NEEDED" = "1" ]; then
  echo " Bootstrap done — a reboot is needed for the screen/boot settings."
else
  echo " Bootstrap done — nothing to change."
fi
