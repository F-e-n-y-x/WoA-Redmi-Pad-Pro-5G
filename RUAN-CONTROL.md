# Ruan Control: boot menu + settings file

RuanTest (our UEFI boot app) now shows a boot menu on the panel and reads a small settings file from the Windows ESP.
Image: `/DATA/tank/ruan-win/out/uefi-ctl.img` (USB ACPI set, DSDT_USB). Source patch: `uefi/ruan-control-menu.patch`
(on top of `usb-host.patch` + `touch-probe.patch`). Not tested on the tablet yet.

Boot it the usual way: tablet in fastboot, then `fastboot boot /DATA/tank/ruan-win/out/uefi-ctl.img`.

## Settings file

Path: `\ruan\ruan.cfg` on the Windows ESP (FAT, partition GUID `BA4E4483-4AB9-4A8B-AB1B-AAEEA688EE9C`, the one `BootEsp` boots).
In Windows that is the hidden system partition. Edit it from an admin prompt: `mountvol S: /s` (or give it a letter in diskpart), `mkdir S:\ruan`, `notepad S:\ruan\ruan.cfg`.
Save it as UTF-8 or ANSI. A UTF-16 ("Unicode") file is ignored and the defaults are used.

UEFI only reads it (the FAT volume is opened read-only and the file is never written). If there is no file, the defaults apply.

```
# ruan.cfg: one key=value per line, '#' starts a comment
usb=device            # host | device: which Windows entry is the menu default
menu_timeout=5        # seconds the menu waits (0..60); 0 = no menu, boot the default at once
pc_window=120         # seconds to wait for a PC on USB before Windows (0..600); 0 = skip
touch_probe=0         # 1 = run the NT36532/SE3 touch probe (leaves QUP clocks + pins on)
fastboot_on_reset=1   # 1 = set the PMIC "bootloader" mark before Windows, so any reset lands in fastboot
display=native        # native | 1200x1920 | 1000x1600 | 800x1280 (GOP mode for Windows, needs uefi-modes*.img)
scale=0               # 1 = DPU stretches the display= window to the full panel (uefi-scale-touch.img on; not tested)
otg=auto              # auto | on | off: 5 V boost in host mode; auto = only when no dock/charger powers the port (uefi-daily2 on)
```

| Key | Values | Default | Effect |
|---|---|---|---|
| `usb` | `host`, `device` | `device` | Default menu entry: `host` = "Windows (USB host)", `device` = "Windows (USB debug)" |
| `menu_timeout` | 0..60 | 5 | Menu countdown. 0 = no menu |
| `pc_window` | 0..600 | 120 | USB PC link (log LUN + push LUN) before a Windows entry. 0 = straight to Windows |
| `touch_probe` | 0, 1 | 0 | Touch probe. **Change:** it ran on every boot before; now only with `touch_probe=1` |
| `fastboot_on_reset` | 0, 1 | 1 | 0 = no PMIC mark, so a Windows reset boots normally (not into fastboot) |
| `display` | `native`, `1200x1920`, `1000x1600`, `800x1280` | `native` | GOP mode set just before Windows (images from `uefi-modes*.img` on). Smaller modes are a centred 1:1 window with a black border, not scaled: the scanout stays 1600x2560 and Windows (BasicDisplay) writes that memory directly. Fewer pixels = less CPU work per frame. Log line `RuanTest: display WxH = GOP mode n: Success`. Patch: `uefi/display-modes.patch` |
| `scale` | `0`, `1` | `0` | 1 = after `display=WxH`, the DPU (VIG0 QSEED3LITE) upscales the window to 1600x2560: full screen, no border, slightly soft. Any unexpected DPU register leaves the letterbox. Log lines `dpu: …` and `RuanTest: display scale WxH -> panel: <status>` (on the panel for 3 s). Patch `uefi/dpu-scale.patch`, details research/gpu.md Stage 1 |
| `otg` | `auto`, `on`, `off` | `auto` | Host mode VBUS. `auto`: RuanTest reads PM7250B Type-C SNK_STATUS 0x1506 + USBIN 0x1310 b4; a powered dock/charger (Rp or VBUS seen) = no boost, it powers the port and charges; nothing seen = boost on (OTG adapter). `on` = always boost (uefi-daily behaviour; never with a powered dock). `off` = never boost. Log lines `RuanTest: usb otg: otg=…`. Images from `uefi-daily2.img` on; research/usb-dock.md |

Values are lowercase. Spaces, CRLF and a UTF-8 BOM are fine. Out-of-range numbers are clamped. Bad or unknown lines are skipped and counted.
The panel and the log show one line with the result, e.g.
`RuanTest: cfg Success, 0 bad line(s): usb=device menu_timeout=5 pc_window=120 touch_probe=0 fastboot_on_reset=1`
("Not Found" = no file, defaults; an extra line "cfg: no ESP with our GUID mounted" = the FAT volume was not up yet, defaults).

## Menu

Large text drawn on the panel (system font scaled x4 to x8), plus the same lines in small console text at the top (these also go to the log):

1. **Windows (USB host: keyboard/Ethernet)**: switches dwc3 to xHCI host before Windows and prints the USB diagnostics below.
2. **Windows (USB debug: PC link)**: dwc3 stays in device mode.
3. **PC link only (logs/push, no boot)**: USB session for `pc_window` s (120 s if that is 0). A pushed image still boots. Otherwise: fastboot.
4. **Restart to fastboot**: PMIC mark + reset.

