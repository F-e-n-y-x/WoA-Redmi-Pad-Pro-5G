# WinPE config session (2026-12-03, built, not run on the tablet yet)

One WinPE boot that configures the installed Windows offline. It uses the proven Install v2 pattern from
`winpe/install/diag.cmd`: default SanPolicy=1, disks 1-5 offline, disk 0 online with read-only cleared,
letters S=22 (label ESP), W=23 (label Windows), T=24 (label STAGE), label checks, log on T:.
It does no format, dism or bcdboot. It aborts if a label is wrong or if `W:\Windows\System32\config\SOFTWARE`/`SYSTEM` is missing.

Image: `/DATA/tank/ruan-win/w2/pe-CONFIG.img` (710 MiB; the push disk is 1.5 GiB).
WIM: `/DATA/tank/ruan-win/w2/diag/boot-config.wim`, which is `boot-inst.wim` with `/ruan` replaced.
Sources: `windows/winpe/config/`. Rebuild with `windows/tools/build-config-pe.sh` (it also overwrites `pe-D.img`).

## What it does
1. Writes `S:\ruan\ruan.cfg`: `usb=device menu_timeout=15 pc_window=0 touch_probe=0 fastboot_on_reset=1` (ASCII, CRLF).
2. Copies `RuanControl.exe` to `W:\Program Files\RuanControl\`, and `setup.cmd` + `RuanControl-task.xml` (UTF-16LE with BOM) to `W:\ProgramData\ruan\`.
   It also creates a one-shot service `RuanSetup` in the offline SYSTEM hive:
   - own process, auto start, ErrorControl 0, LocalSystem, depends on `Schedule`
   - ImagePath `C:\Windows\System32\cmd.exe /c C:\ProgramData\ruan\setup.cmd`

   On the next Windows boot the service runs `setup.cmd` as SYSTEM, which does three things:
   - `schtasks /create /xml` registers the task "Ruan Control": logon trigger, BUILTIN\Users, HighestAvailable, runs on battery, no time limit.
   - `schtasks /run` starts it.
   - `sc delete RuanSetup` removes the service.

   Its log goes to `C:\ProgramData\ruan\setup-log.txt`.
   Why not a Run/RunOnce key: the app's manifest is `requireAdministrator`, and Windows does not silently elevate startup entries, so it would never start.
3. Offline SYSTEM hive (ControlSet001; `Select\Current` is logged):
   - `Control\Terminal Server` `fDenyTSConnections=0`
   - `Services\SharedAccess\Parameters\FirewallPolicy\{Domain,Standard,Public}Profile` `EnableFirewall=0`
4. Offline SOFTWARE hive, `Microsoft\Windows\CurrentVersion\Run`:
   - `RuanAutoRestart` = `shutdown /r /t 1200 /c "ruan auto-restart"` only if `T:\autorestart` or `X:\ruan\autorestart` exists.
   - Otherwise the value is deleted. The default is off.

Every `reg add` is followed by a `reg query` in the log. Both hives are unloaded on every path. The summary stays on the panel for 2 min, then WinPE reboots.

## How to run (tablet in fastboot)
```sh
cd "/DATA/tower/Projects/Redmi Pad Pro 5G/windows"
UEFI=/DATA/tank/ruan-win/out/uefi-win.img tools/ruan-pe.sh /DATA/tank/ruan-win/w2/pe-CONFIG.img 6
```
The run takes about 1-2 min plus the 2 min summary hold. The reset afterwards lands in fastboot (PMIC mark).

Then boot Windows: `fastboot boot /DATA/tank/ruan-win/out/uefi-win.img`.
- `uefi-win.img` ignores `ruan.cfg`. Only the `uefi-ctl*` images read it.
- With a ctl image, `pc_window=0` means no PC push window. For a later `ruan-pe.sh` push, pick "PC link only" in the 15 s menu.
- On that first boot, the RuanSetup service registers the task. RuanControl should then open on the panel, with no `--tray` so it is visible.
- If `schtasks /run` came before the autologon, RuanControl appears from the next logon on.

## Check the result
- Log: `T:\ruan-config-log.txt`. Read it from the PC the same way as `ruan-install-log.txt`: `ruan-backup.py --part stage` + mtools.
  Look for `[ABORT]`, `rc=` lines, `0x0` for `fDenyTSConnections`/`EnableFirewall`, and the `RuanSetup` key dump.
- `C:\ProgramData\ruan\setup-log.txt` on `win` (NTFS) needs a `win` partition read + ntfs-3g, or RDP/RuanControl later.

## Auto-restart on
- The PC cannot write the stage FAT32 yet. No tool does it: `ruan-ufs-write.py data` writes raw blocks only, and the GPT write path is RUAN_INSTALL_WRITE builds only.
- So bake the flag into the WIM instead: `AUTORESTART=1 tools/build-config-pe.sh`, then run it again.
- To turn it off, rebuild without the flag and rerun. RuanControl's auto-restart control (`shutdown /r /t`) is the per-boot alternative.

## Caveats
- RDP is enabled but has no network path yet (USB host has no VBUS, no Wi-Fi). Account `ruan`/`ruan`, NLA works with that password.
- Not checked:
  - The cmd.exe-as-service trick: cmd exits in about 1 s and SCM logs 1067. If `schtasks /create` fails, the service is kept and re-runs on every boot until it works.
  - `schtasks /xml` group principal with HighestAvailable for an admin user (standard pattern, not tried here).
  - Whether `W:\hiberfil.sys` exists: it is logged. A hibernated or fast-startup Windows would ignore the offline hive edits. Every reset so far was a hard reset.
