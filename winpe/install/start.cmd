@echo off
reg add HKCU\Console /v FontSize /t REG_DWORD /d 0x00380000 /f >nul
reg add HKCU\Console /v FaceName /t REG_SZ /d Consolas /f >nul
reg add HKCU\Console /v ScreenBufferSize /t REG_DWORD /d 0x0bb80046 /f >nul
reg add HKCU\Console /v WindowSize /t REG_DWORD /d 0x003c0046 /f >nul
start "ruan" /wait cmd /c X:\ruan\diag.cmd
wpeutil reboot