Keys:
- **Volume Up / Volume Down**: move.
- **Power**: select. Press it **briefly**. A long press makes the PMIC reset the tablet before the bootloader mark is set, so it boots normally instead of into fastboot.
- Any key stops the countdown. With no key, the default entry (from `usb=`) starts after `menu_timeout` s.
- Every key is printed as `menu: key scan=0x.. char=0x..`. The Qualcomm ButtonsDxe should send Vol+ = SCAN_UP (0x1), Vol- = SCAN_DOWN (0x2), and Power = SCAN_SUSPEND (0x102) as Qualcomm's ABL menu expects. That is not checked on ruan yet. Any key other than Up/Down selects, so Power works whatever code it sends.
- Keys are read from every SimpleTextIn handle (ConSplitter and the keypad itself), in case ConIn has no keypad attached at that point.

Order for a Windows entry: menu, then the PC window (only if `pc_window` > 0; a push still wins), then the PMIC mark (if `fastboot_on_reset=1`), then the host switch (entry 1 only), then the Gunyah WDT off, then `bootmgfw.efi` from the ESP.
If Windows returns, the log is served for 90 s, then the tablet restarts into fastboot.

## USB host diagnostics (entry 1)

2 s after the host switch (keep the powered hub and keyboard plugged in before you choose the entry), read-only:
```
RuanTest: usb diag: CAPLENGTH 0x20 PORTSC1 xxxxxxxx (CCS c PED p PLS l PP p speed s)
RuanTest: usb diag: GUSB2PHYCFG xxxxxxxx (SUSPHY s) DCTL xxxxxxxx GSTS xxxxxxxx
```
These stay on the panel for 5 s (catch them on camera: host mode has no USB log, and bootmgfw clears the screen).
PORTSC1 = 0x0A600000 + CAPLENGTH + 0x400 (0x0A600420 if CAPLENGTH is 0x20). GUSB2PHYCFG 0x0A60C200, DCTL 0x0A60C704, GSTS 0x0A60C118 (Linux dwc3 core.h).
How to read the result: CCS=1 here and nothing in Windows = the ExitBootServices handler kills the PHY/VBUS. CCS=0 here = the host start brought up no PHY/VBUS. See `research/usb-diagnosis.md`.

## Not checked

- Nothing has been tested on the tablet: the Power key code, the panel orientation of the big text, or whether the keypad reaches ConIn.
- If the GOP is portrait while the tablet is held landscape, the menu appears sideways, the same as all UEFI text does.

## Fix 2: `out/uefi-ctl2.img` (2026-12-03, not tested on the tablet)

Patch `uefi/ruan-control-fix2.patch` (on top of `ruan-control-menu.patch`). Same USB ACPI set (DSDT_USB).

**What happened with uefi-ctl.img (05:34 photo):** after "Windows (USB host)" the panel showed the switch and both diag lines, then nothing more, and Windows did not start.
The hang came in the 5 s hold after the diag, before `GunyahWdtOff` printed. `BootEsp` had already found the ESP and loaded `bootmgfw.efi` (it prints nothing before `PrepareWindows`).
uefi-usb.img (which booted) had no hold: it called StartImage within milliseconds of the switch.
Likely cause, not proven: a boot-services timer callback (Qualcomm USB device stack or keypad) ran during the 7 s of stalls against the core that was now in host mode.

**Fix:**
- The host switch is now the last step before StartImage: mark, Gunyah WDT off, switch.
- From the GCTL write to the end of the hold, RuanTest runs at TPL_NOTIFY, so no TPL_CALLBACK/NOTIFY event can run. StartController itself still runs at TPL_APPLICATION.
- Nothing calls ConnectController after the switch, so no UEFI xHCI/UsbBus driver ever binds to the controller.
- New last line `RuanTest: usb host: hold done`. If it is missing, the hang is inside the switch, diag or hold. If it shows but Windows does not start, the hang is after the TPL is restored (a pending callback) or in bootmgfw.

**New diag**, printed twice (`t+0` right after the switch, `t+3s` 3 s later), then a 3 s hold:
```
RuanTest: usb diag t+0: CAPLENGTH 0x20 MaxPorts n GUSB2PHYCFG .. (SUSPHY s) DCTL .. GSTS ..
RuanTest: usb diag t+0: PORTSC1 xxxxxxxx (CCS c PED p PLS l PP p speed s)     (one line per port, up to 8)
RuanTest: usb diag t+0: protocol USB2.0 ports a-b                              (xHCI Supported Protocol caps)
RuanTest: usb diag t+0: protocol USB3.x ports c-d
```
MaxPorts = HCSPARAMS1[31:24]. PORTSCn = 0x0A600000 + CAPLENGTH + 0x400 + 0x10*(n-1). The 05:34 PORTSC1 `00000200` (PLS 5 = RxDetect) is a USB3 link state.
So port 1 is probably the SS port, and a USB2 hub or keyboard would show on the USB2 port (often port 2). The protocol lines confirm which port is which.
CCS=1 on the USB2 port with nothing in Windows means the problem is at ExitBootServices. CCS=0 on every port means no PHY/VBUS (see `research/usb-diagnosis.md`).
