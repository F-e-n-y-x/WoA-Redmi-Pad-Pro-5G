# USB-C VBUS (5 V OTG) in UEFI host mode (2026-12-03)

Symptom (uefi-ctl2.img): UsbConfig stop/start(host) = Success, GCTL host, PORTSC1/2 = 0x2A0 (PP=1, CCS=0) at t+0 and t+3 s,
an OTG mouse does not light up. So there is no VBUS.

## UsbPwrCtrlDxe.efi (Binaries/ruan/QcomPkg/Drivers/UsbPwrCtrlDxe, 40 KiB)

- It installs `gQcomUsbPwrCtrlProtocolGuid` {e07df17e-e79e-4150-9378-50623a14994a} (GUID at file 0x8068).
- The interface sits in .data at 0x80e8. Revision = **0x00010001**, so this is the v1.1 layout from QcomPkg
  `Include/Protocol/EFIUsbPwrCtrl.h` (BOOT.XF.3.3; the BOOT.MXF.2.5.1 copy is v1.4 and adds three more functions at the end).
  It has 11 function pointers:
  GetHwInfo 0x1550, GetVbusDetectStatus 0x156c, GetVbusSrcOkStatus 0x1588, GetHsUsbChgPortType 0x15a4,
  GetUsbIDStatus 0x15c0, GetTypeCPortStatus 0x15dc, GetTypeCPortPDStatus 0x15f8, SetSinkPower 0x1614,
  SetSourcePower 0x1630, **SetVbusSourceEn 0x164c (offset +0x50)**, SetVconnEn 0x1668.
- Every thunk first checks an init flag (byte at 0x8368). If the flag is not set it returns EFI_UNSUPPORTED.
- SetVbusSourceEn (impl 0x4b70): it validates the port, then walks a per-port config table (pointer at 0x8418, stride 200 bytes).
  The table has a primary backend type at +0x50 and a fallback at +0x54 ("Pri. Config Failed, Use %d"):
  - type 2: calls `gQcomPmicSchgProtocol` (ae6ae96e-…, pointer at 0x8428), function +0x60, with handle +0x58. This is the real PMIC SCHG OTG enable.
  - types 1 and 3: return **Success without touching hardware**.
  - any other type: EFI_UNSUPPORTED.
- The init code checks a platform type (0xf = RUMI) and "IsChargingSupported". It then fills the table from a platform config,
  which we cannot read statically without more work.

## UsbConfigDxe's own VBUS path

`Usb30EnableVbus` (0x9360) calls the helper at 0x80c8 only when field +0x80 of the core context is 5. That helper
LocateProtocols UsbPwrCtrl (cached at 0x13858) and calls `SetVbusSourceEn(0, TRUE)` (`ldr x8,[x8,#80]; mov w1,#1`).
If the field is not 5, nothing happens and Success comes back. So StartController = Success tells us nothing about VBUS.
Possible failure causes: field +0x80 != 5 on this path, the ruan port backend being type 1/3 (no-op, because the charger and Type-C
are owned by ADSP over pmic_glink), or PmicSchg not working in this UEFI.

## DT ownership (ruan-live.dts)

`qcom,pmic_glink` with `qcom,ucsi-glink`, `battery_charger` and `altmode`: under Android, ADSP firmware owns Type-C and the charger
(including OTG). A SCHG node with "otg-*" interrupts exists (line ~8867), but Linux does not drive it on this device.
**Direct PMIC/SPMI writes were skipped** because the OTG register and the SPMI ownership in UEFI (APPS vs ADSP) are not verified.

## Test build: out/uefi-ctl3.img (AcpiTablesUSB)

RuanTest `UsbVbusOn()` runs before Stop/Start(host). It prints:
`usb vbus: UsbPwrCtrl rev … hwinfo=… ports=… idx0=…` and
`usb vbus: SetVbusSourceEn(0,1)=%r detect=%r/%u srcok=%r/%u`.

How to read it:
- Unsupported: the init flag is not set, or the backend type is unknown.
- Success with srcok=0 and no mouse: a no-op backend (type 1/3). The next step is the pmic_glink/UCSI path or a verified SCHG OTG write.
- Success with srcok=1 and the mouse lights up: done. UsbConfigDxe's own call was just never reached.

Patch: windows/uefi/usb-vbus.patch. Write flags (RUAN_GPT_WRITE, RUAN_INSTALL_WRITE, RUAN_TOUCH_FORCE) stay 0, and the dsc/fdf were set back to AcpiTablesPE.
