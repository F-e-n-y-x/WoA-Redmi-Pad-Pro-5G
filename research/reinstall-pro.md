# Clean reinstall: Windows 11 Pro ARM64 24H2 (prepared 2026-12-03, not run on the tablet)

Everything below is built and host-checked. The next tablet session only runs the "Run order" section.

## 1. Why `ruan` was not an admin on the LTSC install
Evidence: read-only copy of the `win` partition `/DATA/tank/ruan-win/install/win-read/lu0-win.img` (dumped 04:45, before the 07:07 config session), read with `ntfscat`.
- `Windows\Panther\unattend.xml` is our `install/unattend.xml`. Windows marked both passes `wasPassProcessed="true"`, so it was the unattend in use and it did run.
- `Windows\Panther\UnattendGC\setupact.log`, oobeSystem pass:
  ```
  [Shell Unattend] ComputerName set to RUAN                      (specialize)
  [Shell Unattend] UserAccounts: created account 'ruan'
  [Shell Unattend] UserAccounts: failed to add 'ruan' to group 'Users' (0x8007056b)
  [Shell Unattend] UserAccounts: Password set for 'ruan'
  [Shell Unattend] UserAccounts: failed to add 'ruan' to group 'Administrators' (0x8007056b)
  ```
- 0x8007056b is Win32 error 1387, ERROR_NO_SUCH_MEMBER. The unattend set `ComputerName` to `RUAN`, and the account is `ruan`. When the account is added to a local group, the bare name `ruan` resolves to the computer (the machine account/domain) before it resolves to the user, so the member "does not exist". The account was created but **ended up in no group at all**, not even Users. That matches the screens: no admin, and the UAC prompt only offers "No".
  The repo had already hit the same clash: `winpe/config/RuanControl-task.xml` uses the Users SID instead of the name for exactly this reason.
- The config session's `setup.cmd` (`net localgroup Administrators ruan /add` from a SYSTEM service, 07:07) is **unverified**: the image was dumped before it ran. It would most likely have failed with the same 1387, because the computer was still named RUAN.

How the new unattend avoids it (`install/unattend-pro.xml`):
1. **ComputerName `RUAN-PAD`**, different from every account name. This is the actual fix.
2. The `LocalAccount ruan` keeps `Group=Administrators` (oobeSystem).
3. As belt and braces, `C:\Windows\Setup\Scripts\SetupComplete.cmd` runs `ruan-setup.cmd complete` as SYSTEM, which does `net localgroup Administrators ruan /add` plus `net localgroup Administrators` into the log.
   - Why not a specialize `RunSynchronous`: the account does not exist yet in specialize; oobeSystem creates it. Microsoft-Windows-Deployment `RunSynchronous` is not processed in oobeSystem.
   - A FirstLogonCommand runs as `ruan` and cannot add itself to Administrators.
   - In the LTSC log, msoobe runs its tasks after the oobeSystem account creation. MS docs place SetupComplete.cmd after Setup completes and before the logon screen. It is skipped only with OEM product keys, and we install with no key.
4. A FirstLogonCommand writes `whoami /groups` to `C:\ProgramData\ruan\firstlogon-groups.txt` as proof.

## 2. What was tested offline, and what was not
- `xmllint --noout install/unattend-pro.xml`: well-formed.
- `tools/check-unattend.py install/unattend-pro.xml`: all OK. It checks:
  - every component is arm64 with the right token and language, and is valid in its pass
  - RunSynchronous appears only in specialize
  - LocalAccount is in oobeSystem with `wcm:action="add"`
  - AutoLogon is enabled
  - ComputerName is a valid NetBIOS name
  - **every account and AutoLogon name differs from ComputerName**
  - at least one Administrators account exists

  On the old `install/unattend.xml` it reports exactly the RUAN/ruan clash.
