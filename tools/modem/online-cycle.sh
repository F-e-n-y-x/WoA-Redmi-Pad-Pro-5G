#!/bin/bash
# online-cycle.sh: tablet on THIS PC's USB. Fast reset -> fastboot boot uefi-mpss4 -> modem (TFTP fixed, cellular net adapter
# disabled) -> watch mode/registration/signal/crash for ~2 min. Nothing flashed.
set -u
H="$(cd "$(dirname "$0")" && pwd)"; W="$H/../.."; T= SER=<redacted>; IMG=/DATA/tank/ruan-win/out/uefi-mpss4.img
LOG="$W/logs/modem-online-$(date +%Y%m%d-%H%M%S).txt"
o() { echo "$(date +%T) $*" | tee -a "$LOG"; }
ip() { avahi-resolve -4 -n RUAN-PAD.local 2>/dev/null | awk '{print $2}'; }   # Wi-Fi IP changes on every reconnect
tab() { local a; a=$(ip); [ -n "$a" ] || return 1; timeout -k 5 90 sshpass -p ruan ssh -o StrictHostKeyChecking=no -o ConnectTimeout=8 -o ServerAliveInterval=5 -o ServerAliveCountMax=3 "ruan@$a" "$@" 2>&1; }
if [ "${1:-}" != watch ] && tab 'echo up' | grep -q up; then
  o "flush + fast reset"; tab 'del C:\ruan\mpss-start.log 2>nul & powershell -NoProfile -ExecutionPolicy Bypass -File C:\ruan\ipab8\flush.ps1' >/dev/null; sleep 15
  tab 'C:\ruan\ipab8\ruan_reboot.exe' >/dev/null; fi
[ "${1:-}" = watch ] || for i in $(seq 1 150); do fastboot devices | grep -q $SER && { o "fastboot after $((i*2)) s"; break; }; sleep 2; done
[ "${1:-}" = watch ] || fastboot -s $SER boot $IMG 2>&1 | tail -1 | tee -a "$LOG"
for i in $(seq 1 80); do tab 'echo up' | grep -q up && { o "windows up after $((i*5)) s"; break; }; sleep 5; done
until tab 'type C:\ruan\mpss-start.log' | grep -q IOCTL; do sleep 5; done; tab 'type C:\ruan\mpss-start.log' | tee -a "$LOG"
for n in 1 2 3 4 5 6; do
  sleep 20; o "--- t+$((n*20)) s"
  tab 'C:\ruan\ipab6\ruan_diag.exe' | grep -E '435|Crash421' | tee -a "$LOG"
  tab 'cd C:\ruan\m2 && qmi_probe.exe caps' | grep -A3 -E 'Operating Mode\]|Serving System\]|Signal Strength\]|Band Capabilities\]' | grep -E '^\[|TLV 0x01|TLV 0x12|TLV 0x10 |TIMEOUT|FAILURE' | tee -a "$LOG"
done
o "done"
