@echo off
set L=C:\ProgramData\ruan\logs\wu-off.log
echo ==== wu-off %DATE% %TIME% >> %L%
for %%s in (wuauserv UsoSvc WaaSMedicSvc) do (
  sc stop %%s >> %L% 2>&1
  reg add HKLM\SYSTEM\CurrentControlSet\Services\%%s /v Start /t REG_DWORD /d 4 /f >> %L% 2>&1
)
reg add HKLM\SOFTWARE\Policies\Microsoft\Windows\WindowsUpdate\AU /v NoAutoUpdate /t REG_DWORD /d 1 /f >> %L% 2>&1
reg add HKLM\SOFTWARE\Policies\Microsoft\Windows\WindowsUpdate /v DoNotConnectToWindowsUpdateInternetLocations /t REG_DWORD /d 1 /f >> %L% 2>&1
reg add HKLM\SOFTWARE\Policies\Microsoft\Windows\WindowsUpdate /v ExcludeWUDriversInQualityUpdate /t REG_DWORD /d 1 /f >> %L% 2>&1
reg add HKLM\SOFTWARE\Policies\Microsoft\Windows\WindowsUpdate /v WUServer /t REG_SZ /d http://127.0.0.1 /f >> %L% 2>&1
reg add HKLM\SOFTWARE\Policies\Microsoft\Windows\WindowsUpdate /v WUStatusServer /t REG_SZ /d http://127.0.0.1 /f >> %L% 2>&1
reg add HKLM\SOFTWARE\Policies\Microsoft\Windows\WindowsUpdate\AU /v UseWUServer /t REG_DWORD /d 1 /f >> %L% 2>&1
for %%t in ("\Microsoft\Windows\UpdateOrchestrator\Schedule Scan" "\Microsoft\Windows\UpdateOrchestrator\Schedule Scan Static Task" "\Microsoft\Windows\UpdateOrchestrator\Report policies" "\Microsoft\Windows\UpdateOrchestrator\UpdateModelTask" "\Microsoft\Windows\UpdateOrchestrator\USO_UxBroker" "\Microsoft\Windows\WindowsUpdate\Scheduled Start") do schtasks /change /tn %%t /disable >> %L% 2>&1
echo ==== done >> %L%
