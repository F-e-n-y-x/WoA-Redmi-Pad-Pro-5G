#!/bin/bash
# tftp-fix-cycle.sh: tablet on THIS PC's USB. Fast reset -> fastboot boot uefi-mpss4 -> wait Windows -> modem caps + online.
set -u
H="$(cd "$(dirname "$0")" && pwd)"; W="$H/../.."; IP=${RUAN_IP:-192.168.10.107}; T=ruan@$IP; SER=<redacted>; IMG=/DATA/tank/ruan-win/out/uefi-mpss4.img
LOG="$W/logs/modem-tftpfix-$(date +%Y%m%d-%H%M%S).txt"
o() { echo "$(date +%T) $*" | tee -a "$LOG"; }
tab() { timeout 200 sshpass -p ruan ssh -o StrictHostKeyChecking=no -o ConnectTimeout=8 -o ServerAliveInterval=5 -o ServerAliveCountMax=3 "$T" "$@" 2>&1; }
o "flush + fast reset"; tab 'del C:\ruan\mpss-start.log 2>nul & powershell -NoProfile -ExecutionPolicy Bypass -File C:\ruan\ipab8\flush.ps1' | tee -a "$LOG"; sleep 15
tab 'C:\ruan\ipab8\ruan_reboot.exe' >/dev/null
for i in $(seq 1 120); do fastboot devices | grep -q $SER && { o "fastboot after $((i*2)) s"; break; }; sleep 2; done
fastboot -s $SER boot $IMG 2>&1 | tail -1 | tee -a "$LOG"
for i in $(seq 1 80); do tab 'echo up' | grep -q up && { o "windows up after $((i*5)) s"; break; }; sleep 5; done
until tab 'type C:\ruan\mpss-start.log' | grep -q IOCTL; do sleep 5; done; tab 'type C:\ruan\mpss-start.log' | tee -a "$LOG"
sleep 45
o "--- caps"; tab 'cd C:\ruan\m2 && qmi_probe.exe caps' | grep -A3 -E 'Operating Mode\]|Get Capabilities\]|Band Capabilities\]|RF Band' | grep -E '^\[|TLV 0x01|result' | tee -a "$LOG"
o "--- online"; tab 'cd C:\ruan\m2 && qmi_probe.exe online' | grep -E 'ONLINE|t\+(5|15|30|60) s|TLV 0x01 len 1:|TLV 0x01 len 6|TLV 0x12|TLV 0x14|RESULT|FAILURE' | tee -a "$LOG"
o "done"
