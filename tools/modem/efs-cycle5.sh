#!/bin/bash
# efs-cycle5.sh (user OK 2026-12-07 22:2x for EFS writes; backup 20261207): Android -> RAM-boot uefi-mpss4 ->
# Disk 5 (modemst1/2, fsg, fsc) writable -> fast reset -> RAM-boot again -> modem status + online. Nothing flashed.
set -u
H="$(cd "$(dirname "$0")" && pwd)"; W="$H/../.."
T=ruan@192.168.11.161; P=root@192.168.11.17; SER=<redacted>; IMG=/tmp/uefi-mpss4.img
LOG="$W/logs/modem-efs-$(date +%Y%m%d-%H%M%S).txt"
o() { echo "$(date +%T) $*" | tee -a "$LOG"; }
tab() { timeout 200 sshpass -p ruan ssh -o StrictHostKeyChecking=no -o ConnectTimeout=5 "$T" "$@" 2>&1; }
pt() { ssh -o BatchMode=yes "$P" "$@" 2>&1; }
wait_fb() { for i in $(seq 1 "$1"); do pt "fastboot devices" | grep -q "$SER" && { o "fastboot after $((i*3)) s"; return 0; }; sleep 3; done; o "FAIL no fastboot"; exit 1; }
boot_win() { pt "fastboot -s $SER boot $IMG" | tail -1 | tee -a "$LOG"
  for i in $(seq 1 72); do tab 'echo up' | grep -q up && { o "windows up after $((i*5)) s"; return 0; }; pt "adb devices" | grep -q "$SER.*device" && { o "FELL BACK TO ANDROID"; exit 2; }; sleep 5; done; o "FAIL no windows"; exit 3; }
disk5() { tab 'powershell -NoProfile -Command "Get-Disk -Number 5 | Format-List Number,IsOffline,IsReadOnly"' | grep -E 'Is' | tr -d '\r' | tee -a "$LOG"; }

if pt "adb devices" | grep -q "$SER.*device"; then o "android -> bootloader"; pt "adb -s $SER reboot bootloader"; fi
wait_fb 60; boot_win; sleep 20
o "disk 5 before:"; disk5
tab 'powershell -NoProfile -Command "Set-Disk -Number 5 -IsReadOnly $false; Set-Disk -Number 5 -IsOffline $false"' | tee -a "$LOG"
o "disk 5 after:"; disk5
sleep 20
o "fast reset: $(tab 'C:\ruan\ipab7\ruan_reboot.exe' | tr -d '\r')"; sleep 15
tab 'echo up' | grep -q up && { o "still up -> shutdown /r"; tab 'shutdown /r /t 0 /f' >/dev/null; }
wait_fb 200; boot_win; sleep 40
o "disk 5 on fresh boot:"; disk5
o "--- regv"; tab 'powershell -NoProfile -ExecutionPolicy Bypass -File C:\ruan\ipab7\regv.ps1' | tee -a "$LOG"
o "--- diag"; tab 'C:\ruan\ipab6\ruan_diag.exe' | grep -E 'Smem|Glink|Crash' | tee -a "$LOG"
o "--- qmi status"; tab 'cd C:\ruan\m2 && qmi_probe.exe' | tee -a "$LOG"
o "--- qmi online"; tab 'cd C:\ruan\m2 && qmi_probe.exe online' | tee -a "$LOG"
o "done"
