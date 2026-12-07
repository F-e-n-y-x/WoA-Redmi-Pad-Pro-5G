#!/bin/bash
# mpss-cycle9.sh: after PDC platform MBN load (pending), proper restart -> RAM-boot -> startup task boots MPSS with
# writable EFS -> PDC state, DMS mode, online. Nothing flashed.
set -u
H="$(cd "$(dirname "$0")" && pwd)"; W="$H/../.."
T=ruan@192.168.11.161; P=root@192.168.11.17; SER=<redacted>; IMG=/tmp/uefi-mpss4.img
LOG="$W/logs/modem-hwmbn-$(date +%Y%m%d-%H%M%S).txt"
o() { echo "$(date +%T) $*" | tee -a "$LOG"; }
tab() { timeout 200 sshpass -p ruan ssh -o StrictHostKeyChecking=no -o ConnectTimeout=5 "$T" "$@" 2>&1; }
pt() { ssh -o BatchMode=yes "$P" "$@" 2>&1; }
sleep 30
tab 'del C:\ruan\mpss-start.log 2>nul & powershell -NoProfile -ExecutionPolicy Bypass -File C:\ruan\ipab8\flush.ps1' | tee -a "$LOG"
o "proper restart"; tab 'shutdown /r /t 0 /f' >/dev/null
for i in $(seq 1 300); do pt "fastboot devices" | grep -q "$SER" && { o "fastboot after $((i*3)) s"; break; }; sleep 3; done
pt "fastboot -s $SER boot $IMG" | tail -1 | tee -a "$LOG"
for i in $(seq 1 72); do tab 'echo up' | grep -q up && { o "windows up after $((i*5)) s"; break; }; pt "adb devices" | grep -q "$SER.*device" && { o "FELL BACK TO ANDROID"; exit 2; }; sleep 5; done
sleep 60
o "--- startup task log"; tab 'type C:\ruan\mpss-start.log' | tee -a "$LOG"
o "--- diag"; tab 'C:\ruan\ipab6\ruan_diag.exe' | grep -E 'Smem|Glink|Crash' | tee -a "$LOG"
o "--- pdc"; tab 'cd C:\ruan\m2 && qmi_probe.exe pdc' | sed -n '/config type 0/,/config type 1/p' | tee -a "$LOG"
o "--- qmi status"; tab 'cd C:\ruan\m2 && qmi_probe.exe' | tee -a "$LOG"
o "--- qmi online"; tab 'cd C:\ruan\m2 && qmi_probe.exe online' | tee -a "$LOG"
o "done"
