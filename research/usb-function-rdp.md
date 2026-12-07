# RDP over the USB cable: tablet in USB device (function) mode (2026-12-03)

Read-only research. No tablet use. V = Verified (file/strings in our image or WIM), I = Inference.
Sources: installed image `/DATA/tank/ruan-win/install/win-read/lu0-win.img` (SYSTEM hive, file lists) and
`/DATA/tank/ruan-win/w2/iso-x/sources/install.wim` index 1 (Win11 IoT Ent LTSC 2024 Eval, ARM64, 26100).
Note: `ntfscat` returns **all-zero** DriverStore INFs and drivers (WOF/CompactOS compressed). So every INF and .sys
below was taken from the WIM (`wimlib-imagex extract`). Copies are in /tmp/usbfn-wim (not durable).

## Result in one line
The device-mode controller stack is inbox: ufx01000 + ufxsynopsys + urssynopsys + genericusbfn.
**No network function exists** on desktop Windows: no NCM, RNDIS or IpOverUsb function, and no IpOverUsbSvc.
The smallest working path is a raw vendor bulk pipe (GenericUSBFn) plus two small TCP relays (tablet and PC),
then `mstsc` on the PC. A real "tablet = USB NIC" needs a custom NCM function driver (WDK).

## 1. What is in the image
| Component | Status | HW IDs / notes |
|---|---|---|
| ufx01000.sys (UFX class extension) | V in drivers dir + Services\Ufx01000 | - |
| ufxsynopsys.sys (dwc3 function client) | V DriverStore + Services\ufxsynopsys | `ACPI\INT3445`, `URS\PNP0CA1&FUNCTION`, many `PCI\VEN_8086` → section `Install` (no filter). `ACPI\QCOM2484`, `URS\QCOM24B6&FUNCTION` → section `Install_Qualcomm` |
| `Install_Qualcomm` | V | adds `LowerFilters = QcUsbFnSSFilter`. That service is **not** in the hive and **not** in the WIM, so a QCOM ID makes the device fail to start (I: code 39/31). **Do not use QCOM2484/QCOM24B6.** |
| urssynopsys.sys (role switch) | V DriverStore + Services\UrsSynopsys, UrsCx01000 | `ACPI\QCOM24B6`, `ACPI\PNP0CA1` |
| qcursext.inf (extension INF) | V | `ACPI\QCOMFFE1` → `RoleSwitchMode=1` (Lahaina URS0 has _CID QCOMFFE1) |
| ufxchipidea / urschipidea | V | ChipIdea IP, not relevant |
| genericusbfn.sys | V DriverStore + Services\genericusbfn | `USBFN\GENERICUSBFN`, `USBFN\MTP` (secured to a service SID), `USBFN\IpOverUSB` (secured to a service SID), `USBFN\UOSFlashing`, `USBFN\MainOSFlashing` |
| usbncm.inf / UsbNcm.sys | V | **host side** (`USB\Class_02&SubClass_0d&Prot_00`, `USB\MS_COMP_WINNCM`): the PC end only |
| netrndis.inf (rndismp6/usb80236) | V | host side RNDIS, PC end only |
| IpOverUsbSvc, MTP responder, QcUsbFnSSFilter | V absent | `wimlib-imagex dir` has no match |
| c_usbfn.inf (class USBFunctionController) | V | `BootCritical=1` for the class → a hang here hangs boot |
| `HKLM\SYSTEM\ControlSet001\Control\USBFN` | V absent | must be created |
- V ufxsynopsys.sys has no vendor ID strings (no INT3445/QCOM/PNP0CA1). It builds `ACPI\VEN_%S&DEV_%S` at run time. So the driver core is ID-agnostic; only the INF section differs.
- V ufx01000.sys registry strings: `\Control\USBFN\`, `\Control\USBFN\Configurations\`, `\Control\USBFN\Default`,
  `\Control\Usbfn\Settings`, `\Control\ManufacturingMode\Current\USBFN\`, and values `CurrentConfiguration`, `InterfaceList`,
  `Interfaces`, `InterfaceGuid`, `InterfaceDescriptor`, `InterfaceNumber`, `idProduct`, `ManufacturerString`, `ProductString`,
  `SerialNumberString`, `bDeviceClass`, `IpOverUsb`, `DualRoleDeviceConfiguration`.

## 2. How Qualcomm/WoA expose dwc3 as a function controller
- V Silicium-ACPI Lahaina `Decompiled/DSDT_MTP.dsl` L13405 (stock Qualcomm WoA layout, same at SM7435-era SoCs):
  - `Device(URS0)`: `_HID "QCOM1A8B"`, `_CID {"PNP0CA1","QCOMFFE1"}`, `_CCA 0`, `_DEP {PEP0, UCS0}`, `Memory32Fixed 0x0A600000/0xFFFFF`.
  - Child `USB0` `_ADR 0` = host (URS enumerates `URS\...&HOST` → usbxhci). IRQs A5 (165) + A2 + PDC wake IRQs.
  - Child `UFN0` `_ADR 1` = function (L13612). `_S0W 3`, `_CRS` Interrupt A5 (165, Shared) + A2 (162, SharedAndWake), and a `_DSM` (used by the Qualcomm filter, I).
  - Role comes from UCSI (`UCS0`) through `_DEP`; ruan has no UCSI in ACPI (ADSP owns Type-C).
- I Phones (Lumia WoA, Renegade, Duo/Aloha) use this URS + QCOM IDs + Qualcomm's own filter driver from the device BSP.
  Not checked online. Our image lacks that filter, so we cannot copy their IDs verbatim.
- V uke note (input.md L25): bare PNP0CA1 URS gave DPC_WATCHDOG_VIOLATION in host mode on the same stack.
- Desktop network function: V none inbox (table above). Phones had IpOverUsbSvc plus a PC-side IpOverUsb driver (WP SDK),
  which was TCP port forwarding, not a NIC. I: on desktop the `USBFN\IpOverUSB` node exists, but nothing serves it.

## 3. Minimal plan for ruan
### 3a. ACPI (one new device, no URS, no role switch)
First test, a direct function controller with the generic install (no filter):
```
Device (UFN0) {
    Name (_HID, "INT3445")       // ufxsynopsys.Install (no QcUsbFnSSFilter)
    Name (_UID, 0)
    Name (_CCA, 0)               // as USB0; try 1 if transfers corrupt
    Name (_CRS, ResourceTemplate () {
        Memory32Fixed (ReadWrite, 0x0A600000, 0x000FFFFF)
        Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 165 }
    })
    Method (_STA) { Return (0x0F) }
}
```
- Drop USB0 (PNP0D10) from this variant: the same MMIO cannot be shared by two FDOs.
- I: INT3445 may make ufxsynopsys take Intel paths (D3cold via `Needs=PciD3ColdSupported.HW`, which is registry-only). Strings show no hard-coded IDs, so the risk is low.
- Fallback B: `Device(URS0) {_HID "PNP0CA1"; _CRS memory}` with only a `UFN0 _ADR 1` child (IRQ 165) → `URS\PNP0CA1&FUNCTION`.
  It can watchdog like on uke, and with no UCSI/ID-pin input the URS role may stay "none" (I).
- Second IRQ (Lahaina A2): not needed for the first test. Check ruan DT `ssusb` interrupt names later.

### 3b. Registry (offline, in the WinPE tweak session or with hivex on a copy)
I: layout per MS "USB device-side drivers / function registry settings" docs. The value names are V (ufx01000 strings); check the exact types against the docs before the build.
```
HKLM\SYSTEM\CurrentControlSet\Control\USBFN
  idVendor=0x1209 (pid.codes test VID), idProduct=0x0001, ManufacturerString="ruan", ProductString="ruan-rdp"
  CurrentConfiguration (REG_SZ) = "rdp"
