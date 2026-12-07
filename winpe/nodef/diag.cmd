@echo off
setlocal enabledelayedexpansion
color 1F
rem Defender off, offline (Defender is not running in WinPE). Only W: registry hives + one file W:\ProgramData\ruan\nodef-online.cmd.
rem X:\ruan\undo present (UNDO=1 build) = put the defaults back instead. Log: T:\ruan-nodef-log.txt (stage partition).
set U=0& set TA=Disable
if exist X:\ruan\undo (set U=1& set TA=Enable)
echo == RUAN DEFENDER OFF (offline, undo=!U!) == & ver
set L=X:\log.txt
echo [W] wpeinit !time! & wpeinit
(echo select disk 1& echo offline disk noerr& echo select disk 2& echo offline disk noerr& echo select disk 3& echo offline disk noerr& echo select disk 4& echo offline disk noerr& echo select disk 5& echo offline disk noerr& echo select disk 0& echo online disk noerr& echo rescan& echo select disk 0& echo attributes disk clear readonly noerr& echo select partition 23& echo assign letter=W& echo select partition 24& echo assign letter=T& echo list disk& echo list volume& echo exit) > X:\dp.txt
diskpart /s X:\dp.txt > %L% 2>&1
echo [M] mode undo=!U! tasks=!TA!>> %L%
vol W: | find "Windows" >nul || (echo [ABORT] W: not Windows>> %L% & goto end)
vol T: | find "STAGE" >nul || (echo [ABORT] T: not STAGE>> %L% & goto end)
if not exist W:\Windows\System32\config\SOFTWARE (echo [ABORT] no W:\Windows\System32\config\SOFTWARE>> %L% & goto end)
if not exist W:\Windows\System32\config\SYSTEM (echo [ABORT] no W:\Windows\System32\config\SYSTEM>> %L% & goto end)
if exist W:\hiberfil.sys echo [W] note: W:\hiberfil.sys present>> %L%

echo [1] SYSTEM: service Start values !time!>> %L%
reg load HKLM\OFF_SYS W:\Windows\System32\config\SYSTEM >> %L% 2>&1 || (echo [ABORT] SYSTEM hive load failed>> %L% & goto end)
rem name:default Start (defaults read from the 26100.1 Pro WIM; MDCoreSvc/SgrmBroker/SgrmAgent are not in it = skipped)
set NS=0
set SV=WinDefend:2 WdNisSvc:3 WdNisDrv:3 WdFilter:0 WdBoot:0 Sense:3 SecurityHealthService:3 wscsvc:2 webthreatdefsvc:3 webthreatdefusersvc:2 MDCoreSvc:2 SgrmBroker:2 SgrmAgent:0
for /f %%c in ('reg query HKLM\OFF_SYS /k /f ControlSet0 ^| findstr /b HKEY_') do (
	for %%e in (%SV%) do for /f "tokens=1,2 delims=:" %%a in ("%%e") do call :SVC %%c %%a %%b
	rem per-user instances webthreatdefusersvc_xxxxx
	for /f %%k in ('reg query %%c\Services /k /f webthreatdefusersvc_ ^| findstr /b HKEY_') do call :SVC %%c %%~nxk 2
)
if !NS!==0 echo [S] no service Start changed in any ControlSet rc=1>> %L%
call :UNL HKLM\OFF_SYS

echo [2] SOFTWARE: policies, SmartScreen, Run !time!>> %L%
reg load HKLM\OFF_SW W:\Windows\System32\config\SOFTWARE >> %L% 2>&1 || (echo [ABORT] SOFTWARE hive load failed>> %L% & goto end)
set PD=HKLM\OFF_SW\Policies\Microsoft\Windows Defender
rem key value type off-data undo-data ("-" = delete the value on undo)
call :V "%PD%" DisableAntiSpyware REG_DWORD 1 -
call :V "%PD%" DisableAntiVirus REG_DWORD 1 -
for %%v in (DisableRealtimeMonitoring DisableBehaviorMonitoring DisableOnAccessProtection DisableScanOnRealtimeEnable DisableIOAVProtection) do call :V "%PD%\Real-Time Protection" %%v REG_DWORD 1 -
call :V "%PD%\Spynet" SpynetReporting REG_DWORD 0 -
call :V "%PD%\Spynet" SubmitSamplesConsent REG_DWORD 2 -
call :V "HKLM\OFF_SW\Microsoft\Windows Defender\Features" TamperProtection REG_DWORD 4 -
call :V "HKLM\OFF_SW\Policies\Microsoft\Windows Defender Security Center\Notifications" DisableNotifications REG_DWORD 1 -
call :V "HKLM\OFF_SW\Policies\Microsoft\Windows\System" EnableSmartScreen REG_DWORD 0 -
call :V "HKLM\OFF_SW\Microsoft\Windows\CurrentVersion\Explorer" SmartScreenEnabled REG_SZ Off -
call :V "HKLM\OFF_SW\Policies\Microsoft\Edge" SmartScreenEnabled REG_DWORD 0 -
call :V "HKLM\OFF_SW\Microsoft\Windows\CurrentVersion\AppHost" EnableWebContentEvaluation REG_DWORD 0 1

