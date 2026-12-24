#!/bin/bash
# airtel-cs.sh: fast reset -> boot -> modem; CS-only (power cycle) BEFORE activating the SIM, provision card 1 (Airtel),
# check registration/health, then arm the SMS listener (stdout only -> /tmp/sms-listen.txt, never the repo).
set -u
H="$(cd "$(dirname "$0")" && pwd)"; W="$H/../.."; SER=<redacted>; IMG=/DATA/tank/ruan-win/out/uefi-mpss4.img
LOG="$W/logs/modem-airtelcs-$(date +%Y%m%d-%H%M%S).txt"
o() { echo "$(date +%T) $*" | tee -a "$LOG"; }
ip() { avahi-resolve -4 -n RUAN-PAD.local 2>/dev/null | awk '{print $2}'; }
tab() { local a; a=$(ip); [ -n "$a" ] || return 1; timeout -k 5 ${TO:-90} sshpass -p ruan ssh -o StrictHostKeyChecking=no -o ConnectTimeout=8 -o ServerAliveInterval=10 "ruan@$a" "$@" 2>&1; }
up=0; for i in 1 2 3 4 5 6; do tab 'echo up' | grep -q up && { up=1; break; }; sleep 5; done
if [ $up = 1 ]; then o "flush + fast reset"; tab 'del C:\ruan\mpss-start.log 2>nul & powershell -NoProfile -ExecutionPolicy Bypass -File C:\ruan\ipab8\flush.ps1' >/dev/null; sleep 15; tab 'C:\ruan\ipab8\ruan_reboot.exe' >/dev/null; fi
for i in $(seq 1 150); do fastboot devices | grep -q $SER && { o "fastboot after $((i*2)) s"; break; }; sleep 2; done
fastboot devices | grep -q $SER || { o "FAIL: tablet not in fastboot (reset did not happen)"; exit 1; }
timeout 60 fastboot -s $SER boot $IMG 2>&1 | tail -1 | tee -a "$LOG"
for i in $(seq 1 80); do tab 'echo up' | grep -q up && { o "windows up after $((i*5)) s"; break; }; sleep 5; done
a=$(ip); sshpass -p ruan scp -o StrictHostKeyChecking=no "$H/qmi_probe.exe" "ruan@$a:C:/ruan/m2/qmi_probe.exe"
until tab 'type C:\ruan\mpss-start.log' | grep -q IOCTL; do sleep 5; done; sleep 15
o '--- (csonly now sent right after activation)'
o "--- provision"; tab 'cd C:\ruan\m2 && qmi_probe.exe provision cs' | sed -n '/card status/,$p' | grep -E 'card|Provisioning|SSP|result|TLV 0x1[18]' | tee -a "$LOG"
for n in 1 2 3 4; do sleep 20; o "--- t+$((n*20)) s"
  tab 'C:\ruan\ipab6\ruan_diag.exe' | grep -E '435|Crash421' | tee -a "$LOG"
  tab 'cd C:\ruan\m2 && qmi_probe.exe' | grep -A4 -E 'Operating Mode\]|Signal Strength\]|Serving System\]' | grep -E 'TLV 0x01|TIMEOUT' | tee -a "$LOG"
done
o "--- SMS listener armed (10 min)"; TO=660 tab 'cd C:\ruan\m2 && qmi_probe.exe sms 600' > /tmp/sms-listen.txt 2>&1
o "done"
