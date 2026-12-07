@echo off
rem Runs as SYSTEM twice: "specialize" (unattend RunSynchronous) and "complete" (C:\Windows\Setup\Scripts\SetupComplete.cmd,
rem after oobeSystem created the account, before the first logon). Every step is idempotent and logged.
setlocal
set R=C:\ProgramData\ruan
set L=%R%\setup-log.txt
echo ==== ruan-setup %1 %DATE% %TIME% >> %L%
whoami >> %L% 2>&1
if "%1"=="ssh" goto sshcfg

rem drivers moved to the complete pass: in specialize an untrusted-publisher prompt blocked setup (2026-12-03)

echo [wu] Windows Update off >> %L%
reg add HKLM\SOFTWARE\Policies\Microsoft\Windows\WindowsUpdate\AU /v NoAutoUpdate /t REG_DWORD /d 1 /f >> %L% 2>&1
reg add HKLM\SOFTWARE\Policies\Microsoft\Windows\WindowsUpdate /v DoNotConnectToWindowsUpdateInternetLocations /t REG_DWORD /d 1 /f >> %L% 2>&1
for %%s in (wuauserv UsoSvc WaaSMedicSvc) do (
	sc stop %%s >nul 2>&1
	reg add HKLM\SYSTEM\CurrentControlSet\Services\%%s /v Start /t REG_DWORD /d 4 /f >> %L% 2>&1
)

echo [rdp] >> %L%
reg add "HKLM\SYSTEM\CurrentControlSet\Control\Terminal Server" /v fDenyTSConnections /t REG_DWORD /d 0 /f >> %L% 2>&1
echo [pwr] Modern Standby/hibernate/fast startup off (FACP says Low Power S0 Idle, no PEP: idle blanks the panel for good) >> %L%
reg add HKLM\SYSTEM\CurrentControlSet\Control\Power /v PlatformAoAcOverride /t REG_DWORD /d 0 /f >> %L% 2>&1
reg add HKLM\SYSTEM\CurrentControlSet\Control\Power /v CsEnabled /t REG_DWORD /d 0 /f >> %L% 2>&1
reg add HKLM\SYSTEM\CurrentControlSet\Control\Power /v HibernateEnabled /t REG_DWORD /d 0 /f >> %L% 2>&1
reg add HKLM\SYSTEM\CurrentControlSet\Control\Power /v HibernateEnabledDefault /t REG_DWORD /d 0 /f >> %L% 2>&1
reg add "HKLM\SYSTEM\CurrentControlSet\Control\Session Manager\Power" /v HiberbootEnabled /t REG_DWORD /d 0 /f >> %L% 2>&1
if not "%1"=="complete" goto end

echo [pwr] powercfg: no hibernate, timeouts 0, power button + lid = do nothing (no Group Policy values on purpose) >> %L%
powercfg /hibernate off >> %L% 2>&1
for %%s in (monitor-timeout standby-timeout hibernate-timeout) do (powercfg /change %%s-ac 0 & powercfg /change %%s-dc 0)
for %%v in (setacvalueindex setdcvalueindex) do (
	powercfg /%%v SCHEME_CURRENT SUB_BUTTONS PBUTTONACTION 0 >> %L% 2>&1
	powercfg /%%v SCHEME_CURRENT SUB_BUTTONS LIDACTION 0 >> %L% 2>&1
)
powercfg /setactive SCHEME_CURRENT >> %L% 2>&1
powercfg /a > %R%\powercfg-a.txt 2>&1

echo [drv] trust test cert at runtime (offline hive import alone still prompted), then touch >> %L%
certutil -f -addstore Root %R%\touch\ruantest.cer >> %L% 2>&1
certutil -f -addstore TrustedPublisher %R%\touch\ruantest.cer >> %L% 2>&1
echo [drv] cert rc=%errorlevel% >> %L%
if exist %R%\touch\ruantouchbb.inf pnputil /add-driver %R%\touch\ruantouchbb.inf /install >> %L% 2>&1
echo [drv] touch pnputil rc=%errorlevel% >> %L%
echo [drv] battery, buttons, backlight: after PBUTTONACTION 0 above, so a power key press cannot sleep the tablet (no PEP/wake) >> %L%
rem backlight: installing touches no hardware; brightness is written only when the user moves the Ruan Fixes slider
if exist %R%\drivers\ruanbatt\ruanbatt.inf pnputil /add-driver %R%\drivers\ruanbatt\ruanbatt.inf /install >> %L% 2>&1
echo [drv] battery pnputil rc=%errorlevel% >> %L%
if exist %R%\drivers\ruanbuttons\ruanbuttons.inf pnputil /add-driver %R%\drivers\ruanbuttons\ruanbuttons.inf /install >> %L% 2>&1
echo [drv] buttons pnputil rc=%errorlevel% >> %L%
if exist %R%\drivers\ruanbacklight\ruanbacklight.inf pnputil /add-driver %R%\drivers\ruanbacklight\ruanbacklight.inf /install >> %L% 2>&1
echo [drv] backlight pnputil rc=%errorlevel% >> %L%