set RK=HKLM\OFF_SW\Microsoft\Windows\CurrentVersion\Run
reg query %RK% /v SecurityHealth 2>nul | findstr /i REG_ >> %L%
if !U!==1 (
	reg add %RK% /v SecurityHealth /t REG_EXPAND_SZ /d "%%windir%%\system32\SecurityHealthSystray.exe" /f >> %L% 2>&1
	echo [P] Run SecurityHealth restored rc=!errorlevel!>> %L%
) else (
	reg query %RK% /v SecurityHealth >nul 2>&1
	if errorlevel 1 (echo [P] Run SecurityHealth already absent>> %L%) else (
		reg delete %RK% /v SecurityHealth /f >> %L% 2>&1
		echo [P] Run SecurityHealth removed rc=!errorlevel!>> %L%
	)
)

rem Defender scheduled tasks: TaskCache is awkward offline, so a one-shot RunOnce runs schtasks at the next admin logon
mkdir W:\ProgramData\ruan 2>nul
copy /y X:\ruan\nodef-online.cmd W:\ProgramData\ruan\nodef-online.cmd >> %L% 2>&1
if exist W:\ProgramData\ruan\nodef-online.cmd (echo [T] nodef-online.cmd copied rc=0>> %L%) else echo [T] nodef-online.cmd copy rc=1>> %L%
reg add HKLM\OFF_SW\Microsoft\Windows\CurrentVersion\RunOnce /v RuanNoDef /t REG_SZ /d "cmd /c C:\ProgramData\ruan\nodef-online.cmd !TA!" /f >> %L% 2>&1
echo [T] RunOnce RuanNoDef (!TA!) rc=!errorlevel!>> %L%
call :UNL HKLM\OFF_SW
echo [OK] nodef done !time!>> %L%

:end
reg unload HKLM\OFF_SYS >nul 2>&1
reg unload HKLM\OFF_SW >nul 2>&1
copy /y %L% T:\ruan-nodef-log.txt >nul 2>&1
for /f %%n in ('findstr /c:"rc=" %L% ^| find /c "rc=0"') do set OKN=%%n
for /f %%n in ('findstr /c:"rc=" %L% ^| find /v /c "rc=0"') do set BAD=%%n
cls
echo == DEFENDER OFF SUMMARY (undo=!U!) ==
findstr /b /l /c:"[S]" /c:"[ABORT]" /c:"[OK]" %L%
echo -- failed steps:
findstr /c:"rc=" %L% | find /v "rc=0"
echo -- rc=0: !OKN!   failed: !BAD!   log: T:\ruan-nodef-log.txt
for /l %%i in (1,1,24) do (timeout /t 5 /nobreak >nul)
exit /b

rem :SVC <controlset key> <service> <default Start>: Start=4 (or the default on undo), skip missing keys
:SVC
set K=%1\Services\%2
reg query "%K%" /v Start >nul 2>&1
if errorlevel 1 (echo [S] %2 missing, skipped ^(%~n1^)>> %L% & exit /b 0)
set OLD=?
for /f "tokens=3" %%v in ('reg query "%K%" /v Start ^| findstr /i REG_DWORD') do set OLD=%%v
if !U!==1 (set NEW=%3) else set NEW=4
reg add "%K%" /v Start /t REG_DWORD /d !NEW! /f >> %L% 2>&1
set RC=!errorlevel!& set /a NS+=1
echo [S] %2 Start !OLD! -^> !NEW! rc=!RC! ^(%~n1^)>> %L%
exit /b 0

rem :V "<key>" <value> <type> <off data> <undo data or ->: logs the old value first
:V
reg query "%~1" /v %2 2>nul | findstr /i REG_ >> %L%
if !U!==1 (set D=%~5) else set D=%~4
if "!D!"=="-" (reg delete "%~1" /v %2 /f >> %L% 2>&1) else reg add "%~1" /v %2 /t %3 /d "!D!" /f >> %L% 2>&1
echo [P] %2=!D! rc=!errorlevel! in %~1>> %L%
exit /b 0

rem :UNL <hive>: unload, one retry after 3 s (a hive left loaded may not be flushed)
:UNL
reg unload %1 >> %L% 2>&1
if errorlevel 1 (echo [R] unload %1 retry>> %L% & timeout /t 3 /nobreak >nul & reg unload %1 >> %L% 2>&1)
echo [R] unload %1 rc=!errorlevel!>> %L%
exit /b 0