- Payload in the built WIM: the .cmd files and ruan.cfg are CRLF (checked by extracting them back from `boot-installpro.wim`), and the touch driver, cert.reg, OpenSSH cab and zip, key and RuanControl.exe are all present.
- **Not tested:**
  - Windows Setup itself. An x64 VM run would need a second multi-GB download, and the log already pins the cause.
  - That SetupComplete.cmd runs on a DISM-applied image. It runs on any image where windeploy/OOBE runs.
  - `dism /Online /Add-Package` of the UUP `OpenSSH-Server-Package-arm64.cab`. The zip fallback covers a failure, and 3010 (reboot pending) defers the sshd config to a one-shot SYSTEM startup task.
  - pnputil binding `ACPI\RUAN0001` during specialize.
  - The new Ruan Fixes pages on Windows. They were built on Linux only.

## 3. Media (step 1 of the plan)
- UUP dump build `384e7718-c1d5-4f4c-82d0-d37b542846d4` (Windows 11 24H2 26100.9974 arm64), en-us, edition `professional`. 67 files plus `OpenSSH-Server-Package-arm64.cab`, all SHA-1 checked against the UUP list (68 OK). Files are in `/DATA/tank/ruan-win/w3/uup/`.
  - One MS CDN object (`Microsoft-Win4-WOW64-Feature.ESD`, MiB 34) kept failing. It was re-fetched in 1 MiB range requests until the SHA-1 matched.
  - The aria2 links expire after about 1 h (403): regenerate them with `get.php?...&aria2=2`.
- Converter: `git.uupdump.net/uup-dump/converter` `convert.sh wim` (needs aria2c, cabextract, wimlib, chntpw and genisoimage; installed with apt). Output: `w3/26100.1_PROFESSIONAL_ARM64_EN-US.ISO`.
- **The image is build 26100.1** (`Service Pack Build: 1`). The Linux converter cannot integrate the cumulative updates (`KB5132061` msu, 4.47 GB, which is in `w3/uup/`). With Windows Update off, this stays at .1 until we service it. See "Later".
- `w3/install-pro.wim`: 1 image, "Windows 11 Professional", Edition ID Professional, ARM64, LZX, 3.52 GB. `wimlib-imagex verify` OK.
- `w3/install.swm`: the split at 3800 MB, which is a single part at 3.51 GB. sha256 `f2555bed…c59c`.

## 4. Stage image + host write
- `tools/build-stage-pro.sh` → `/DATA/tank/ruan-win/w3/stage-pro.img`, sha256 `17128664…c59c`.
  - Size: 6442446848 B = LU0 partition 24 `stage` (28962812-30535674).
  - Filesystem: FAT32 with 4096-B sectors, 8 sectors per cluster, label STAGE (same as the Install v2 stage).
  - Contents: `install.swm`, `PRO.txt` (marker the PE checks, so an old LTSC stage aborts) and `unattend.xml` (reference copy).
  - Round trip: install.swm was copied back out of the image and matches the source sha256; `wimlib verify` OK.
- `w3/stage-pro-runs.json`: `[[0,858290],[858296,1],[858304,1]]`, i.e. 3352 MiB of data. The rest of the fresh FAT is zero; the old stage contents beyond it don't matter, because FAT only reads allocated clusters.
- Write path: `uefi-install.img` (the RUAN_INSTALL_WRITE=1 build, 02:50) includes `stage` in the writable span. Its earlier run logged "tablet allows data span 22147072-30535674" (`install/write2.log`). `ruan-ufs-write.py` asserts the span itself before it writes.

