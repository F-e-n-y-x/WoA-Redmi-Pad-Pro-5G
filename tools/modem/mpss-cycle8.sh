#!/bin/bash
# mpss-cycle8.sh: re-install ruanipab 1.0.0.8 and apply it with a PROPER restart (fast reset lost the pending update); probe.
set -u
H="$(cd "$(dirname "$0")" && pwd)"; W="$H/../.."
T=ruan@192.168.11.161; P=root@192.168.11.17; SER=<redacted>; IMG=/tmp/uefi-mpss4.img
LOG="$W/logs/modem-defer8-$(date +%Y%m%d-%H%M%S).txt"
o() { echo "$(date +%T) $*" | tee -a "$LOG"; }
tab() { timeout 200 sshpass -p ruan ssh -o StrictHostKeyChecking=no -o ConnectTimeout=5 "$T" "$@" 2>&1; }
pt() { ssh -o BatchMode=yes "$P" "$@" 2>&1; }
tab 'mkdir C:\ruan\ipab8 2>nul' >/dev/null
sshpass -p ruan scp -o StrictHostKeyChecking=no "$W"/drivers/ruanipab/out/ruanipab.{sys,inf,cat} "$H"/{ruan_mpss_boot.exe,mpss-start.ps1,regv.ps1,flush.ps1,ruan_reboot.exe} "$T:C:/ruan/ipab8/" 2>&1 | tail -1
tab 'cd C:\ruan\ipab8 && pnputil /add-driver ruanipab.inf /install' | grep -E 'Published|added|reboot' | tee -a "$LOG"
tab 'reg add HKLM\SYSTEM\CurrentControlSet\Services\ruanipab\Parameters /v DeferMpssBoot /t REG_DWORD /d 1 /f' | tee -a "$LOG"
tab 'schtasks /create /tn RuanMpssBoot /sc onstart /ru SYSTEM /rl HIGHEST /tr "powershell -NoProfile -ExecutionPolicy Bypass -File C:\ruan\ipab8\mpss-start.ps1" /f' | tee -a "$LOG"
tab 'del C:\ruan\mpss-start.log 2>nul & powershell -NoProfile -ExecutionPolicy Bypass -File C:\ruan\ipab8\flush.ps1' | tee -a "$LOG"
sleep 30
o "proper restart (shutdown /r)"; tab 'shutdown /r /t 0 /f' >/dev/null
for i in $(seq 1 300); do pt "fastboot devices" | grep -q "$SER" && { o "fastboot after $((i*3)) s"; break; }; sleep 3; done
pt "fastboot -s $SER boot $IMG" | tail -1 | tee -a "$LOG"
for i in $(seq 1 72); do tab 'echo up' | grep -q up && { o "windows up after $((i*5)) s"; break; }; pt "adb devices" | grep -q "$SER.*device" && { o "FELL BACK TO ANDROID"; exit 2; }; sleep 5; done
o "--- driver: $(tab 'powershell -NoProfile -Command "(Get-PnpDevice | ? InstanceId -like *RUAN0AD7* | Get-PnpDeviceProperty DEVPKEY_Device_DriverVersion).Data"' | tr -d '\r')"
sleep 60
o "--- startup task log"; tab 'type C:\ruan\mpss-start.log' | tee -a "$LOG"
o "--- regv"; tab 'powershell -NoProfile -ExecutionPolicy Bypass -File C:\ruan\ipab8\regv.ps1' | tee -a "$LOG"
o "--- diag"; tab 'C:\ruan\ipab6\ruan_diag.exe' | grep -E 'Smem|Glink|Crash' | tee -a "$LOG"
o "--- qmi status"; tab 'cd C:\ruan\m2 && qmi_probe.exe' | tee -a "$LOG"
o "--- qmi online"; tab 'cd C:\ruan\m2 && qmi_probe.exe online' | tee -a "$LOG"
o "done"
