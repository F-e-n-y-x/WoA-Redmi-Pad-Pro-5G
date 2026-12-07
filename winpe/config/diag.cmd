@echo off
setlocal enabledelayedexpansion
color 1F
echo == RUAN WINDOWS CONFIG (ruan.cfg + RuanControl + RDP + firewall off; + touch driver if X:\ruan\touch) == & ver
set L=X:\log.txt
echo [W] wpeinit !time! & wpeinit
(echo select disk 1& echo offline disk noerr& echo select disk 2& echo offline disk noerr& echo select disk 3& echo offline disk noerr& echo select disk 4& echo offline disk noerr& echo select disk 5& echo offline disk noerr& echo select disk 0& echo online disk noerr& echo rescan& echo select disk 0& echo attributes disk clear readonly noerr& echo select partition 22& echo assign letter=S& echo select partition 23& echo assign letter=W& echo select partition 24& echo assign letter=T& echo list disk& echo list volume& echo exit) > X:\dp.txt
diskpart /s X:\dp.txt > %L% 2>&1
vol S: | find "ESP" >nul || (echo [ABORT] S: not ESP>> %L% & goto end)
vol W: | find "Windows" >nul || (echo [ABORT] W: not Windows>> %L% & goto end)
vol T: | find "STAGE" >nul || (echo [ABORT] T: not STAGE>> %L% & goto end)
if not exist W:\Windows\System32\config\SOFTWARE (echo [ABORT] no W:\Windows\System32\config\SOFTWARE>> %L% & goto end)
if not exist W:\Windows\System32\config\SYSTEM (echo [ABORT] no W:\Windows\System32\config\SYSTEM>> %L% & goto end)
if exist W:\hiberfil.sys echo [W] note: W:\hiberfil.sys present>> %L%

echo [1] ruan.cfg !time!>> %L%
mkdir S:\ruan 2>nul
copy /y X:\ruan\ruan.cfg S:\ruan\ruan.cfg >> %L% 2>&1
type S:\ruan\ruan.cfg >> %L%

echo [2] RuanControl !time!>> %L%
mkdir "W:\Program Files\RuanControl" 2>nul
copy /y X:\ruan\RuanControl.exe "W:\Program Files\RuanControl\RuanControl.exe" >> %L% 2>&1
mkdir W:\ProgramData\ruan 2>nul
copy /y X:\ruan\setup.cmd W:\ProgramData\ruan\setup.cmd >> %L% 2>&1
copy /y X:\ruan\RuanControl-task.xml W:\ProgramData\ruan\RuanControl-task.xml >> %L% 2>&1
dir "W:\Program Files\RuanControl" W:\ProgramData\ruan | find "/" >> %L%

reg load HKLM\OFFSYS W:\Windows\System32\config\SYSTEM >> %L% 2>&1 || (echo [ABORT] SYSTEM hive load failed>> %L% & goto end)
reg query HKLM\OFFSYS\Select /v Current >> %L% 2>&1
set K=HKLM\OFFSYS\ControlSet001\Services\RuanSetup
reg add %K% /v Type /t REG_DWORD /d 16 /f >> %L% 2>&1
reg add %K% /v Start /t REG_DWORD /d 2 /f >> %L% 2>&1
reg add %K% /v ErrorControl /t REG_DWORD /d 0 /f >> %L% 2>&1
reg add %K% /v ObjectName /t REG_SZ /d LocalSystem /f >> %L% 2>&1
reg add %K% /v DisplayName /t REG_SZ /d "Ruan one-shot setup" /f >> %L% 2>&1
reg add %K% /v DependOnService /t REG_MULTI_SZ /d Schedule /f >> %L% 2>&1
reg add %K% /v ImagePath /t REG_EXPAND_SZ /d "C:\Windows\System32\cmd.exe /c C:\ProgramData\ruan\setup.cmd" /f >> %L% 2>&1
reg query %K% >> %L% 2>&1