## 5. WinPE install session `pe-INSTALLPRO.img`
- `tools/build-installpro-pe.sh`: `boot-inst.wim` with `/ruan` = `winpe/installpro/diag.cmd` + `winpe/config/start.cmd` + payload → `w2/diag/boot-installpro.wim` → `/DATA/tank/ruan-win/w2/pe-INSTALLPRO.img` (718 MiB, sha256 `79aafd1961bc56f432dce132f66d6d8fc348116da54a0f94d2a05eae9e395fe5`, rebuilt 2026-12-03 17:21 with ruanbacklight 1.0.0.2 = two-SY7758 mirror; .sys `ab00f9e1aae62a4b34e9b77a9892c567d5389dbff2bf2fe7440bd685c2303c5e` and .cat `4edacab95dca0630ea48b35be0e90e93b2912809b3fb96b95c0d5eb86bc912db` checked inside boot.wim, signature ok against ruantest.cer; before: ruan-lite.ps1 + ruanbatt/ruanbuttons/ruanbacklight + Ruan Fixes brightness/battery/orientation). The script also overwrites `pe-D.img`.
- `diag.cmd` follows Install v2:
  - **Disks and checks:**
    - offline disks 1-5, online and clear read-only on disk 0, assign S=22 T=24 W=23
    - label checks, plus `T:\install.swm` and `T:\PRO.txt` must exist
  - **Apply:** `format W: NTFS`, then `dism /Apply-Image /ImageFile:T:\install.swm /SWMFile:T:\install*.swm /Index:1 /ApplyDir:W:\ /Compact`.
  - **Copy the payload:**
    - `W:\Windows\Panther\unattend.xml`
    - `W:\Windows\Setup\Scripts\SetupComplete.cmd`
    - `W:\ProgramData\ruan\`: ruan-setup.cmd, RuanControl-task.xml, `touch\`, `drivers\ruantouchbb\`, `drivers\ruanbatt\`, `drivers\ruanbuttons\`, `drivers\ruanbacklight\` (.sys/.inf/.cat/ruantest.cer each), `ssh\` (cab, zip, administrators_authorized_keys)
    - `W:\Program Files\RuanControl\RuanControl.exe`
    - `S:\ruan\ruan.cfg`
    - every file is logged OK/MISSING
  - **Offline SYSTEM hive:**
    - SanPolicy=3
    - wuauserv/UsoSvc/WaaSMedicSvc Start=4
    - RDP on
    - firewall profiles off, as in the config session
  - **Offline SOFTWARE hive:** WU policy NoAutoUpdate=1, plus the test cert into ROOT + TrustedPublisher (`cert.reg`, proven in pe-TOUCH).
  - **Boot:** bcdboot, testsigning, nointegritychecks, recoveryenabled no, timeout 0, then remove `EFI\Boot`.
  - **Log:** `T:\ruan-installpro-log.txt`.
- `ruan.cfg` = config-session values but **`usb=host`**: the remote door needs USB Ethernet on every boot without a menu pick. The menu (15 s) still offers "PC link only". The Ruan Fixes app switches it back.
- No `dism /Add-Driver` or `/Add-Capability` in WinPE: it failed with 0x80004002 last time. Drivers and OpenSSH are installed online as SYSTEM instead.

## 6. First boot (`ruan-setup.cmd`, SYSTEM, idempotent, log `C:\ProgramData\ruan\setup-log.txt`)
- **Both passes (specialize and complete):**
  - `pnputil /add-driver C:\ProgramData\ruan\touch\ruantouchbb.inf /install`
  - WU policy + services Start=4
  - RDP on
  - power registry values (§6a)
- **`complete` only (SetupComplete, after the account exists):**
  - `net accounts /maxpwage:unlimited`, `net localgroup Administrators ruan /add`, `Set-LocalUser -PasswordNeverExpires`
  - firewall rules: RDP group by resource name, plus "ruan SSH 22"
  - OpenSSH:
    - if `sshd` is missing: `dism /Online /Add-Package` with the UUP FoD cab
    - if it is still missing: the Win32-OpenSSH 10.4.0.0p1 ARM64 zip (GitHub digest checked) + `install-sshd.ps1`
    - then sshd auto + start, and `C:\ProgramData\ssh\administrators_authorized_keys` with `icacls /inheritance:r /grant *S-1-5-32-544:F /grant *S-1-5-18:F`
  - powercfg (§6a)
  - `pnputil /add-driver ... /install` for `drivers\ruanbatt`, `drivers\ruanbuttons`, `drivers\ruanbacklight` (log `[drv] battery/buttons/backlight pnputil rc=`). Only here, after PBUTTONACTION 0, so a power key press cannot put the tablet to sleep (no PEP, no wake source). Installing the backlight driver touches no hardware; the SE and SY7758 are first touched by an IOCTL, and only the Ruan Fixes slider sends one (nothing re-applies a brightness at logon).
  - the "Ruan Fixes" logon task (HighestAvailable, Users SID).
- SSH key pair: `/DATA/tank/ruan-win/ssh/ruan_ed25519` (private, stays on this PC) and `.pub` (in `winpe/installpro/payload/administrators_authorized_keys`). Password login `ruan`/`ruan` also works (sshd default), which is the fallback if admin still fails.

### 6a. Power (coordinator request; source research/sleep-pep.md §4)
The FACP says Low Power S0 Idle and there is no PEP, so Modern Standby would blank the panel for good after idle.
- **Both passes:** `PlatformAoAcOverride=0`, `CsEnabled=0`, `HibernateEnabled(Default)=0`, `HiberbootEnabled=0` (fast startup off).
- **`complete`:**
  - `powercfg /hibernate off`
  - monitor, standby and hibernate timeouts 0 (AC + DC)
  - power button and lid action 0 = do nothing; this uses the aliases `SUB_BUTTONS PBUTTONACTION/LIDACTION` instead of the GUIDs, which were written from memory
  - `powercfg /a` > `C:\ProgramData\ruan\powercfg-a.txt`
- No Group Policy power values, on purpose.

### 6b. Lite trim (`ruan-lite.ps1`, our own "superlite"; source research/lite-windows.md)
Last step of `complete`, after admin/SSH/driver/app, so a failing trim cannot block access. PowerShell 5.1 as SYSTEM, idempotent, each step try/catch, log `C:\ProgramData\ruan\logs\ruan-lite.log` (+ `dism-cleanup.log`). Re-run over SSH: `powershell -NoProfile -ExecutionPolicy Bypass -File C:\ProgramData\ruan\ruan-lite.ps1`.
- **Appx (explicit remove-list, provisioned + `-AllUsers`):** Clipchamp, Teams/Chat, `Microsoft.Bing*` (News, Weather, Search), `Microsoft.Xbox*` + GamingApp, GetHelp, Feedback Hub, Solitaire, Copilot (+ "Microsoft 365 Copilot" = OfficeHub), Widgets (WebExperience), To Do, People, Maps, new Outlook, Dev Home, Power Automate, Quick Assist, Cortana, Family, OneDriveSync. Kept: Store, App Installer/winget, Photos, Notepad, Terminal, Calculator, Snipping Tool, frameworks, codecs, SecHealthUI, **Edge** (WebView2 depends on it; removal is fragile on 24H2).
- **OneDrive:** policy `DisableFileSyncNGSC=1`, `OneDriveSetup.exe /uninstall`, the `OneDriveSetup` Run value removed from `C:\Users\Default\NTUSER.DAT` (that is what installs it at first logon), `OneDrive*` tasks removed if present.
- **Policies (HKLM):** `AllowTelemetry=0` (**Pro treats 0 as 1 = Required**; 0 only works on Enterprise/Education/IoT), advertising ID off, `DisableWindowsConsumerFeatures`/soft landing/cloud content (Enterprise-only, harmless on Pro), `HideRecommendedSection=1`, Widgets `AllowNewsAndInterests=0`, `TurnOffWindowsCopilot=1`, Delivery Optimization `DODownloadMode=0` (HTTP only; DoSvc stays because Store/winget download through it).
- **Per-user (Default hive, so `ruan` inherits it; plus any loaded user hive on a re-run):** ContentDeliveryManager tips/suggestions/silent installs off, `Start_IrisRecommendations=0`, `Start_AccountNotifications=0`, `TaskbarMn=0`, advertising ID off, "finish setting up" nag off.
- **Services:** DiagTrack, dmwappushservice, SysMain (UFS) = Disabled; WSearch = Manual. Nothing else. Windows Update stays as §6 sets it (wuauserv/UsoSvc/WaaSMedicSvc Start=4 + NoAutoUpdate); TrustedInstaller, BITS, DoSvc, InstallService, WinDefend, WinRM, sshd, TermService, PlugPlay and power are untouched.
- **Disk:** `compact /compactos:query`, `:always` only if not already Compact (diag.cmd applies with `/Compact`); `dism /Online /Cleanup-Image /StartComponentCleanup` **without /ResetBase** (the CU can still go on), waited for at most 30 min, then left running so logon continues.
- **Defender stays on.** To turn it off later: Windows Security → Virus & threat protection → Manage settings → **Tamper Protection off** first; then `Set-MpPreference -DisableRealtimeMonitoring $true` (until reboot) or policy `HKLM\SOFTWARE\Policies\Microsoft\Windows Defender\Real-Time Protection` `DisableRealtimeMonitoring=1` (honoured only with Tamper Protection off; `DisableAntiSpyware` is ignored by current Defender). Gentler: `Add-MpPreference -ExclusionPath C:\ProgramData\ruan`.
- Checked offline: pwsh 7 parser (docker `mcr.microsoft.com/powershell`) 0 errors; remove-list matcher self-test (removes Bing/Xbox/Widgets/Teams/Clipchamp, keeps Store/AppInstaller/Photos/Notepad/Terminal/Calculator/SnippingTool/SecHealthUI/Edge/VCLibs); ASCII only. **Not run on Windows.**
- Known side effect (not from lite): with wuauserv disabled, Store app installs probably fail; that is the §6 WU block.

## 7. Run order (next tablet session)
Before you start:
- tablet in fastboot (`fastboot devices` = <redacted>), battery noted
- PC usb-storage quirk set: `echo 05c6:f000:i > /sys/module/usb_storage/parameters/quirks`
- for step 6: OTG adapter + USB Ethernet (+ mouse), no charger
- shell setup:
  ```sh
  cd "/DATA/tower/Projects/Redmi Pad Pro 5G/windows"; PY=/DATA/tank/ruan-win/tools/.venv/bin/python
  ```

1. **Write the stage partition** (about 3 min):
   ```sh
   fastboot -s <redacted> boot /DATA/tank/ruan-win/out/uefi-install.img
   $PY -I tools/ruan-ufs-write.py data /DATA/tank/ruan-win/w3/stage-pro.img 28962812 /DATA/tank/ruan-win/w3/stage-pro-runs.json
   $PY -I tools/ruan-ufs-write.py fb        # back to fastboot
   ```
   Expect `tablet allows data span 22147072-30535674` and `mismatches 0`. If the span ends at 28962810, this is the wrong image: stop.
2. **Install** (about 8-10 min, 2 min summary on the panel):
   ```sh
   UEFI=/DATA/tank/ruan-win/out/uefi-win.img tools/ruan-pe.sh /DATA/tank/ruan-win/w2/pe-INSTALLPRO.img 12
   ```
   The panel summary must show: `[D] dism rc=0`, eleven `[U] OK` (incl. the three `drivers\ruan*\*.inf`), `[H] cert in ROOT OK` / `TrustedPublisher OK`, `[B] bcdboot rc=0`, `bootmgfw.efi OK`, `[OK] install done`.
3. **Read the full log** (optional; uefi-win.img serves UFS read-only for 120 s):
   ```sh
   fastboot -s <redacted> boot /DATA/tank/ruan-win/out/uefi-win.img
   $PY -I tools/ruan-backup.py /DATA/tank/ruan-win/install/pro-read --part stage
   mtype -i /DATA/tank/ruan-win/install/pro-read/lu0-stage.img ::/ruan-installpro-log.txt
   ```
4. **First boot (specialize):**
   ```sh
   fastboot -s <redacted> boot /DATA/tank/ruan-win/out/uefi-daily.img
   ```
   The menu default is now "Windows (USB host)". You see "Getting ready" for about 3 min (pnputil touch, WU off, power registry), then a reset to fastboot.
   - Use **uefi-daily.img** from here on, also for daily use: DSDT_TOUCH with TCH0 + BAT0 + BTN0 + BKL0 (RUAN0001-0004), USB host default + PMIC OTG boost, GOP modes (`display=`/`scale=` in ruan.cfg, off by default). Rebuilt 2026-12-03 17:14 (BKL0 + SE4 range 0x990000 for the second SY7758), sha256 `c5b90bca260afc225ee02a02007f13955cf0c0c02517ce9396e54de4e805f24b`, NOT booted yet. With uefi-win.img the drivers are only staged in the driver store. If it fails to boot, uefi-modes-touch.img (touch only) is the fallback.
5. **Second boot:** the same command (uefi-daily.img). oobeSystem creates `ruan` (Administrators), SetupComplete runs `ruan-setup.cmd complete`, autologon reaches the desktop, and Ruan Fixes opens.
6. **Remote door:**
   - Take the IP from Ruan Fixes → Remote access, or ask the user. No LAN scanning.
   - Log in: `ssh -i /DATA/tank/ruan-win/ssh/ruan_ed25519 ruan@<ip>`
   - Checks:
     ```bat
     whoami /groups | findstr S-1-5-32-544
     type C:\ProgramData\ruan\setup-log.txt
     type C:\ProgramData\ruan\firstlogon-groups.txt
     findstr /i "group" C:\Windows\Panther\UnattendGC\setupact.log
     pnputil /enum-devices /problem
     sc qc wuauserv
     type C:\ProgramData\ruan\powercfg-a.txt
     type C:\ProgramData\ruan\logs\ruan-lite.log
     ```
6b. **Hardware checklist** (over SSH/RDP; details in battery.md and buttons-backlight.md §4):
   - Common: `type C:\ProgramData\ruan\setup-log.txt | findstr "\[drv\]"` = rc 0 for touch, battery, buttons, backlight; `pnputil /enum-devices /problem` lists none of ACPI\RUAN0001-0004.
   - **Touch:** Device Manager shows the ruantouchbb HID device; a finger moves the pointer / taps.
   - **Battery:** Ruan Fixes → Battery shows a `RuanBattStatus` line (`vbat=… pct=… usb=… chg=…`) that changes within 10 s, and the taskbar battery icon is present. Compare `pct`/`socreg` with Android once. Fast charger 10 min: `chg=fullon`/`taper`, `icl` well above 500 mA, `ibat` > +1000 mA.
   - **Buttons:** first `powercfg /q SCHEME_CURRENT SUB_BUTTONS PBUTTONACTION` must show AC and DC index 0 (do nothing). Only then press keys. `reg query "HKLM\SYSTEM\CurrentControlSet\Enum\ACPI\RUAN0003\0\Device Parameters" /v RuanButtonsStatus` = `usable=111`; volume up/down move the volume flyout and count in `presses`; power counts in `pwr` and nothing else happens.
   - **Rotation:** on the tablet's own screen (not RDP/SSH), Ruan Fixes → 90 deg: rc=0 and the desktop turns; tap the 4 corners (touch mapping, rotation.md); then Reset to default.
   - **Backlight:** open Ruan Fixes (the window, not just the tray). The slider reads the level with one GET. Check `RuanBacklightStatus` (`reg query "HKLM\SYSTEM\CurrentControlSet\Enum\ACPI\RUAN0004\0\Device Parameters"`) says `SY7758 ok` **before** moving the slider. `QUP0 clock off`/`SE protocol`/`read failed` = stop, nothing was written. Then 50 %, 10 %, 100 %: the panel follows, `regmode=1 errors=0`; the status ends `se4=ok level=… regmode=1` (second SY7758 on SE4 mirrored); `se4=clock off/protocol/no answer` = chip 1 only, SET still works, note it (buttons-backlight.md §2).
7. **Activate** (needs internet): `slmgr /ipk <user's Pro key>`, then `slmgr /ato`.
8. **After 30 min idle the panel must still be live** (sleep-pep.md §5 check: no Kernel-Power 506/507).

