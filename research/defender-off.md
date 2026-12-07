# Defender off (offline, WinPE session `pe-NODEF.img`)

Goal: Microsoft Defender fully off on the Pro install, like Ghost Spectre "without Defender". Doing it online doesn't work. Tamper Protection is on, and the lite trim removed the Windows Security app (SecurityHealthUI), so the toggle is out of reach. In WinPE, Defender isn't running and the WinPE shell runs as SYSTEM.

The ACLs were checked in the 26100.1 Pro WIM hives. SYSTEM (S-1-5-18) has full control on all the keys the script writes, including `Services\WinDefend`, `WdFilter` and `Microsoft\Windows Defender\Features`, so `reg add` from WinPE is enough. No ownership change is needed.

## What it does (`winpe/nodef/diag.cmd`, built by `tools/build-nodef-pe.sh`)

Nothing is deleted from disk. The only thing written outside the two hives is the file `W:\ProgramData\ruan\nodef-online.cmd`. S: (the ESP) is not mounted.

1. **Mount the disks** as the install/config sessions do:
   - disks 1-5 go offline and disk 0 goes online with read-only cleared
   - W = partition 23, T = partition 24
   - aborts unless W: has the label `Windows`, T: has `STAGE`, and both hive files exist
2. **SYSTEM hive** (`HKLM\OFF_SYS`): every `ControlSetNNN` found (not only 001) gets `Services\<svc>\Start` = 4 for WinDefend, WdNisSvc, WdNisDrv, WdFilter, WdBoot, Sense, SecurityHealthService, wscsvc, webthreatdefsvc, webthreatdefusersvc, and every per-user `webthreatdefusersvc_xxxxx` instance.
   - MDCoreSvc, SgrmBroker and SgrmAgent are in the list too, but they aren't in this image, so they are skipped. The script queries each key before writing, so it never creates a key that wasn't there.
   - Each change is logged as `[S] <svc> Start <old> -> 4 rc=..`.
