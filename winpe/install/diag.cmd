@echo off
setlocal enabledelayedexpansion
color 1F
echo == RUAN WINDOWS INSTALL v2 (format + dism + bcdboot) == & ver
echo [W] wpeinit !time! & wpeinit
(echo select disk 1& echo offline disk noerr& echo select disk 2& echo offline disk noerr& echo select disk 3& echo offline disk noerr& echo select disk 4& echo offline disk noerr& echo select disk 5& echo offline disk noerr& echo select disk 0& echo online disk noerr& echo rescan& echo select disk 0& echo attributes disk clear readonly noerr& echo select partition 22& echo assign letter=S& echo select partition 23& echo assign letter=W& echo select partition 24& echo assign letter=T& echo list disk& echo list volume& echo exit) > X:\dp.txt
diskpart /s X:\dp.txt > X:\log.txt 2>&1
vol S: | find "ESP" >nul || (echo [ABORT] S: not ESP>> X:\log.txt & goto end)
vol T: | find "STAGE" >nul || (echo [ABORT] T: not STAGE>> X:\log.txt & goto end)
if not exist T:\install.swm (echo [ABORT] no install.swm>> X:\log.txt & goto end)
echo [F] format W: !time!>> X:\log.txt
format W: /FS:NTFS /Q /V:Windows /Y >> X:\log.txt 2>&1
vol W: | find "Windows" >nul || (echo [ABORT] W: format failed>> X:\log.txt & goto end)
echo [D] dism apply !time!>> X:\log.txt
dism /Apply-Image /ImageFile:T:\install.swm /SWMFile:T:\install*.swm /Index:1 /ApplyDir:W:\ /Compact >> X:\log.txt 2>&1
echo [D] dism rc=!errorlevel! !time!>> X:\log.txt
if not exist W:\Windows\System32\ntoskrnl.exe (echo [ABORT] no Windows after dism>> X:\log.txt & goto end)
mkdir W:\Windows\Panther 2>nul
copy /y T:\unattend.xml W:\Windows\Panther\unattend.xml >> X:\log.txt
reg load HKLM\OFFSYS W:\Windows\System32\config\SYSTEM >> X:\log.txt 2>&1
reg add HKLM\OFFSYS\ControlSet001\Services\partmgr\Parameters /v SanPolicy /t REG_DWORD /d 3 /f >> X:\log.txt 2>&1
reg unload HKLM\OFFSYS >> X:\log.txt 2>&1
echo [B] bcdboot !time!>> X:\log.txt
bcdboot W:\Windows /s S: /f UEFI /l en-us >> X:\log.txt 2>&1
echo [B] bcdboot rc=!errorlevel!>> X:\log.txt
bcdedit /store S:\EFI\Microsoft\Boot\BCD /set {default} testsigning on >> X:\log.txt 2>&1
bcdedit /store S:\EFI\Microsoft\Boot\BCD /set {default} nointegritychecks on >> X:\log.txt 2>&1
bcdedit /store S:\EFI\Microsoft\Boot\BCD /set {default} recoveryenabled no >> X:\log.txt 2>&1
bcdedit /store S:\EFI\Microsoft\Boot\BCD /set {bootmgr} timeout 0 >> X:\log.txt 2>&1
rd /s /q S:\EFI\Boot
if exist S:\EFI\Microsoft\Boot\bootmgfw.efi (echo [B] bootmgfw.efi OK>> X:\log.txt) else (echo [B] NO bootmgfw.efi>> X:\log.txt)
echo [OK] install done !time!>> X:\log.txt
copy /y X:\log.txt T:\ruan-install-log.txt >nul
:end
cls
echo == SUMMARY ==
type X:\log.txt | findstr /i "ABORT error fail rc= OK Volume [F] [D] [B] successfully completed"
copy /y X:\log.txt T:\ruan-install-log.txt >nul 2>&1
for /l %%i in (1,1,24) do (timeout /t 5 /nobreak >nul)