## 8. Ruan Fixes app (windows/app/RuanControl, exe name unchanged)
- The UI is renamed "Ruan Fixes" and has four tabs:
  - **Settings:** the existing controls, plus a **Brightness** slider (0-100 %, `\\.\RuanBacklight` IOCTL GET 0x80012000 / SET 0x80012004). Disabled with the reason shown when the device is missing or an IOCTL fails. Presence is checked by opening the handle only (no hardware access); the GET runs only when the window is shown, never on a `--tray` start (the Pro logon task opens the window, so one GET, a read, runs at each logon), and SET only when the slider moves.
  - **Settings** also has **Orientation** buttons 0/90/180/270 + Reset to default (ChangeDisplaySettingsEx, SetDisplayConfig fallback; result codes in the UI and `C:\ProgramData\ruan\rotation-log.txt`; console session only, see rotation.md).
  - **Battery:** the `RuanBattStatus` value of every `Enum\ACPI\RUAN0002\<instance>\Device Parameters`, plus what Windows sees (`SystemInformation.PowerStatus`); Refresh button, refreshed when the tab opens.
  - **Drivers:**
    - lists `*.inf` under `C:\ProgramData\ruan\drivers` (recursive)
    - Install selected: `pnputil /add-driver "<inf>" /install`
    - Install all: `/subdirs`
    - Problem devices: `pnputil /enum-devices /problem`
    - the output is shown and appended to `C:\ProgramData\ruan\drivers-log.txt`
  - **Remote access:** sshd state (`sc query`), RDP on/off, IPv4 addresses of the up interfaces, the ssh command line, and Start/Stop SSH.
