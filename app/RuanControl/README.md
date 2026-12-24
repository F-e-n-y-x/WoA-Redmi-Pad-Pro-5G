# Ruan Fixes (RuanControl.exe)

UI name "Ruan Fixes" since 2026-12-03; the exe, folder and mutex keep the RuanControl name. Version 1.1.0 (csproj `<Version>`, first numbered build: USB power control).

Tray app for Windows 11 (ARM64) on the Redmi Pad Pro 5G. Runs as admin (manifest `requireAdministrator`). Touch-first since 2026-12-03:
Windows 11 look (Fluent layer colours from the system light/dark theme and accent colour, Segoe UI Variable, Segoe Fluent Icons, rounded
setting cards), left nav rail (icons only below 640 DIP width), all targets 48 DIP or more, toggle switches and segmented buttons instead of
check/combo boxes, finger-scrollable pages, PerMonitorV2 DPI (manifest + csproj), portrait and landscape (the window refits after a rotation).
Pages: Display, Battery, USB & boot, Remote access, Drivers, System, Logs. Source: `Program.cs` (backend + pages), `Fluent.cs` (theme +
controls + touch pan), `Flyout.cs` (tray flyout + OSD).

- **Tray flyout** (left-click the tray icon): battery %, one big brightness slider, Rotate (next 90 deg) and Portrait (reset), USB power
  toggle (manual on/off, one GET when the flyout opens), gear = open the window. Closes when it loses focus or on Esc. Double-click the icon or tray menu "Open Ruan Fixes" for the window.
- **Brightness keys**: Win + Ctrl + Up / Down = brightness +-10 % with a volume-style OSD (bottom centre, never takes focus). On by default;
  switch on the Display page, stored in `HKCU\Software\RuanControl\Hotkeys` (not in ruan.cfg: UEFI counts unknown keys as bad lines).
- **Start**: the logon task passes `--tray` (tray only, no window, no backlight IOCTL). Starting the exe again without `--tray` (single
  instance, event `RuanControl.show`) brings the running window up.
- **Scrolling**: pages have no native scroll bar (it stayed light in dark mode); a thin Fluent indicator shows while scrolling, widens near the right edge and can be dragged; wheel and Tab focus scroll too. Text boxes and lists keep native bars themed with `DarkMode_Explorer`. An app message filter pans a page when a touch-promoted mouse drag (or a legacy pan gesture) moves more than 10 DIP,
  wherever it started; the press under the finger is released, so no click. Sliders block the pan gesture so a finger drag moves the thumb;
  text boxes and lists scroll themselves. Mouse/RDP input is unchanged. Shortcut: no inertia on the mouse-promoted path.
- **Mica**: DWM gives the frame a dark/light title bar, round corners and Mica (flyout/OSD: acrylic); the client area is painted in the
  solid Fluent layer colours, because GDI text cannot sit on a translucent backdrop (BasicDisplay is CPU-composited anyway).
- Unhandled exceptions are appended to `C:\ProgramData\ruan\ruancontrol-errors.txt`.

## What it does
| Control | How |
|---|---|
| USB mode (next boot): Host (keyboard/Ethernet) / Debug (PC link) | `usb=host\|device` in `\ruan\ruan.cfg` on the ESP |
| USB power for accessories at boot: Auto / On / Off | `otg=auto\|on\|off` in the same file (missing = auto; research/usb-dock.md) |
| USB power now (no restart): Power USB devices + Automatic toggles, live status | ruanbatt 1.0.0.5 `\\.\RuanUsbPower` IOCTL GET 0x80022000 / SET 0x80022004 (0 off, 1 on, 2 auto); refreshed every 1 s only while the page is open; off asks first (drops USB Ethernet); research/usb-dock.md §6 |
| Restart to fastboot after reset | `fastboot_on_reset=1\|0` in the same file |
| Auto-restart off/15/30/60 min | `shutdown /a`, then `shutdown /r /t <s>` (one-shot, not re-armed after boot; the app cannot read back a pending timer, so it shows what it last set) |
| Remote Desktop on/off | `HKLM\SYSTEM\CurrentControlSet\Control\Terminal Server\fDenyTSConnections` + `netsh advfirewall firewall set rule group="remote desktop"` (English group name) |
| Restart now | `shutdown /r /t 0` (asks first) |
| Open ESP settings file | mounts the ESP, opens `ruan.cfg` in Notepad, unmounts when Notepad closes |

ESP access: enumerates volumes (`FindFirstVolume`/`FindNextVolume`), reads `IOCTL_DISK_GET_PARTITION_INFO_EX`, picks the GPT partition id `BA4E4483-4AB9-4A8B-AB1B-AAEEA688EE9C` (falls back to the only partition with the ESP type GUID), mounts it on a free letter (Z..G) with `SetVolumeMountPoint`, and removes the letter after each read/write. The cfg file format is defined in `windows/RUAN-CONTROL.md`; the parser keeps unknown keys, comments and line endings, and only rewrites the line it changes. Missing keys are shown as `usb=device`, `otg=auto`, `fastboot_on_reset=1` (the UEFI defaults in RUAN-CONTROL.md).

Closing the window hides it to the tray; tray menu: Open Ruan Fixes, Restart now, Exit. `--tray` starts hidden. Single instance.

