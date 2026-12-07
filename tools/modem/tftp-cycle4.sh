#!/bin/bash
# tftp-cycle4.sh: install MPSS TFTP tree, fast reset, RAM-boot uefi-mpss4, probe QMI (status + online). Nothing flashed.
set -u
H="$(cd "$(dirname "$0")" && pwd)"; W="$H/../.."
T=ruan@192.168.11.161; P=root@192.168.11.17; SER=<redacted>; IMG=/tmp/uefi-mpss4.img
LOG="$W/logs/modem-tftp-$(date +%Y%m%d-%H%M%S).txt"
o() { echo "$(date +%T) $*" | tee -a "$LOG"; }
tab() { timeout 200 sshpass -p ruan ssh -o StrictHostKeyChecking=no -o ConnectTimeout=5 "$T" "$@" 2>&1; }
pt() { ssh -o BatchMode=yes "$P" "$@" 2>&1; }
o "copy TFTP tree"; sshpass -p ruan scp -o StrictHostKeyChecking=no /tmp/tftp-mpss.zip "$H/tftp-install.ps1" "$T:C:/ruan/" 2>&1 | tail -1
tab 'powershell -NoProfile -ExecutionPolicy Bypass -File C:\ruan\tftp-install.ps1' | tee -a "$LOG"
sleep 20
o "fast reset: $(tab 'C:\ruan\ipab7\ruan_reboot.exe' | tr -d '\r')"; sleep 20
tab 'echo up' | grep -q up && { o "still up -> shutdown /r"; tab 'shutdown /r /t 0 /f' >/dev/null; }
for i in $(seq 1 180); do pt "fastboot devices" | grep -q "$SER" && { o "fastboot after $((i*5)) s"; break; }; sleep 5; done
pt "fastboot -s $SER boot $IMG" | tee -a "$LOG"
for i in $(seq 1 72); do tab 'echo up' | grep -q up && { o "windows up after $((i*5)) s"; break; }; pt "adb devices" | grep -q "$SER.*device" && { o "FELL BACK TO ANDROID"; exit 2; }; sleep 5; done
sleep 30
o "--- regv"; tab 'powershell -NoProfile -ExecutionPolicy Bypass -File C:\ruan\ipab7\regv.ps1' | tee -a "$LOG"
o "--- diag"; tab 'C:\ruan\ipab6\ruan_diag.exe' | grep -E 'Smem|Glink|Crash' | tee -a "$LOG"
o "--- readwrite after boot"; tab 'dir /s /b C:\Windows\System32\DriverData\Qualcomm\TFTP\rfs\msm\mpss\readwrite' | head -20 | tee -a "$LOG"
o "--- qmi status"; tab 'cd C:\ruan\m2 && qmi_probe.exe' | tee -a "$LOG"
o "--- qmi online"; tab 'cd C:\ruan\m2 && qmi_probe.exe online' | tee -a "$LOG"
o "done"
