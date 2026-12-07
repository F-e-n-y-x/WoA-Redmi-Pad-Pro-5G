@echo off
rem ruan: services not needed on this tablet (no printer, no GPS, no Wi-Fi/BT yet, local account). Keep: sshd, TermService, Defender, Store, touch keyboard, XtaCache (x64 emulation), RmSvc (radios later).
set L=C:\ProgramData\ruan\logs\svc-off.log
echo ==== svc-off %DATE% %TIME% >> %L%
for %%s in (Spooler lfsvc PcaSvc DPS WdiSystemHost WdiServiceHost WerSvc wisvc CDPSvc SSDPSRV iphlpsvc lmhosts LanmanServer DisplayEnhancementService WSearch MapsBroker RetailDemo Fax WMPNetworkSvc TrkWks SysMain DiagTrack dmwappushservice edgeupdate edgeupdatem MicrosoftEdgeElevationService wuauserv UsoSvc WaaSMedicSvc PhoneSvc RemoteRegistry SEMgrSvc icssvc SharedAccess XblAuthManager XblGameSave XboxNetApiSvc XboxGipSvc diagsvc DusmSvc) do (
  sc config %%s start= disabled >> %L% 2>&1
  sc stop %%s >> %L% 2>&1
)
rem per-user service templates (Start=4 on the template stops the _xxxx instances at next logon)
for %%s in (OneSyncSvc CDPUserSvc CloudBackupRestoreSvc MessagingService PimIndexMaintenanceSvc UnistoreSvc UserDataSvc) do reg add HKLM\SYSTEM\CurrentControlSet\Services\%%s /v Start /t REG_DWORD /d 4 /f >> %L% 2>&1
echo ==== done >> %L%
