#!/bin/bash
# crash-cycle3.sh: install ruanipab 1.0.0.7 (rmtfs hyp-assign), fast reset to fastboot, read Android's rmtfs
# buffer address (fallback data), RAM-boot uefi-mpss4.img, read assign result + modem state + QMI. Nothing flashed.
set -u
H="$(cd "$(dirname "$0")" && pwd)"; W="$H/../.."
T=ruan@192.168.11.161; P=root@192.168.11.17; SER=<redacted>; IMG=/tmp/uefi-mpss4.img
LOG="$W/logs/modem-assign-$(date +%Y%m%d-%H%M%S).txt"
o() { echo "$(date +%T) $*" | tee -a "$LOG"; }
tab() { timeout 90 sshpass -p ruan ssh -o StrictHostKeyChecking=no -o ConnectTimeout=5 "$T" "$@" 2>&1; }
put() { sshpass -p ruan scp -o StrictHostKeyChecking=no "$@" 2>&1; }
pt() { ssh -o BatchMode=yes "$P" "$@" 2>&1; }
wait_fb() { for i in $(seq 1 "$1"); do pt "fastboot devices" | grep -q "$SER" && { o "fastboot after $((i*5)) s"; return 0; }; sleep 5; done; return 1; }

o "install ruanipab 1.0.0.7"
tab 'mkdir C:\ruan\ipab7 2>nul' >/dev/null
put "$W"/drivers/ruanipab/out/ruanipab.{sys,inf,cat} "$H/regv.ps1" "$H/ruan_reboot.exe" "$T:C:/ruan/ipab7/"
tab 'cd C:\ruan\ipab7 && pnputil /add-driver ruanipab.inf /install' | tee -a "$LOG"
o "settle 45 s (registry lazy flush)"; sleep 45
o "fast reset: $(tab 'C:\ruan\ipab7\ruan_reboot.exe' | tr -d '\r')"
sleep 20
if tab 'echo up' | grep -q up; then o "still up -> shutdown /r"; tab 'shutdown /r /t 0 /f' >/dev/null; fi
wait_fb 180 || { o "FAIL: no fastboot (force Power+Vol-down)"; exit 1; }

o "--- Android detour: real rmtfs buffer"
pt "fastboot -s $SER reboot" >/dev/null
for i in $(seq 1 60); do pt "adb devices" | grep -q "$SER.*device" && break; sleep 3; done
sleep 15
pt "adb -s $SER shell 'su -c \"for d in /sys/class/uio/uio*; do echo \$d \$(cat \$d/name) \$(cat \$d/maps/map0/addr 2>/dev/null) \$(cat \$d/maps/map0/size 2>/dev/null); done; grep -i rmtfs /proc/iomem\"'" | tee -a "$LOG"
pt "adb -s $SER reboot bootloader" >/dev/null
wait_fb 60 || { o "FAIL: no fastboot after Android"; exit 1; }

pt "fastboot -s $SER boot $IMG" | tee -a "$LOG"
up=0; for i in $(seq 1 72); do
  tab 'echo up' | grep -q up && { o "windows up after $((i*5)) s"; up=1; break; }
  pt "adb devices" | grep -q "$SER.*device" && { o "FELL BACK TO ANDROID"; exit 2; }
  sleep 5; done
[ $up = 1 ] || { o "FAIL: no Windows"; exit 3; }
sleep 20
o "--- driver/assign/PAS values"; tab 'powershell -NoProfile -ExecutionPolicy Bypass -File C:\ruan\ipab7\regv.ps1' | tee -a "$LOG"
for n in $(seq 0 8); do
  o "--- sample $n"
  tab 'C:\ruan\ipab6\ruan_diag.exe' | grep -E 'Smem|Glink|Crash' | tee -a "$LOG"
  [ $((n % 2)) -eq 0 ] && tab 'cd C:\ruan\m2 && qmi_probe.exe' | tee -a "$LOG"
  sleep 15
done
o "done"