echo [user] >> %L%
net accounts /maxpwage:unlimited >> %L% 2>&1
rem shortcut: ComputerName RUAN-PAD differs from the user name now, so the plain name resolves to the user
net localgroup Administrators ruan /add >> %L% 2>&1
echo [user] localgroup add rc=%errorlevel% (1378/2 = already a member) >> %L%
powershell -NoProfile -Command "Set-LocalUser -Name ruan -PasswordNeverExpires $true" >> %L% 2>&1
net localgroup Administrators >> %L% 2>&1

echo [fw] rules for RDP + SSH (firewall itself is switched off offline by the WinPE session) >> %L%
netsh advfirewall firewall set rule group="@FirewallAPI.dll,-28752" new enable=Yes >> %L% 2>&1
netsh advfirewall firewall delete rule name="ruan SSH 22" >nul 2>&1
netsh advfirewall firewall add rule name="ruan SSH 22" dir=in action=allow protocol=TCP localport=22 >> %L% 2>&1

echo [ssh] >> %L%
sc query sshd >nul 2>&1 && goto sshcfg
if exist %R%\ssh\OpenSSH-Server-Package-arm64.cab dism /Online /Add-Package /PackagePath:%R%\ssh\OpenSSH-Server-Package-arm64.cab /NoRestart /Quiet >> %L% 2>&1
set rc=%errorlevel%
echo [ssh] FoD cab dism rc=%rc% >> %L%
rem 3010 = installed, finishes at the next boot: configure sshd then from a one-shot SYSTEM startup task (no second sshd)
if "%rc%"=="3010" (schtasks /create /tn "ruan ssh" /ru SYSTEM /sc onstart /tr "cmd /c %R%\ruan-setup.cmd ssh" /f >> %L% 2>&1 & goto app)
sc query sshd >nul 2>&1 && goto sshcfg
echo [ssh] no sshd after the cab: Win32-OpenSSH zip fallback >> %L%
powershell -NoProfile -ExecutionPolicy Bypass -Command "Expand-Archive -Force '%R%\ssh\OpenSSH-ARM64.zip' 'C:\Program Files'; & 'C:\Program Files\OpenSSH-ARM64\install-sshd.ps1'" >> %L% 2>&1
:sshcfg
sc config sshd start= auto >> %L% 2>&1
net start sshd >> %L% 2>&1
mkdir C:\ProgramData\ssh 2>nul
copy /y %R%\ssh\administrators_authorized_keys C:\ProgramData\ssh\administrators_authorized_keys >> %L% 2>&1
rem sshd ignores this file unless only Administrators + SYSTEM can access it (by SID: names are localized)
icacls C:\ProgramData\ssh\administrators_authorized_keys /inheritance:r /grant *S-1-5-32-544:F /grant *S-1-5-18:F >> %L% 2>&1
sc query sshd | findstr STATE >> %L% 2>&1
if "%1"=="ssh" (schtasks /delete /tn "ruan ssh" /f >> %L% 2>&1 & goto end)
:app

echo [app] Ruan Fixes logon task >> %L%
schtasks /create /tn "Ruan Fixes" /xml %R%\RuanControl-task.xml /f >> %L% 2>&1
echo [app] task rc=%errorlevel% >> %L%

rem last on purpose: admin, SSH, driver and app are done, so a failing trim cannot block access
echo [lite] ruan-lite.ps1 (log C:\ProgramData\ruan\logs\ruan-lite.log) >> %L%
if exist %R%\ruan-lite.ps1 powershell -NoProfile -ExecutionPolicy Bypass -File %R%\ruan-lite.ps1 >> %L% 2>&1
echo [lite] rc=%errorlevel% >> %L%
:end
echo ==== done %1 %TIME% >> %L%
exit /b 0
