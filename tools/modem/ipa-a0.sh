#!/bin/bash
# ipa-a0.sh: IPA QMI handshake probe. Modem boot task disabled for this boot, so our 0x31 server is published BEFORE MPSS.
set -u
H="$(cd "$(dirname "$0")" && pwd)"; W="$H/../.."; SER=<redacted>; IMG=/DATA/tank/ruan-win/out/uefi-mpss4.img
LOG="$W/logs/modem-ipa-a0-$(date +%Y%m%d-%H%M%S).txt"
o() { echo "$(date +%T) $*" | tee -a "$LOG"; }
ip() { avahi-resolve -4 -n RUAN-PAD.local 2>/dev/null | awk '{print $2}'; }
tab() { local a; a=$(ip); [ -n "$a" ] || return 1; timeout -k 5 ${TO:-60} sshpass -p ruan ssh -o StrictHostKeyChecking=no -o ConnectTimeout=8 -o ServerAliveInterval=10 "ruan@$a" "$@" 2>&1; }
up=0; for i in 1 2 3 4 5 6; do tab 'echo up' | grep -q up && { up=1; break; }; sleep 5; done
[ $up = 1 ] || { o "FAIL: tablet unreachable"; exit 1; }
a=$(ip); sshpass -p ruan scp -o StrictHostKeyChecking=no "$H/qmi_probe.exe" "ruan@$a:C:/ruan/m2/qmi_probe.exe"
o "disable modem boot task + flush + fast reset"; tab 'schtasks /change /tn RuanMpssBoot /disable >nul & powershell -NoProfile -ExecutionPolicy Bypass -File C:\ruan\ipab8\flush.ps1' | tee -a "$LOG"; sleep 15
tab 'C:\ruan\ipab8\ruan_reboot.exe' >/dev/null
for i in $(seq 1 150); do fastboot devices | grep -q $SER && { o "fastboot after $((i*2)) s"; break; }; sleep 2; done
fastboot devices | grep -q $SER || { o "FAIL: not in fastboot"; exit 1; }
timeout 60 fastboot -s $SER boot $IMG 2>&1 | tail -1 | tee -a "$LOG"
for i in $(seq 1 80); do tab 'echo up' | grep -q up && { o "windows up after $((i*5)) s"; break; }; sleep 5; done
sleep 10
o "--- ipasvc listener (150 s) started; modem boot in 10 s"
( TO=170 tab 'cd C:\ruan\m2 && qmi_probe.exe ipasvc 150' > /tmp/ipa-a0.txt 2>&1 ) &
sleep 10
o "--- boot modem"; tab 'powershell -NoProfile -ExecutionPolicy Bypass -File C:\ruan\ipab8\mpss-start.ps1; type C:\ruan\mpss-start.log' | tail -3 | tee -a "$LOG"
wait
grep -vE 'value hidden' /tmp/ipa-a0.txt | sed -n '/svc 0x31\|qbind\|from node\|->/p' | tee -a "$LOG"
o "--- modem health"; tab 'C:\ruan\ipab6\ruan_diag.exe' | grep -E '435|Crash421' | tee -a "$LOG"
o "--- re-enable modem boot task"; tab 'schtasks /change /tn RuanMpssBoot /enable' | tee -a "$LOG"
o "done"