echo [3] RDP on, firewall off !time!>> %L%
reg add "HKLM\OFFSYS\ControlSet001\Control\Terminal Server" /v fDenyTSConnections /t REG_DWORD /d 0 /f >> %L% 2>&1
reg query "HKLM\OFFSYS\ControlSet001\Control\Terminal Server" /v fDenyTSConnections >> %L% 2>&1
for %%p in (DomainProfile StandardProfile PublicProfile) do (
	reg add HKLM\OFFSYS\ControlSet001\Services\SharedAccess\Parameters\FirewallPolicy\%%p /v EnableFirewall /t REG_DWORD /d 0 /f >> %L% 2>&1
	reg query HKLM\OFFSYS\ControlSet001\Services\SharedAccess\Parameters\FirewallPolicy\%%p /v EnableFirewall >> %L% 2>&1
)
reg unload HKLM\OFFSYS >> %L% 2>&1
echo [R] SYSTEM unload rc=!errorlevel!>> %L%

echo [4] auto-restart Run entry !time!>> %L%
reg load HKLM\OFFSW W:\Windows\System32\config\SOFTWARE >> %L% 2>&1 || (echo [ABORT] SOFTWARE hive load failed>> %L% & goto end)
set R=HKLM\OFFSW\Microsoft\Windows\CurrentVersion\Run
set AR=0
if exist T:\autorestart set AR=1
if exist X:\ruan\autorestart set AR=1
if !AR!==1 (
	reg add %R% /v RuanAutoRestart /t REG_SZ /d "shutdown /r /t 1200 /c \"ruan auto-restart\"" /f >> %L% 2>&1
) else (
	reg delete %R% /v RuanAutoRestart /f >nul 2>&1
	echo [4] no autorestart flag: RuanAutoRestart removed/absent>> %L%
)
reg query %R% >> %L% 2>&1
reg unload HKLM\OFFSW >> %L% 2>&1
echo [R] SOFTWARE unload rc=!errorlevel!>> %L%
if not exist X:\ruan\touch\ruantouchbb.inf goto done
xcopy /e /i /y X:\ruan\touch W:\ProgramData\ruan\touch\ >> %L% 2>&1
rem [5] touch driver (pe-TOUCH only): test cert into offline Root + TrustedPublisher, testsigning, dism /Add-Driver
set TL=X:\touch.txt
echo [5] touch driver !time!> %TL%
reg load HKLM\OFFSW W:\Windows\System32\config\SOFTWARE >> %TL% 2>&1 || (echo [ABORT] [5] SOFTWARE hive load failed>> %TL% & goto touchend)
reg import X:\ruan\touch\cert.reg >> %TL% 2>&1
echo [5] cert reg import rc=!errorlevel!>> %TL%
set /p TH=<X:\ruan\touch\thumb.txt
echo [5] cert thumbprint !TH!>> %TL%
for %%s in (ROOT TrustedPublisher) do reg query HKLM\OFFSW\Microsoft\SystemCertificates\%%s\Certificates\!TH! /v Blob >nul 2>&1 && echo [5] cert in %%s OK>> %TL% || echo [5] cert in %%s FAIL>> %TL%
reg unload HKLM\OFFSW >> %TL% 2>&1
echo [R] SOFTWARE unload rc=!errorlevel!>> %TL%
bcdedit /store S:\EFI\Microsoft\Boot\BCD /set {default} testsigning on >> %TL% 2>&1
bcdedit /store S:\EFI\Microsoft\Boot\BCD /enum {default} | findstr /i "testsigning nointegritychecks" >> %TL% 2>&1
dism /Image:W:\ /Add-Driver /Driver:X:\ruan\touch\ruantouchbb.inf /ForceUnsigned /LogPath:X:\dism-touch.log >> %TL% 2>&1
echo [5] dism add-driver rc=!errorlevel!>> %TL%
dism /Image:W:\ /Get-Drivers /Format:Table >> %TL% 2>&1
if exist W:\Windows\System32\drivers\nt36532_boe.bin (echo [5] fw in drivers OK>> %TL%) else echo [5] fw not in drivers yet (INF copies it on device install)>> %TL%
:touchend
type %TL% >> %L%
copy /y %TL% T:\ruan-touch-log.txt >nul 2>&1
type X:\dism-touch.log >> T:\ruan-touch-log.txt 2>nul
:done
echo [OK] config done !time!>> %L%

:end
reg unload HKLM\OFFSYS >nul 2>&1
reg unload HKLM\OFFSW >nul 2>&1
cls
echo == SUMMARY ==
type %L% | findstr /i /l "ABORT error fail rc= OK [1] [2] [3] [4] [5] [R] 0x testsigning"
copy /y %L% T:\ruan-config-log.txt >nul 2>&1
for /l %%i in (1,1,24) do (timeout /t 5 /nobreak >nul)
