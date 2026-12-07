#!/bin/bash
# ipa-cycle11.sh: Android -> RAM-boot Windows -> install ruanipab 1.0.0.10 (SMP2P "ipa" valid bit answered before PAS)
# -> proper restart -> RAM-boot -> QMP rc, radio caps, online. Nothing flashed.
set -u
H="$(cd "$(dirname "$0")" && pwd)"; W="$H/../.."
T=ruan@192.168.11.161; P=root@192.168.11.17; SER=<redacted>; IMG=/tmp/uefi-mpss4.img
LOG="$W/logs/modem-ipa-$(date +%Y%m%d-%H%M%S).txt"
o() { echo "$(date +%T) $*" | tee -a "$LOG"; }
tab() { timeout 200 sshpass -p ruan ssh -o StrictHostKeyChecking=no -o ConnectTimeout=5 "$T" "$@" 2>&1; }
pt() { ssh -o BatchMode=yes "$P" "$@" 2>&1; }
wait_fb() { for i in $(seq 1 "$1"); do pt "fastboot devices" | grep -q "$SER" && { o "fastboot after $((i*3)) s"; return 0; }; sleep 3; done; o "FAIL no fastboot"; exit 1; }
boot_win() { pt "fastboot -s $SER boot $IMG" | tail -1 | tee -a "$LOG"
  for i in $(seq 1 72); do tab 'echo up' | grep -q up && { o "windows up after $((i*5)) s"; return 0; }; pt "adb devices" | grep -q "$SER.*device" && { o "FELL BACK TO ANDROID"; exit 2; }; sleep 5; done; o "FAIL no windows"; exit 3; }
pt "adb devices" | grep -q "$SER.*device" && { o "android -> bootloader"; pt "adb -s $SER reboot bootloader"; }
wait_fb 60; boot_win; sleep 15
tab 'mkdir C:\ruan\ipab10 2>nul' >/dev/null
sshpass -p ruan scp -o StrictHostKeyChecking=no "$W"/drivers/ruanipab/out/ruanipab.{sys,inf,cat} "$H"/regv.ps1 "$T:C:/ruan/ipab10/" 2>&1 | tail -1
sshpass -p ruan scp -o StrictHostKeyChecking=no "$H"/regv.ps1 "$T:C:/ruan/ipab8/regv.ps1" 2>&1 | tail -1
sshpass -p ruan scp -o StrictHostKeyChecking=no "$H"/qmi_probe.exe "$T:C:/ruan/m2/qmi_probe.exe" 2>&1 | tail -1
tab 'cd C:\ruan\ipab10 && pnputil /add-driver ruanipab.inf /install' | grep -E 'Published|added|reboot' | tee -a "$LOG"
tab 'del C:\ruan\mpss-start.log 2>nul & powershell -NoProfile -ExecutionPolicy Bypass -File C:\ruan\ipab8\flush.ps1' | tee -a "$LOG"
sleep 20; o "proper restart"; tab 'shutdown /r /t 0 /f' >/dev/null
wait_fb 300; boot_win; sleep 60
o "--- startup task log"; tab 'type C:\ruan\mpss-start.log' | tee -a "$LOG"
o "--- regv"; tab 'powershell -NoProfile -ExecutionPolicy Bypass -File C:\ruan\ipab8\regv.ps1' | tee -a "$LOG"
o "--- diag"; tab 'C:\ruan\ipab6\ruan_diag.exe' | grep -E 'Smem|Glink|Crash' | tee -a "$LOG"
o "--- caps"; tab 'cd C:\ruan\m2 && qmi_probe.exe caps' | grep -A3 -E 'Operating Mode|Get Capabilities|Band Capabilities|RF Band' | tee -a "$LOG"
o "--- online"; tab 'cd C:\ruan\m2 && qmi_probe.exe online' | grep -E 'ONLINE|t\+(5|30|60) s|TLV 0x01 len 1:|TLV 0x01 len 6|TLV 0x12|TLV 0x14|RESULT' | tee -a "$LOG"
o "done"
