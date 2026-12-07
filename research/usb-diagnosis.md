# USB host in Windows: diagnosis from the offline image (2026-12-03)

Read-only analysis of `/DATA/tank/ruan-win/install/win-read/lu0-win.img` (ntfscat, python-evtx, hivexsh). Tablet not touched.
Extracted copies: `/tmp/usbdiag/` (not durable). Windows' clock has no RTC: its times are 2024-03-31/04-01 UTC.

## Result in one line
Windows bound and **started** the xHCI controller and its root hub without errors. No device ever appeared on a port. The fault is below the xHCI register level: port connect (VBUS / HS PHY / Type-C role), not ACPI, driver, or host-mode switch.

## Boots found (System.evtx, Kernel-General 12)
| Boot | Windows time (UTC) | What |
|---|---|---|
| 1 | 04-01 07:45:56 | specialize pass, clock then set back to 03-31 19:18, planned restart |
| 2 | 03-31 19:18:42 | UFS-only ACPI, ended unclean (Kernel-Power 41 on next boot) |
| 3 | 03-31 19:29:14 to 19:34:47 (last event) | **USB ACPI boot**, about 5.5 min |

## Evidence
1. **setupapi.dev.log**: only 7479 bytes, one printer-driver section. No PNP0D10/USB entries (boot-time PnP installs are not logged there). `setupapi.setup.log` has nothing USB either.
2. **Microsoft-Windows-Kernel-PnP/Configuration.evtx** (the useful log), boot 3:
   - 19:29:14.835 event 400 `ACPI\PNP0D10\0` configured with `usbxhci.inf` 10.0.26100.712, inbox, match `ACPI\PNP0D10`.
   - 19:29:17.065 event 410 `ACPI\PNP0D10\0` **started**, Service USBXHCI, `Problem=0x0 Status=0x0`.
   - 19:29:17.073 event 400 `USB\ROOT_HUB30\3&20a5d118&0&0` configured with `usbhub3.inf`.
   - 19:29:17.202 event 410 root hub **started**, Service USBHUB3, `Problem=0x0 Status=0x0`.
   - These are the last 4 records of the log. No 411 (start failed), no 219, nothing after.
3. **System.evtx** (376 records): zero events from USBXHCI, USBHUB3, ACPI or Kernel-PnP. No controller-reset or enumeration-failure events.
4. **SYSTEM hive** (ControlSet001 is current):
   - `Enum\ACPI` = PNP0D10, QCOM24A5, the 8 CPUs. Nothing else.
   - `Enum\ACPI\PNP0D10\0`: Service `USBXHCI`, ConfigFlags `0x00040000` (normal), Driver `{36fc9e60-…}\0000`, FriendlyName `…(Standard,3.0,1.10)`. The "1.10" is HCIVERSION read from the hardware, so MMIO at 0x0A600000 works.
   - `Enum\USB` = **only** `ROOT_HUB30\3&20a5d118&0&0` (Service USBHUB3, ConfigFlags 0x40000). No `VID_xxxx` child, and no `VID_0000&PID_0002` "unknown device" node either.
   - `Services\USBXHCI`: Start 3, ImagePath USBXHCI.SYS, DependOnService Ucx01000: stock.
   - `SYSTEM.LOG2` (not replayed, strings only): PNP0D10 and ROOT_HUB30 entries only, no `VID_`.
5. **Role switch / UCSI**: no URS, UCSI, UcmCx or PNP0CA1 device exists in `Enum`; the DSDT has none. Nothing else claimed the controller.

## What this rules out
- **Controller not in host mode at handoff**: ruled out. In device mode the xHCI operational registers do not work, so the start would fail (code 10, event 411).
- **Core clocks / GDSC off after ExitBootServices**: ruled out for the dwc3 core. Reads returned a sane HCIVERSION and reset/run completed.
- **Driver missing, ACPI resources wrong, another driver claiming it**: ruled out.
- **`_CCA`**: not reached. It only matters once transfers run.
- **IRQ (GSIV 165)**: not proven good, but unlikely to be the cause here. The hub reads the first port status without needing a port-change interrupt; a connected device with a dead IRQ normally leaves a failed "unknown device" node and USBXHCI errors. Neither exists.

## Most likely cause
PORTSC never showed a connection. Two candidates, which this data cannot separate:
1. **HS PHY not alive in Windows.** `UsbConfigDxe.efi` contains `EnterLPM`, `DisableUsbClocks`, `gcc_eusb3_0_clkref_en`, `gcc_qusb2phy_prim_bcr`, and it registers an ExitBootServices handler. If that handler puts the PHY in low power or drops the PHY ref clock, the core still answers registers but the port is deaf. This fits both failures (dock and OTG adapter).
2. **No VBUS / wrong Type-C role.** The same binary has `UsbEnableVbus` / "failed to enable the Vbus" in the host path, so StartController(0,1) should try to turn on OTG 5 V, but nothing confirms it stayed on after EBS. This alone explains the OTG adapter; a self-powered dock should still connect, so candidate 1 is more likely.

Caveat: boot 3 ran only about 5.5 minutes and did not shut down cleanly, and I do not know at what moment the dock/adapter were plugged in.

## Smallest next change (diagnostic first, one build)
In RuanTest, right after `UsbHostSwitch(TRUE)` and with the powered hub + keyboard already plugged in, wait 2 s and Print:
- `PORTSC1` = 0x0A600420 (CAPLENGTH 0x20 + 0x400): bit 0 CCS, bit 9 PP, bits 10-13 speed.
- `GUSB2PHYCFG` = 0x0A60C200 (bit 6 SUSPHY).
- GCTL as today.

Then:
- **CCS=1 in UEFI**, nothing in Windows: the EBS handler kills the PHY/VBUS. Fix = stop UsbConfigDxe's EBS path from running in host mode (the "fallback" already noted in input.md), not a Windows change.
- **CCS=0 in UEFI**: host start did not bring up PHY or VBUS. Call the protocol's VBUS enable explicitly and check the eUSB2/QUSB2 PHY init before any Windows test.

Nothing needs changing in DSDT_USB.asl or in Windows for now.

## Not checked
- The hive's transaction log was not replayed (only string-scanned).
- The panel output of the 04:14 boot (`usb host: stop=… start=…`, GCTL line) was not available to me.
- UsbConfigDxe's EBS handler was not disassembled; candidate 1 rests on its strings.
- The PORTSC offset assumes CAPLENGTH 0x20 (standard for dwc3); read CAPLENGTH at 0x0A600000 to confirm.