HKLM\...\USBFN\Configurations\rdp   InterfaceList (REG_MULTI_SZ) = "GenericUsbFn"
HKLM\...\USBFN\Interfaces\GenericUsbFn  InterfaceGuid = <GUID the tablet app opens>, InterfaceDescriptor = vendor class 0xFF, 2 bulk EPs
```
ufx then creates a `USBFN\GENERICUSBFN` child → genericusbfn.sys (the open `Install` section, no SID lock).

### 3c. Data path (inbox drivers only on both sides)
- Tablet: a small user-mode service (C, `usbfnioctl.h` `IOCTL_GENERICUSBFN_*`: activate bus, bind pipes, transfer in/out).
  It bridges the bulk pair to `127.0.0.1:3389` (one TCP stream; enough for mstsc). It fits in RuanControl.exe.
- PC (Linux, this host or zima): ~50 lines pyusb/libusb, listen `127.0.0.1:13389` ↔ bulk EPs. Then `xfreerdp /v:127.0.0.1:13389`.
  Windows PC: WinUSB via a one-line INF or Zadig (I: unknown whether UFX can serve MS OS compat-ID descriptors for auto-bind).
- Optional later: real NIC = custom KMDF/UMDF NCM function + NDIS miniport (WDK, VM). The PC side then needs nothing
  (Linux cdc_ncm, Windows UsbNcm.sys inbox).

### 3d. What the UEFI must leave
- Core in **device** mode (PrtCapDir=2), as after the MSD session: do **not** run `UsbHostSwitch(TRUE)` in this variant.
- Clocks/GDSC/HS PHY on. V the UsbfnDwc3Dxe EBS shutdown is software-only (input.md). I: the UsbConfigDxe EBS `EnterLPM`/`DisableUsbClocks` risk from usb-diagnosis.md applies here too.
- **Hidden risk (I):** without QcUsbFnSSFilter, nothing in Windows sets the dwc3-qcom glue VBUS/session override.
  Linux `dwc3-qcom.c` sets QSCRATCH `HS_PHY_CTRL` (QSCRATCH 0x0A6F8800 + 0x10) `UTMI_OTG_VBUS_VALID` BIT(20) and `SW_SESSVLD_SEL` BIT(28) for device mode
  (check offsets against the v6.18 source before use). Next UEFI build: after the MSD window, Print that register and keep both bits set.
  If they are clear, the PC never sees a connect. ufxsynopsys's dwc3 soft reset does not touch QSCRATCH (I).
- Attach: ufx needs an attach notification. I: ufxsynopsys gets it from dwc3 device events (connect/reset). If it waits for a VBUS
  notification that no driver sends, the pull-up never goes on. That is the second unknown; test shows it.

### 3e. How the PC sees it
- Pass: PC `lsusb` shows the VID/PID from 3b with one vendor interface (0xFF) and 2 bulk EPs. Tablet Device Manager: "USB Function
  Controller" (ufxsynopsys) + "Generic USB Function" with no yellow bang.
- Fail modes: no enumeration at all (QSCRATCH/PHY/attach), code 10 on ufxsynopsys (MMIO/clock), boot hang (BootCritical class).

## Test safety
- c_usbfn class is BootCritical: test only with a RAM-only `fastboot boot` variant image (DSDT_UFN). Keep the default image unchanged.
- Registry edits on a copy or in WinPE. The ROM session owns the tablet; no flashing.

## Not checked
- Online sources (Renegade/Duo/Aloha DSDTs, MS function-registry docs page) were not fetched. Section 2 phone claims are I.
- ufxsynopsys/ufx01000 not disassembled (INT3445 paths, attach source, MS OS descriptor support).
- ruan DT ssusb interrupt list (second IRQ) and the QSCRATCH offsets for ruan.