- Rebuilt 2026-12-03 09:55: `/DATA/tank/ruan-win/out/RuanControl/RuanControl.exe` (win-arm64, self-contained single file, 67.9 MB, sha256 `64f5633b…e517`). CfgTest OK. Built on Linux only, never run on Windows.

## Later / risks
- **26100.1 base.** KernelErrataPatcher was proven on 1742, not on .1 or the CU; .1 should match its 24H2 patterns, but that is untested. See "Adding the cumulative update" below.

### Adding the cumulative update over SSH (checked 2026-12-03 on learn.microsoft.com release info + support.microsoft.com/help/5132061)
- Current 26100 CU: **KB5132061** (2026-11 B, 2026-11-10, build **26100.9974**), SSU KB5132688 (26100.9971) is inside the msu. Its required **checkpoint CU is KB5043080** (26100.1742). No 24H2 D/preview release after it.
- Both ARM64 msus are already local: `/DATA/tank/ruan-win/w3/uup/Windows11.0-KB5043080-arm64.msu` (611 MB) and `Windows11.0-KB5132061-arm64.msu` (4.47 GB). Catalog names: `windows11.0-kb5043080-arm64_df540a05f9b118e339c5520f4090bb5d450f090b.msu`, `windows11.0-kb5132061-arm64_60ca6095fa14ce86f340e9b42b0d90a3ef48cde0.msu`.
- **24H2 Home/Pro is past end of updates** (release table: "End of updates"; Enterprise/IoT 24H2 until 2027-10-12). The same 26100 LCU still installs on Pro via DISM. Staying serviced on Pro means the 25H2 enablement package (26200) later; not done here.
- Steps (KernelErrataPatcher is proven on 1742, so go in two hops):
  1. Back up `win` first (uefi-win.img read-only dump, `tools/ruan-backup.py`). Check free space on C: (>= 15 GB).
  2. `scp -i /DATA/tank/ruan-win/ssh/ruan_ed25519 Windows11.0-KB5043080-arm64.msu ruan@<ip>:C:/Packages/` then over SSH: `dism /Online /Add-Package /PackagePath:C:\Packages\Windows11.0-KB5043080-arm64.msu /NoRestart` → reboot → `ver` must say 26100.1742 and the desktop must come up.
  3. Copy the KB5132061 msu into the same `C:\Packages` (only msus of this CU in that folder: DISM picks the checkpoint from there) and `dism /Online /Add-Package /PackagePath:C:\Packages\Windows11.0-KB5132061-arm64.msu /NoRestart`, reboot, expect 26100.9974.
  - Use DISM, not double-click/wusa: wusa goes through the Windows Update Agent, and wuauserv is Start=4 here (I: expect 0x80070422). DISM needs only TrustedInstaller, which nothing disables.
  - ruan-lite.ps1 did not use /ResetBase, so this works; after a good CU boot, `dism /Online /Cleanup-Image /StartComponentCleanup` again frees the superseded payload.
- If `whoami /groups` still lacks S-1-5-32-544, log in with the password and read `setup-log.txt` `[user]` and the UnattendGC log.
- The Win32-OpenSSH zip release is labelled Preview (all recent ones are); it is only the fallback.
- The stage partition can be deleted after a good install (the plan in STATE item 135).
