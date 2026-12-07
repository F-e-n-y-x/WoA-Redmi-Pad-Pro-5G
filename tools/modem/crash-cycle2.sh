#!/bin/bash
# crash-cycle2.sh: from Android -> fastboot -> RAM-boot uefi-mpss4.img; watch for Windows vs Android fallback;
# if Windows is up: previous-boot crash events, driver version, then modem samples. Nothing flashed.
set -u
T=ruan@192.168.11.161; P=root@192.168.11.17; SER=<redacted>; IMG=/tmp/uefi-mpss4.img
LOG="$(dirname "$0")/../../logs/modem-crash-$(date +%Y%m%d-%H%M%S).txt"
o() { echo "$(date +%T) $*" | tee -a "$LOG"; }
tab() { timeout 60 sshpass -p ruan ssh -o StrictHostKeyChecking=no -o ConnectTimeout=5 "$T" "$@" 2>&1; }
pt() { ssh -o BatchMode=yes "$P" "$@" 2>&1; }
o "adb reboot bootloader"; pt "adb -s $SER reboot bootloader"
for i in $(seq 1 60); do pt "fastboot devices" | grep -q "$SER" && { o "fastboot after $((i*2)) s"; break; }; sleep 2; done
pt "fastboot -s $SER boot $IMG" | tee -a "$LOG"
up=0
for i in $(seq 1 72); do                      # 6 min
  if tab 'echo up' | grep -q up; then o "windows up after $((i*5)) s"; up=1; break; fi
  pt "adb devices" | grep -q "$SER.*device" && { o "FELL BACK TO ANDROID after $((i*5)) s"; exit 2; }
  sleep 5
done
[ $up = 1 ] || { o "FAIL: neither Windows nor Android after 6 min"; pt "lsusb; fastboot devices" | tee -a "$LOG"; exit 3; }
o "--- previous boot crash events + driver state"
sshpass -p ruan scp -o StrictHostKeyChecking=no "$(dirname "$0")/prevboot.ps1" "$T:C:/ruan/prevboot.ps1" >/dev/null 2>&1
tab 'powershell -NoProfile -ExecutionPolicy Bypass -File C:\ruan\prevboot.ps1' | tee -a "$LOG"
for n in $(seq 0 16); do
  o "--- sample $n"
  tab 'C:\ruan\ipab6\ruan_diag.exe' | grep -E 'Smem|Glink|Crash|IOCTL|open' | tee -a "$LOG"
  [ $((n % 4)) -eq 0 ] && tab 'cd C:\ruan\m2 && qmi_probe.exe' | tee -a "$LOG"
  sleep 15
done
o "done"
