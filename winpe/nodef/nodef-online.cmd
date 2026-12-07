@echo off
setlocal enabledelayedexpansion
rem One-shot (HKLM RunOnce RuanNoDef, set by pe-NODEF): Disable (or Enable on undo) the Defender scheduled tasks.
rem Also safe to run by hand as admin, e.g. over SSH: C:\ProgramData\ruan\nodef-online.cmd Disable
set A=%1
if "%A%"=="" set A=Disable
set L=C:\ProgramData\ruan\nodef-online-log.txt
echo == %date% %time% /%A% user=%USERNAME%>> %L%
net session >nul 2>&1 || echo not elevated: schtasks /change will fail, run it as admin>> %L%
for %%t in ("Windows Defender Cache Maintenance" "Windows Defender Cleanup" "Windows Defender Scheduled Scan" "Windows Defender Verification") do (
	schtasks /change /tn "\Microsoft\Windows\Windows Defender\%%~t" /%A% >> %L% 2>&1
	echo %%~t /%A% rc=!errorlevel!>> %L%
	schtasks /query /tn "\Microsoft\Windows\Windows Defender\%%~t" /fo list | findstr /i "TaskName Status" >> %L% 2>&1
)
sc query WinDefend | findstr /i STATE >> %L% 2>&1
