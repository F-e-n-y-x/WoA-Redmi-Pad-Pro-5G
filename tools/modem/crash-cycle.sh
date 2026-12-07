#!/bin/bash
# crash-cycle.sh: reboot the tablet into uefi-mpss4.img via potter, then sample modem state (ruanipab 1.0.0.6 diag +
# qmi_probe) every 15 s for 4 min to catch the MPSS fatal and its SMEM 421 crash reason. RAM boot only, nothing flashed.
# Needs: potter key auth (root@192.168.11.17), tablet SSH ruan/ruan at 192.168.11.161.
set -u
T=ruan@192.168.11.161; P=root@192.168.11.17; SER=<redacted>; IMG=/tmp/uefi-mpss4.img
LOG="$(dirname "$0")/../../logs/modem-crash-$(date +%Y%m%d-%H%M%S).txt"
o() { echo "$(date +%T) $*" | tee -a "$LOG"; }
tab() { timeout 60 sshpass -p ruan ssh -o StrictHostKeyChecking=no -o ConnectTimeout=5 "$T" "$@" 2>&1; }
o "reboot tablet"; tab 'shutdown /r /t 0 /f' >/dev/null
for i in $(seq 1 180); do                           # up to 15 min (Windows restart can hang 6-9 min)
  if ssh -o BatchMode=yes "$P" "fastboot devices" 2>/dev/null | grep -q "$SER"; then o "fastboot after $((i*5)) s"; break; fi
  sleep 5
done
ssh -o BatchMode=yes "$P" "fastboot devices" | grep -q "$SER" || { o "FAIL: no fastboot after 15 min (force Power+Vol-down)"; exit 1; }
ssh -o BatchMode=yes "$P" "fastboot -s $SER boot $IMG" 2>&1 | tee -a "$LOG"
for i in $(seq 1 60); do tab 'echo up' | grep -q up && { o "windows up after $((i*5)) s"; break; }; sleep 5; done
o "ipab driver: $(tab 'powershell -NoProfile -Command "(Get-PnpDevice | ? InstanceId -like ACPI*RUAN0AD7* | Get-PnpDeviceProperty DEVPKEY_Device_DriverVersion).Data"' | tr -d '\r')"
for n in $(seq 0 16); do
  o "--- sample $n"
  tab 'C:\ruan\ipab6\ruan_diag.exe' | grep -E 'Smem|Glink|Crash' | tee -a "$LOG"
  [ $((n % 4)) -eq 0 ] && tab 'cd C:\ruan\m2 && qmi_probe.exe' | tee -a "$LOG"
  sleep 15
done
o "done"
