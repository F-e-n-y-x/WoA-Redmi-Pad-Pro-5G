@echo off
setlocal enabledelayedexpansion
color 1F
echo == RUAN WINDOWS 11 PRO INSTALL (format + dism + payload + bcdboot) == & ver
rem Install v2 flow (winpe/install/diag.cmd) + payload from X:\ruan\payload: unattend-pro, ruan-setup.cmd, SetupComplete.cmd,
rem touch driver + test cert (offline Root/TrustedPublisher), OpenSSH cab/zip + key, RuanControl.exe, ruan.cfg; WU off + RDP offline.
set L=X:\log.txt
set P=X:\ruan\payload
echo [W] wpeinit !time! & wpeinit
(echo select disk 1& echo offline disk noerr& echo select disk 2& echo offline disk noerr& echo select disk 3& echo offline disk noerr& echo select disk 4& echo offline disk noerr& echo select disk 5& echo offline disk noerr& echo select disk 0& echo online disk noerr& echo rescan& echo select disk 0& echo attributes disk clear readonly noerr& echo select partition 22& echo assign letter=S& echo select partition 23& echo assign letter=W& echo select partition 24& echo assign letter=T& echo list disk& echo list volume& echo exit) > X:\dp.txt
diskpart /s X:\dp.txt > %L% 2>&1
vol S: | find "ESP" >nul || (echo [ABORT] S: not ESP>> %L% & goto end)
vol T: | find "STAGE" >nul || (echo [ABORT] T: not STAGE>> %L% & goto end)
if not exist T:\install.swm (echo [ABORT] no T:\install.swm>> %L% & goto end)
if not exist T:\PRO.txt (echo [ABORT] T: holds no Pro media marker PRO.txt: old stage?>> %L% & goto end)
if not exist %P%\unattend.xml (echo [ABORT] no payload in the WIM>> %L% & goto end)
type T:\PRO.txt >> %L%

echo [F] format W: !time!>> %L%
format W: /FS:NTFS /Q /V:Windows /Y >> %L% 2>&1
vol W: | find "Windows" >nul || (echo [ABORT] W: format failed>> %L% & goto end)
echo [D] dism apply !time!>> %L%
dism /Apply-Image /ImageFile:T:\install.swm /SWMFile:T:\install*.swm /Index:1 /ApplyDir:W:\ /Compact >> %L% 2>&1
echo [D] dism rc=!errorlevel! !time!>> %L%
if not exist W:\Windows\System32\ntoskrnl.exe (echo [ABORT] no Windows after dism>> %L% & goto end)

echo [U] unattend + payload !time!>> %L%
mkdir W:\Windows\Panther 2>nul
copy /y %P%\unattend.xml W:\Windows\Panther\unattend.xml >> %L% 2>&1
mkdir W:\Windows\Setup\Scripts 2>nul
copy /y %P%\SetupComplete.cmd W:\Windows\Setup\Scripts\SetupComplete.cmd >> %L% 2>&1
xcopy /e /i /y %P%\ruan W:\ProgramData\ruan\ >> %L% 2>&1
mkdir "W:\Program Files\RuanControl" 2>nul
copy /y %P%\RuanControl.exe "W:\Program Files\RuanControl\RuanControl.exe" >> %L% 2>&1
for %%f in (W:\Windows\Panther\unattend.xml W:\Windows\Setup\Scripts\SetupComplete.cmd W:\ProgramData\ruan\ruan-setup.cmd W:\ProgramData\ruan\ruan-lite.ps1 W:\ProgramData\ruan\touch\ruantouchbb.inf W:\ProgramData\ruan\drivers\ruanbatt\ruanbatt.inf W:\ProgramData\ruan\drivers\ruanbuttons\ruanbuttons.inf W:\ProgramData\ruan\drivers\ruanbacklight\ruanbacklight.inf W:\ProgramData\ruan\ssh\administrators_authorized_keys W:\ProgramData\ruan\ssh\OpenSSH-ARM64.zip "W:\Program Files\RuanControl\RuanControl.exe") do if exist %%f (echo [U] OK %%f>> %L%) else (echo [U] MISSING %%f>> %L%)
mkdir S:\ruan 2>nul
copy /y %P%\ruan.cfg S:\ruan\ruan.cfg >> %L% 2>&1

