#!/bin/bash
# WinPE stage run: RAM-boot uefi-pe.img, read the log (LUN0), push a GPT/FAT boot image into tablet RAM (LUN1), record the
# camera relay at 2 fps while Windows boots (stop codes only show on the panel), catch the second log disk if the boot
# manager returns, wait for fastboot. Nothing is written to the tablet's UFS or to any PC disk.
# usage: ruan-pe.sh <pe image> [minutes]
set -uo pipefail
pe=$1; mins=${2:-10}; serial=<redacted>
uefi=${UEFI:-/DATA/tank/ruan-win/out/uefi-pe.img}
here=$(cd "$(dirname "$0")/.." && pwd); py=/DATA/tank/ruan-win/tools/.venv/bin/python
out="$here/logs/pe-$(date +%Y%m%d-%H%M%S)"; raw=/DATA/tank/ruan-win/logs/$(basename "$out"); cam=/DATA/tank/ruan-win/cam/$(basename "$out")
mkdir -p "$out/after" "$raw" "$cam"
fastboot devices | grep -q $serial || { echo "tablet not in fastboot"; exit 1; }
echo "battery: $(fastboot -s $serial getvar battery-voltage 2>&1 | head -1)"
fastboot -s $serial boot $uefi || exit 1
echo "booted $(date +%T)"
PUSH=$pe $py -I "$here/tools/ruan-fetch.py" "$out" "$raw/before.bin" 300 || { echo "push failed"; exit 2; }
ffmpeg -loglevel error -i http://127.0.0.1:8090/video -vf fps=2 -t $((mins * 60)) "$cam/%05d.jpg" & rec=$!
echo "camera recording to $cam"
end=$(( $(date +%s) + mins * 60 )); got=0; sleep 20
while [ $(date +%s) -lt $end ]; do
	if fastboot devices | grep -q $serial; then echo "fastboot back $(date +%T)"; break; fi
	if [ $got = 0 ] && $py -c "import usb.core,sys; sys.exit(0 if usb.core.find(idVendor=0x05c6,idProduct=0xf000) else 1)"; then
		echo "log disk again $(date +%T) (boot manager returned)"; $py -I "$here/tools/ruan-fetch.py" "$out/after" "$raw/after.bin" 30 && got=1
	fi
	sleep 2
done
sleep 3; kill $rec 2>/dev/null; wait $rec 2>/dev/null
cp "$(ls "$cam"/*.jpg | tail -1)" "$out/cam-last.jpg" 2>/dev/null
echo "done: $out (camera frames: $(ls "$cam" | wc -l) in $cam)"