3. **SOFTWARE hive** (`HKLM\OFF_SW`). The old value of each setting is logged first. Then:
   - `Policies\Microsoft\Windows Defender`: DisableAntiSpyware=1, DisableAntiVirus=1
   - `...\Real-Time Protection`: DisableRealtimeMonitoring, DisableBehaviorMonitoring, DisableOnAccessProtection, DisableScanOnRealtimeEnable and DisableIOAVProtection, each =1
   - `...\Spynet`: SpynetReporting=0, SubmitSamplesConsent=2
   - `Microsoft\Windows Defender\Features`: TamperProtection=4
   - `Policies\Microsoft\Windows Defender Security Center\Notifications`: DisableNotifications=1
   - SmartScreen:
     - `Policies\Microsoft\Windows\System` EnableSmartScreen=0
     - `Microsoft\Windows\CurrentVersion\Explorer` SmartScreenEnabled="Off" (REG_SZ)
     - `Policies\Microsoft\Edge` SmartScreenEnabled=0
     - `Microsoft\Windows\CurrentVersion\AppHost` EnableWebContentEvaluation=0 (HKLM; the default is 1)
   - `Microsoft\Windows\CurrentVersion\Run`: the `SecurityHealth` value (systray) is removed.
   - Scheduled tasks. Editing TaskCache offline is awkward, so this is done online instead:
     - The script copies `nodef-online.cmd` to `W:\ProgramData\ruan\` and adds `HKLM\...\RunOnce` `RuanNoDef` = `cmd /c C:\ProgramData\ruan\nodef-online.cmd Disable`.
     - At the next admin logon it runs `schtasks /change /disable` on the four `\Microsoft\Windows\Windows Defender\` tasks: Cache Maintenance, Cleanup, Scheduled Scan and Verification.
     - It logs the rc and status of each task, plus the WinDefend state, to `C:\ProgramData\ruan\nodef-online-log.txt`.
4. **Unload and report:**
   - Both hives are unloaded, with one retry after 3 s.
   - Every reg rc goes to `T:\ruan-nodef-log.txt`.
   - The panel shows the `[S]` lines, any failed steps and the rc=0/failed counts for 2 min.
   - Then `start.cmd` runs `wpeutil reboot`, the same return-to-fastboot path as the install session.

Images (built 2026-12-03; each one's final .img was re-checked, its boot.wim matched and the scripts were CRLF):
- `/DATA/tank/ruan-win/w2/pe-NODEF.img`, sha256 `f4854b45…9cadcd`
- `/DATA/tank/ruan-win/w2/pe-NODEF-UNDO.img`, sha256 `4d1770b9…d366cc`: the undo image, built with `UNDO=1`

## Run (tablet in fastboot, on this PC's USB)
```
cd windows
UEFI=/DATA/tank/ruan-win/out/uefi-win.img tools/ruan-pe.sh /DATA/tank/ruan-win/w2/pe-NODEF.img 12
# back in fastboot:
fastboot -s <redacted> boot /DATA/tank/ruan-win/out/uefi-daily.img
```
Before the first Windows boot, read the log: `T:\ruan-nodef-log.txt` (stage partition). Check that every `[S]`/`[P]` line ends in `rc=0`.
- `[S] X missing, skipped` is fine for MDCoreSvc, SgrmBroker and SgrmAgent.
- If no service changed at all, a `[S] no service Start changed ... rc=1` line shows up as a failure.

The RunOnce entry only runs at an **interactive** admin logon (local screen or RDP), not at an SSH logon. If it didn't run, or you want it now, run it over SSH (the session is admin):
```
ssh ruan@192.168.10.102 'C:\ProgramData\ruan\nodef-online.cmd Disable'
ssh ruan@192.168.10.102 'type C:\ProgramData\ruan\nodef-online-log.txt'
```

## Verify (SSH)
```
ssh ruan@192.168.10.102 'powershell -NoProfile -c "Get-MpComputerStatus | fl AMServiceEnabled,AntivirusEnabled,RealTimeProtectionEnabled,IsTamperProtected"'
ssh ruan@192.168.10.102 'sc.exe query WinDefend'         # STATE 1 STOPPED (or the service fails to start)
ssh ruan@192.168.10.102 'sc.exe qc WinDefend'         # START_TYPE 4 DISABLED
ssh ruan@192.168.10.102 'tasklist | findstr /i MsMpEng'   # no output
ssh ruan@192.168.10.102 'sc.exe query WdFilter & sc.exe query WdBoot & sc.exe query WdNisDrv'   # default SSH shell is cmd
ssh ruan@192.168.10.102 'schtasks /query /tn "\Microsoft\Windows\Windows Defender\Windows Defender Scheduled Scan"'   # Disabled
```
With the service disabled, `Get-MpComputerStatus` may fail outright (for example 0x800106ba, service not running). That also counts as off.

If something is still running:
- Newer Defender platforms add MsSecFlt, MsSecWfp and MsSecCore. They are not in this list (they aren't in the 26100.1 image, and MsSecCore is a boot driver). Add them only after checking them with `sc.exe qc`.
- Windows Update could bring Defender back, but WU is off on this install.

## Undo
Run the same session with the undo image. It puts back:
- the default Start values from the WIM: WinDefend 2, WdNisSvc 3, WdNisDrv 3, WdFilter 0, WdBoot 0, Sense 3, SecurityHealthService 3, wscsvc 2, webthreatdefsvc 3, webthreatdefusersvc 2 (and its instances)

It also deletes the policy, SmartScreen and TamperProtection values it set (so their keys are left empty), sets AppHost EnableWebContentEvaluation=1, restores Run `SecurityHealth` = REG_EXPAND_SZ `%windir%\system32\SecurityHealthSystray.exe`, and adds RunOnce `... nodef-online.cmd Enable`.
```
UNDO=1 tools/build-nodef-pe.sh        # only if it needs a rebuild
UEFI=/DATA/tank/ruan-win/out/uefi-win.img tools/ruan-pe.sh /DATA/tank/ruan-win/w2/pe-NODEF-UNDO.img 12
```
- The exact pre-change values on this install are in the first run's `T:\ruan-nodef-log.txt` (the `Start <old> -> 4` lines and the logged old values). Use them if they differ from the defaults above.
- In undo mode, deleting a value that is absent logs one "unable to find" with rc=1. That is harmless.
- The Windows Security app itself is gone because of the lite trim. Restoring it is a separate job (an Appx re-register / Store install).
