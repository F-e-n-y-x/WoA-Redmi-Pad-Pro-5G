#!/bin/bash
# RAM-boot a RuanTest UEFI image on ruan, fetch its log + screenshot from the USB RAM disk it serves, wait for fastboot.
# READ-ONLY on the PC side: ruan-fetch.py talks USB Bulk-Only to the tablet (serial <redacted> only) and sends only
# INQUIRY/READ CAPACITY/READ(10). Never writes to any disk. Usage: ruan-test.sh [image] (default /DATA/tank/ruan-win/out/uefi-ruantest.img)
set -euo pipefail
img=${1:-/DATA/tank/ruan-win/out/uefi-ruantest.img}
serial=<redacted>
here=$(cd "$(dirname "$0")/.." && pwd)
out="$here/logs/$(date +%Y%m%d-%H%M%S)"; raw=/DATA/tank/ruan-win/logs/$(basename "$out").bin
mkdir -p "$out" "$(dirname "$raw")"

fastboot devices | grep -q "$serial" || { echo "tablet $serial not in fastboot"; exit 1; }
echo "battery: $(fastboot -s $serial getvar battery-voltage 2>&1 | head -1)"
fastboot -s $serial boot "$img"
echo "booted $(date +%T), waiting for the log disk (commands run first)"

/DATA/tank/ruan-win/tools/.venv/bin/python -I "$here/tools/ruan-fetch.py" "$out" "$raw" 400 || { echo "fetch failed $(date +%T)"; }
echo "saved $out (log.txt, screen.png); waiting for fastboot"
for _ in $(seq 1 240); do fastboot devices | grep -q "$serial" && { echo "fastboot back $(date +%T)"; exit 0; }; sleep 1; done
echo "tablet not back in fastboot after 4 min"; exit 3
