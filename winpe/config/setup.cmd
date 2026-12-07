@echo off
rem First boot after the WinPE config session: runs as SYSTEM via the RuanSetup service (cmd never answers the
rem service manager, so finish fast). Registers the elevated logon task for RuanControl, starts it, removes the service.
set L=C:\ProgramData\ruan\setup-log.txt
echo == ruan setup %DATE% %TIME% >> %L%
net accounts /maxpwage:unlimited >> %L% 2>&1
net user ruan ruan /active:yes /passwordchg:yes /expires:never >> %L% 2>&1
wmic useraccount where "name='ruan'" set PasswordExpires=FALSE >> %L% 2>&1
reg add "HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion\Winlogon" /v DefaultPassword /t REG_SZ /d ruan /f >> %L% 2>&1
net localgroup Administrators ruan /add >> %L% 2>&1
if exist C:\ProgramData\ruan\touch\ruantouchbb.inf pnputil /add-driver C:\ProgramData\ruan\touch\ruantouchbb.inf /install >> %L% 2>&1
reg add HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\Policies\System /v LocalAccountTokenFilterPolicy /t REG_DWORD /d 1 /f >> %L% 2>&1
schtasks /create /tn "Ruan Control" /xml C:\ProgramData\ruan\RuanControl-task.xml /f >> %L% 2>&1
set rc=%errorlevel%
echo create rc=%rc% >> %L%
if not %rc%==0 (echo create failed: keeping RuanSetup, it retries next boot >> %L% & exit /b 1)
schtasks /run /tn "Ruan Control" >> %L% 2>&1
echo run rc=%errorlevel% (fails if nobody is logged on yet; the logon trigger starts it then) >> %L%
sc delete RuanSetup >> %L% 2>&1
echo done %TIME% >> %L%