## Brightness (Display page, flyout, keys)
Slider 0-100 % on `\\.\RuanBacklight` (ruanbacklight, ACPI\RUAN0004): IOCTL GET 0x80012000 (out: percent, chip level), SET 0x80012004 (in: percent). Opening the handle is the presence check and touches no hardware; if it fails, the slider is disabled and the reason is shown. GET (a read; it does set up the GENI I2C engine) runs only on a user action: the window or the flyout opens, or the first brightness key press. The logon task (`RuanControl-task.xml`) passes `--tray` since 2026-12-03, so the window stays hidden. SET on a user action (slider, key); a finger drag is coalesced to one SET per 50 ms plus the final value on release. Every SET saves the percent to `C:\ProgramData\ruan\brightness.txt` (a file: registry writes were lost across fast resets on 2026-12-10); a `--tray` start re-applies it once after 3 s (floor 10 %, no saved value = no IOCTL).

## Orientation (Display page, flyout)
Buttons 0 / 90 / 180 / 270 deg + "Reset to default"; flyout Rotate = current DMDO + 1, Portrait = DMDO_DEFAULT (= DMDO_DEFAULT, portrait). `EnumDisplaySettingsW` (current mode) → `ChangeDisplaySettingsExW` with `DMDO_n` (n x 90 deg counter-clockwise), width/height swapped on a 90/270 change, `CDS_UPDATEREGISTRY`; if that returns neither 0 nor 1, the CCD fallback `QueryDisplayConfig`/`SetDisplayConfig` (target rotation, SDC_APPLY|USE_SUPPLIED|SAVE|ALLOW_CHANGES). Result codes are shown under the buttons and appended to `C:\ProgramData\ruan\rotation-log.txt` with the session id. Only meaningful on the tablet's console session: over RDP it rotates the RDP display, over SSH nothing, and it can still return 0 (tooltip says so). Source: `windows/research/rotation.md` §3. Reset before installing any new display driver (Windows re-applies a saved rotation at boot).

## Battery page
Shows `RuanBattStatus` from `HKLM\SYSTEM\CurrentControlSet\Enum\ACPI\RUAN0002\<instance>\Device Parameters` (ruanbatt rewrites it every 10 s; meaning of the fields in `windows/research/battery.md`) and what Windows sees (`SystemInformation.PowerStatus`). The level row uses `pct=` from that line (else Windows' value); the flyout shows the same. Refresh button; refreshes when the page opens.

## Drivers page
Lists `*.inf` under `C:\ProgramData\ruan\drivers` (recursive). Install selected = `pnputil /add-driver "<inf>" /install`; Install all = `pnputil /add-driver C:\ProgramData\ruan\drivers\*.inf /subdirs /install`; Problem devices = `pnputil /enum-devices /problem`. Output shown in the tab and appended to `C:\ProgramData\ruan\drivers-log.txt`.

## Remote access page
sshd state (`sc query sshd`), RDP on/off, IPv4 addresses of interfaces that are up, the ssh command for the PC key (`/DATA/tank/ruan-win/ssh/ruan_ed25519`), Start/Stop SSH (`net start|stop sshd`). Copy puts the ssh command in the clipboard. Refreshes when the page opens.

## Logs page
Lists `*.txt` / `*.log` in `C:\ProgramData\ruan` (newest first) and shows the last 64 KB of the selected one; Open folder = Explorer.

## Adding a control
In `Program.cs`, inside a page method: `s.Add(new Row(glyph, title, description, right: control, below: control))`, then
`Switch(toggle, get, set)` / `Choice(segmented, get, set)` for the refresh-on-open + guarded-write contract.

## Build (on the Linux host)
```sh
export DOTNET_ROOT=/DATA/tank/ruan-win/tools/dotnet PATH=$DOTNET_ROOT:$PATH
cd windows/app/RuanControl
(cd test && dotnet run)            # RuanCfg self-test
dotnet publish RuanControl.csproj -c Release -p:TreatWarningsAsErrors=true -o /DATA/tank/ruan-win/out/RuanControl
rm -rf bin obj test/bin test/obj
```
Output: `/DATA/tank/ruan-win/out/RuanControl/RuanControl.exe` (self-contained single file, win-arm64, ~65 MB compressed; WinForms cannot be trimmed).

## Install on the tablet
The Pro install (pe-INSTALLPRO, `ruan-setup.cmd`) copies it to `C:\Program Files\RuanControl\` and registers the logon task "Ruan Fixes"
from `RuanControl-task.xml` (the config session names it "Ruan Control").

Update a running tablet over SSH (from the repo root; replaces the exe, keeps the old one as `.old.exe`, re-registers the task with `--tray`):
```sh
K=/DATA/tank/ruan-win/ssh/ruan_ed25519; T=ruan@192.168.10.102
iconv -f UTF-8 -t UTF-16 windows/winpe/installpro/payload/RuanControl-task.xml > /tmp/RuanControl-task.xml
scp -i $K /DATA/tank/ruan-win/out/RuanControl/RuanControl.exe /tmp/RuanControl-task.xml $T:C:/ProgramData/ruan/
ssh -i $K $T "taskkill /f /im RuanControl.exe & move /y \"C:\Program Files\RuanControl\RuanControl.exe\" \"C:\Program Files\RuanControl\RuanControl.old.exe\" & move /y C:\ProgramData\ruan\RuanControl.exe \"C:\Program Files\RuanControl\RuanControl.exe\" && schtasks /create /tn \"Ruan Fixes\" /xml C:\ProgramData\ruan\RuanControl-task.xml /f && schtasks /run /tn \"Ruan Fixes\""
```
`schtasks /run` starts it in the logged-on user's session (a process started straight from SSH would sit in session 0, invisible).

## Not tested
Built on Linux only (warnings as errors). The touch UI has not run on Windows yet: check fonts/glyphs, touch pan, flyout focus and the OSD on the device.
