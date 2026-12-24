#!/bin/bash
# ipa-a1.sh: Android/Windows -> Windows with modem boot task off and onlogon task RuanIpaA1 (ipa-a1.ps1) on; RAM boot only.
set -u
H="$(cd "$(dirname "$0")" && pwd)"; W="$H/../.."; SER=<redacted>; IMG=/DATA/tank/ruan-win/out/uefi-mpss4.img
LOG="$W/logs/modem-ipa-a1-$(date +%Y%m%d-%H%M%S).txt"
o() { echo "$(date +%T) $*" | tee -a "$LOG"; }
ip() { avahi-resolve -4 -n RUAN-PAD.local 2>/dev/null | awk '{print $2}'; }
tab() { local a; a=$(ip); [ -n "$a" ] || return 1; timeout -k 5 ${TO:-60} sshpass -p ruan ssh -o StrictHostKeyChecking=no -o ConnectTimeout=8 "ruan@$a" "$@" 2>&1; }
fb_boot() { for i in $(seq 1 90); do fastboot devices | grep -q $SER && break; sleep 2; done
  fastboot devices | grep -q $SER || { o "FAIL: not in fastboot"; exit 1; }
  timeout 60 fastboot -s $SER boot $IMG 2>&1 | tail -1 | tee -a "$LOG"
  for i in $(seq 1 80); do tab 'echo up' | grep -q up && { o "windows up after $((i*5)) s"; return 0; }; sleep 5; done; o "FAIL: windows not up"; exit 1; }
reset() { tab 'powershell -NoProfile -ExecutionPolicy Bypass -File C:\ruan\ipab8\flush.ps1' >/dev/null; sleep 10; TO=15 tab 'C:\ruan\ipab8\ruan_reboot.exe' >/dev/null; }
if ! tab 'echo up' | grep -q up; then adb devices | grep -qw device && { o "android -> bootloader"; adb reboot bootloader; }; fb_boot; fi
a=$(ip); sshpass -p ruan scp -o StrictHostKeyChecking=no "$H/qmi_probe.exe" "ruan@$a:C:/ruan/m2/qmi_probe.exe"; sshpass -p ruan scp -o StrictHostKeyChecking=no "$H/ipa-a1.ps1" "ruan@$a:C:/ruan/ipa-a1.ps1"
o "tasks: RuanMpssBoot off, RuanIpaA0 off, RuanIpaA1 on"
tab 'schtasks /change /tn RuanMpssBoot /disable >nul & schtasks /change /tn RuanIpaA0 /disable >nul 2>&1 & schtasks /create /f /tn RuanIpaA1 /sc onlogon /ru SYSTEM /rl HIGHEST /tr "powershell -NoProfile -ExecutionPolicy Bypass -File C:\ruan\ipa-a1.ps1"' | tee -a "$LOG"
o "fast reset"; reset; fb_boot
o "waiting for C:\\ruan\\ipa-a1.txt DONE (max 10 min)"
for i in $(seq 1 60); do tab 'type C:\ruan\ipa-a1.txt' | grep -q DONE && break; sleep 10; done
tab 'type C:\ruan\ipa-a1.txt' | tee -a "$LOG"
o "restore: RuanIpaA1 off, RuanMpssBoot on"; tab 'schtasks /change /tn RuanIpaA1 /disable & schtasks /change /tn RuanMpssBoot /enable' | tee -a "$LOG"
o done
