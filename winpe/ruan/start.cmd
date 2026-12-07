@echo off
reg add HKCU\Console /v FontSize /t REG_DWORD /d 0x00300000 /f >nul
reg add HKCU\Console /v FaceName /t REG_SZ /d Consolas /f >nul
reg add HKCU\Console /v ScreenBufferSize /t REG_DWORD /d 0x0bb8003c /f >nul
reg add HKCU\Console /v WindowSize /t REG_DWORD /d 0x0032003c /f >nul
start "ruan" /wait cmd /c X:\ruan\diag.cmd
start "after" cmd /k echo diag.cmd exited with %errorlevel% - no auto reboot in this build
X:\Windows\System32\timeout.exe /t 600 /nobreak
wpeutil reboot