echo [H] offline SYSTEM hive !time!>> %L%
reg load HKLM\OFFSYS W:\Windows\System32\config\SYSTEM >> %L% 2>&1 || (echo [ABORT] SYSTEM hive load failed>> %L% & goto end)
set C=HKLM\OFFSYS\ControlSet001
reg add %C%\Services\partmgr\Parameters /v SanPolicy /t REG_DWORD /d 3 /f >> %L% 2>&1
for %%s in (wuauserv UsoSvc WaaSMedicSvc) do (
	reg add %C%\Services\%%s /v Start /t REG_DWORD /d 4 /f >> %L% 2>&1
	reg query %C%\Services\%%s /v Start >> %L% 2>&1
)
reg add "%C%\Control\Terminal Server" /v fDenyTSConnections /t REG_DWORD /d 0 /f >> %L% 2>&1
for %%p in (DomainProfile StandardProfile PublicProfile) do reg add %C%\Services\SharedAccess\Parameters\FirewallPolicy\%%p /v EnableFirewall /t REG_DWORD /d 0 /f >> %L% 2>&1
reg unload HKLM\OFFSYS >> %L% 2>&1
echo [H] SYSTEM unload rc=!errorlevel!>> %L%

echo [H] offline SOFTWARE hive: WU policy + test cert !time!>> %L%
reg load HKLM\OFFSW W:\Windows\System32\config\SOFTWARE >> %L% 2>&1 || (echo [ABORT] SOFTWARE hive load failed>> %L% & goto end)
reg add HKLM\OFFSW\Policies\Microsoft\Windows\WindowsUpdate\AU /v NoAutoUpdate /t REG_DWORD /d 1 /f >> %L% 2>&1
reg import %P%\cert.reg >> %L% 2>&1
echo [H] cert reg import rc=!errorlevel!>> %L%
set /p TH=<%P%\thumb.txt
for %%s in (ROOT TrustedPublisher) do reg query HKLM\OFFSW\Microsoft\SystemCertificates\%%s\Certificates\!TH! /v Blob >nul 2>&1 && echo [H] cert in %%s OK>> %L% || echo [H] cert in %%s FAIL>> %L%
reg unload HKLM\OFFSW >> %L% 2>&1
echo [H] SOFTWARE unload rc=!errorlevel!>> %L%

echo [B] bcdboot !time!>> %L%
bcdboot W:\Windows /s S: /f UEFI /l en-us >> %L% 2>&1
echo [B] bcdboot rc=!errorlevel!>> %L%
bcdedit /store S:\EFI\Microsoft\Boot\BCD /set {default} testsigning on >> %L% 2>&1
bcdedit /store S:\EFI\Microsoft\Boot\BCD /set {default} nointegritychecks on >> %L% 2>&1
bcdedit /store S:\EFI\Microsoft\Boot\BCD /set {default} recoveryenabled no >> %L% 2>&1
bcdedit /store S:\EFI\Microsoft\Boot\BCD /set {bootmgr} timeout 0 >> %L% 2>&1
bcdedit /store S:\EFI\Microsoft\Boot\BCD /enum {default} | findstr /i "testsigning nointegritychecks" >> %L% 2>&1
rd /s /q S:\EFI\Boot
if exist S:\EFI\Microsoft\Boot\bootmgfw.efi (echo [B] bootmgfw.efi OK>> %L%) else (echo [B] NO bootmgfw.efi>> %L%)
echo [OK] install done !time!>> %L%

:end
reg unload HKLM\OFFSYS >nul 2>&1
reg unload HKLM\OFFSW >nul 2>&1
cls
echo == SUMMARY ==
type %L% | findstr /i /l "ABORT error fail MISSING rc= OK [F] [D] [B] [U] [H] successfully completed"
copy /y %L% T:\ruan-installpro-log.txt >nul 2>&1
for /l %%i in (1,1,24) do (timeout /t 5 /nobreak >nul)
