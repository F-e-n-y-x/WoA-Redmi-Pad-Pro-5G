# Input on Windows (ruan): USB host and touch plan

Written 2026-12-03 (research only; no tablet use). Tags: **V** = Verified (read in source or local file, cited), **I** = Inference.
Pinned upstream commits: uke = katty-projects/uke-woa-dualboot@main; pipa = nishant713/woa-pipa-v2@145dbeb09a;
SIL = Project-Silicium/Silicium-ACPI@84da366b2d; LISA = AistopGit/windows_oem_xiaomi_lisa@cd65241233; NABU = map220v/MiPad5-Drivers@b959a7f63f;
QSRC = Rivko/android-firmware-qti-sdm670 (leaked Qualcomm XBL source, boot_images/QcomPkg). DTS = macOS/docs/hardware/private/ruan-live.dts.

## Local facts (ruan)
- V DTS L731-780: `ssusb@a600000` "qcom,dwc-usb3-msm" reg 0x0A600000/0x100000 (one block; no separate glue node at +0x100000), child `dwc3@a600000` reg 0x0A600000/0xD800, SPI 0x85 (GSIV 165), `dma-coherent`, `dr_mode = "otg"`, `maximum-speed = "high-speed"`, usb-role-switch, extcon = EUD (`qcom,msm-eud@88e0000`). HS PHY `hsphy@88e3000` "qcom,usb-hsphy-snps-femto" (L790).
- V DTS: charger PMIC `qcom,pm7250b@2` reg <0x08 0x00> (SPMI SID 8) with `qcom,pm7250b-smb5` (chgr 0x1000, dcdc 0x1100); Type-C is reported via `qcom,ucsi-glink` (ADSP), which does not run under UEFI/Windows.
- V ruan UEFI already ships the Qualcomm host stack: `Platforms/Xiaomi/ruanPkg/Include/DXE.inc` L80-94 = UsbPwrCtrlDxe, UsbfnDwc3Dxe, XhciPciEmulationDxe, XhciDxe, UsbConfigDxe, UsbInitDxe (+ SPIDxe L66, TLMMDxe L35, ClockDxe L51, SPMIDxe L52, PmicDxeLa L36) in /DATA/tank/ruan-win/uefi-ruan.
- V (byte search of the ruan binaries): UsbConfigDxe.efi and XhciDxe.efi contain both UsbConfig protocol GUIDs uke uses (e722b03f-b250-42ce-8ebd-5bd51812d037, c8591faf-dbcc-479e-9ef2-fd085bc37bc7).
- V `strings ClockDxe.efi`: names `gcc_qupv3_wrap1_s3_clk`, `gcc_qupv3_wrap_1_m_ahb_clk`, `gcc_qupv3_wrap_1_s_ahb_clk`, `gcc_qupv3_wrap1_core(_2x)_clk` exist. SPIDxe.efi has "spi_close : clock disable fail" (it switches the SE clock itself).

## A) USB host (OTG keyboard/mouse)

### How uke does it
- V uke `overlay/Platforms/Xiaomi/ukePkg/Drivers/UkeGunyahWdtDxe/UkeGunyahWdtDxe.c`:
  - L139-145: callback on `gEfiEventBeforeExitBootServicesGuid`.
  - L33-39, L57-61: LocateProtocol of the Qualcomm UsbConfig protocol (GUIDs above). It requires `Revision == 0x20001` and calls a reverse-engineered vtable: StartController at +0x50, StopController at +0x58 (L14-30).
  - L66: `StopController(This, 0, 4)` (core 0, USB_DEVICE_MODE_SS).
  - L69: `StartController(This, 0, 1)` (USB_HOST_MODE_XHCI; the comment L68 says "InitHost + SetVbusEn").
  - L41, L72-77: GCTL RMW at **0x0A60C110**: `(v & ~(3<<12)) | (1<<12)` (PrtCapDir = host), then `dsb sy`.
  - It does no core soft reset, no GUSB2PHYCFG, no QSCRATCH and no PMIC/SPMI writes; VBUS is left to UsbConfigDxe.
- V uke `overlay/Silicium-ACPI/Platforms/Xiaomi/uke/DSDT_Ufs.asl` L53-66: `Device(USB0)` with `_HID "PNP0D10"`, `_UID 0`, `_CCA 0`, `_CRS { Memory32Fixed(ReadWrite, 0x0A600000, 0x00100000); Interrupt(Level, ActiveHigh, Exclusive){0xA5} }`. No _CID/_DSM/_S0W/_PRW/_DEP. L4: a bare PNP0D10 was chosen because urssynopsys (PNP0CA1 role switch) gave DPC_WATCHDOG_VIOLATION. The README (L36, L111) calls host mode "experimental" and suggests a USB-C hub.
- V `qine233/muuefi-odin` OdinUsbHostDxe.c (SM8350): at ReadyToBoot (L189) it signals the Qualcomm init-USB event 1c0cffce-fc8d-4e44-8c78-9c9e5b530d36 (L112, L151), waits 200 ms (L157), then the same GCTL PrtCapDir=1 write (L159-162). It also installs a do-nothing EFI_CLOCK_PROTOCOL stub (L177); do not copy that.
- V Qualcomm's own host init, QSRC `SDM670Pkg/Library/UsbConfigLib/UsbConfigUsbCores.c`:
  - `SynopsysInitHostConfig` L1270-1300: PrtCapDir = 1 plus GCTL BIT2 (U2EXIT_LFPS), PORTSC WCE, GRXTHRCFG, GSBUSCFG1.
  - VBUS goes through `gPmicUsbProtocol->EnableOtg(TRUE)` (EnableVbusSS1 L485-511, EnableVbus L1455-1474).
  - QSRC `Include/Protocol/EFIUsbConfig.h` L96/L98: `USB_HOST_MODE_XHCI = 1`, `USB_DEVICE_MODE_SS = 4`, which matches uke's arguments. The leaked revision is 0x00010003 (L508), not 0x20001, so **the vtable offsets must be checked against ruan's own UsbConfigDxe.efi** (I).
- V QSRC `Drivers/UsbfnDwc3Dxe/UsbfnDwc3.c` L140-158, L623: UsbfnDwc3Dxe has an ExitBootServices handler that calls `UsbfnDwcCoreShutdown()`. I: it runs after a BeforeExitBootServices hook and may halt or reset the core; this is the main ordering risk on ruan.

### Register reference
- V Linux v6.18 `drivers/usb/dwc3/core.h`:
  - GCTL 0xc110 (L101); `PRTCAPDIR(n) = n<<12`, host 1 / device 2 / otg 3 (L263-266); CORESOFTRESET BIT11 (L268).
  - GUSB2PHYCFG 0xc200 (L137); DCTL 0xc704 with RUN_STOP BIT31 and CSFTRST BIT30 (L159, L449-450); DSTS 0xc70c with DEVCTRLHLT BIT22 (L161, L520).
- V Linux v6.18 `drivers/usb/dwc3/dwc3-qcom.c`:
  - QSCRATCH base offset 0xf8800 (L41, L662-664).
  - HS_PHY_CTRL 0x10: UTMI_OTG_VBUS_VALID b20, SW_SESSVLD_SEL b28. SS_PHY_CTRL 0x30: LANE0_PWR_PRESENT b24 (L26-36).
  - The VBUS override is enabled only for peripheral mode (L688-692).
  - I: ruan QSCRATCH = **0x0A6F8800**; v6.6 sc7280.dtsi L3654-3656 has `usb@a6f8800` reg 0x400 (V).
- V VBUS on PM7250B: Linux v6.18 `pm7250b.dtsi` L47-49 `usb-vbus-regulator@1100`, L53-56 `typec@1500`.
  - `drivers/regulator/qcom_usb_vbus-regulator.c` L16-21, L71-72, L87-88: CMD_OTG = base+0x40 with OTG_EN bit0; OTG_CFG = base+0x53 with OTG_EN_SRC_CFG bit1 (cleared for SW control).
  - `qcom_pmic_typec_port.c` L73-80: TYPEC_MODE_CFG 0x44 (EN_SRC_ONLY b2, EN_SNK_ONLY b1).
  - I: with SID 8: 0x1153 clear bit1, 0x1140 set bit0; check 0x1544 bits 1-2 = 0. Unverified: whether the SPMI arbiter lets the EE that UEFI runs in write SID 8 (PmicDxeLa should own it; prefer its EnableOtg).

### Plan for ruan
1. I: DXE step (in RuanTest, since it already runs last before StartImage):
   - LocateProtocol(UsbConfig), print `Revision`, StopController(0,4), StartController(0,1), then GCTL RMW as uke does.
   - Before trusting the uke offsets, disassemble UsbConfigDxe.efi to confirm +0x50/+0x58 (rea/objdump).
   - Fallback: signal the init-USB event (RuanTest already signals gUsbControllerInitGuid) and write PrtCapDir=1 after 200 ms like odin.
2. I: Re-assert PrtCapDir=1 in a BeforeExitBootServices callback registered *after* UsbfnDwc3Dxe's, and as the last thing before `StartImage(bootmgfw)`, since RuanTest owns that call. If the Usbfn shutdown still wins, stop the Usbfn function driver first (it is only used for RuanTest's MSD window; skip that window in the host-mode image).
3. V/I DSDT: un-hide USB0 and copy uke's resources: one region 0x0A600000/0x100000, GSIV 165 Level/ActiveHigh, `_CCA 0` (uke and Qualcomm URS0 use 0; ruan DT says dma-coherent, so try 0 first, then 1). No IORT is in the Windows table set, so no SMMU mapping is needed (the SMMU stays in bypass as for UFS; I).
4. VBUS: first test with a self-powered USB-C hub (no PMIC writes). If devices do not enumerate, use the PMIC USB protocol's EnableOtg, then raw SPMI as the last resort.

## B) Touch (Novatek NT36532 on SPI)

### ruan hardware (V, DTS)
- Serial engine: `spi@a8c000` (L15957+), "qcom,spi-geni", reg 0x0A8C000/0x4000, IRQ SPI 0x164 → **GSIV 388 (0x184)**, level-high. QUP wrapper `qcom,qupv3-geni-se` at 0x0AC0000 (wrapper 1). GPI DMA `gpi_dma1` at 0x0A00000/0x60000.
- Pins: gpio10 MISO (`qup1_se3_l0`), gpio11 MOSI (`l1`), gpio12 CLK (`l2`), gpio13 CS (`l3`) (`qupv3_se9_spi_*_active`, L14218-14275), drive strength 6 → serial engine = **QUP wrapper 1 SE3 (clock gcc_qupv3_wrap1_s3_clk)**.
- `touch@0` (L15977-15988): "novatek,NVT-ts-spi", reg 0 (CS0), spi-max-frequency 0x927C00 (9.6 MHz), interrupt = TLMM gpio **54** (0x36) falling edge (type 2), `novatek,irq-gpio <.. 0x36 0x2001>`, pen-support.
  - No reset GPIO and no vdd/avdd supply in the node: power and reset presumably come with the panel (I). V: the node has `panel = <0x521 0x522>` (TDDI). Which panel is fitted decides the firmware variant (csot vs tianma-style).
- TLMM `pinctrl@f000000` "qcom,parrot-pinctrl" reg 0x0F000000/0x1000000, summary IRQ SPI 0xd0 → GSIV 240 (0xF0).

### Drivers found
- V **pipa NT36532 driver** (pipa `drivers/nt36532spi/nt36532spi.c`, 740 lines, + .inx):
  - Binding: it binds directly to the SPI controller node `ACPI\QCOM250F` (inx L3, L27) as a lower filter under mshidkmdf → hidclass.
  - SPI: its own polled-FIFO GENI SPI implementation, modelled on Linux spi-geni-qcom (c L2-9, L134-167): it maps the SE MMIO from _CRS (c L662-669) and sets 19.2 MHz / 2 = 9.6 MHz (c L164-165).
  - Polling: it polls touch every 20 ms (c L14, L517+). It uses no GpioInt, no qcspi, no qcgpio and no GPI.
  - **It hard-codes `Memory.Start != 0x990000` → fail (c L663): change it to 0x0A8C000.**
  - Firmware: it downloads touch firmware at D0 from `\SystemRoot\System32\drivers\nt36532_{csot,tianma}.bin` (c L11-13, hw_crc header parser L270-297, L336-370) and re-downloads after a chip reset (L530+). NT36532 is flash-less.
  - Dependencies: the PEP turns on clocks, bus votes and pins at D0 (c L8); the driver writes no GCC/TLMM registers. Reason it avoids Qualcomm SPI: qcspi8250.sys maps a hard-coded TLMM tile and stalls (c L4-5).
- V Qualcomm Kodiak (SC7280/SM7325) drivers in LISA `components/QC7325/...`:
  - `qcgpio7280.inf` L43: `ACPI\QCOM0A0C`, boot start, needs GPIOClx0101 (L60-63).
  - `qcspi7280.inf` L33: `ACPI\QCOM0A0E`, needs SpbCx; SE firmware `BSRC_SPI.bin` (L51-52).
  - `qcgpi7280.inf` L38: `ACPI\QCOM0A88`, NumGpii 12 (L58-67).
  - `qcpep.wd7280.inf` L33: `ACPI\QCOM0A17`.
  - SM8250 equivalents: SPI `QCOM250F`, nabu `QCOM050F`.
- V SIL `Platforms/Xiaomi/lisa/Decompiled/DSDT.dsl`:
  - GIO0 L20356-20391: `_HID "QCOM0A0C"`, `_UID 0`, Memory32Fixed(0x0F100000, 0x300000), Interrupt Level/ActiveHigh/Shared {0xF0, 0xF0, 0xF0, 0x22E, 0x228}, `OFNI` = Buffer{0xAF, 0x00} (pin count 175).
  - SP14 L14847-14873: `_HID "QCOM0A0E"`, `_UID 0x0E`, `_DEP {PEP0, QGP1, MMU0}`, `_CCA 0`, Memory32Fixed(0x00A94000, 0x4000), Interrupt Level/ActiveHigh/Exclusive {0x186}.
  - QGP0 L22786-22811: `QCOM0A88`, Memory32Fixed(0x00904000, 0x50000), IRQs 0x114, 0x115.
- V nabu touch: NABU `.../Drivers/Touch/nt36xxx.inf` HID `ACPI\NTTS3652` (L32), closed binary for NT36523, firmware path from the registry (L48-49).
  - SIL nabu DSDT L92571-92596: `_DEP {PEP0, GIO0, SP19}`, `SpiSerialBusV2(0, PolarityLow, FourWireMode, 8, ControllerInitiated, 9600000, ClockPolarityLow, ClockPhaseFirst, "\_SB.SP19")`, `GpioInt(Edge, ActiveLow, ExclusiveAndWake, PullUp, 0, "\_SB.GIO0"){0x27}`.
  - I: NT36532 support in that binary is unknown.

### PEP question
- V: every Qualcomm QUP/GPIO DSDT entry above has `_DEP` on PEP0, and PEP resource packages list the QUP clocks and TLMM pin states (pipa make_pipa_k.py L186-215 rewrites them).
- I: with no PEP loaded, nothing turns clocks off either. If UEFI leaves the SE3 clocks, AHB clocks and pin mux on, a PEP-free driver (pipa's) can work. No public port documents touch working without a PEP.
- Minimal PEP stub: not needed for the pipa route (the pipa node has no `_DEP`). For the qcspi/qcgpio route, you would need a real qcpep (heavy: SoC-specific Kodiak binary), or drop `_DEP` and accept that the drivers may still call PEP interfaces (I).

### Plan for ruan
1. UEFI (RuanTest, before StartImage), all through shipped Qualcomm protocols:
   - EFI_CLOCK_PROTOCOL GetClockID/EnableClock for `gcc_qupv3_wrap_1_m_ahb_clk`, `gcc_qupv3_wrap_1_s_ahb_clk`, `gcc_qupv3_wrap1_core_2x_clk`, `gcc_qupv3_wrap1_core_clk`, `gcc_qupv3_wrap1_s3_clk` at 19.2 MHz (V names exist).
   - TLMM protocol ConfigGpio: gpio10-13 to the qup1_se3 function, drive strength 6 mA.
   - Simpler alternative (I): open ruan's SPIDxe on this instance and never close it, if its config knows SE9.
   - Then read GENI_FW_REVISION_RO (0x0A8C000 + 0x68) and log it: the protocol field must say SPI (the SE firmware is loaded by XBL/TZ; neither pipa nor we load it).
2. ACPI (I): `Device(TCH0){ Name(_HID,"QCOM250F") Name(_UID,0) Name(_CRS, ResourceTemplate(){ Memory32Fixed(ReadWrite,0x0A8C000,0x4000) Interrupt(ResourceConsumer,Level,ActiveHigh,Exclusive){388} }) }`. No GIO0 or SpiSerialBus is needed for the polled driver.
3. Driver: build pipa nt36532spi with the base check changed to 0x0A8C000. Check its SPI mode/CS against ruan (mode 0, CS0). Install it test-signed (testsigning is already on).
4. Firmware: copy ruan's NT36532 firmware from Android `/vendor/firmware` (read-only adb, when the tablet is free) and compare its header with pipa's hw_crc parser before renaming it to nt36532_csot.bin.
5. Later: GIO0 (QCOM0A0C, 0x0F000000/0x1000000, GSIV 240, OFNI = parrot ngpios) + GpioInt gpio 54 for IRQ-driven touch instead of polling.

## Recommended first experiments
- **A (USB):** one RuanTest build that, just before StartImage(bootmgfw), does UsbConfig StartController(0,1) (after printing Revision and checking offsets) and the GCTL PrtCapDir=1 RMW. Then it reads back GCTL and logs it, followed by a DSDT with USB0 `_STA` 0x0F and uke's `_CRS`/`_CCA 0`.
  - Test with a self-powered USB-C hub + keyboard.
  - Pass = Device Manager shows "USB xHCI Compliant Host Controller" and the keyboard types. Fail with yellow-bang code 10 = the Usbfn ExitBootServices shutdown undid the core: move the write later or unload Usbfn.
- **B (touch):** a no-Windows probe first: in RuanTest, enable the five QUP wrapper-1 clocks + pin mux, then read GENI_FW_REVISION_RO and, if it is SPI, do one GENI FIFO SPI read of the NT36532 chip-ID register; log it to the RuanTest RAM log. Pass = not 0x00/0xFF. Only then patch and build the pipa driver and add the QCOM250F node.

Not checked: Renegade/edk2-msm sources; UsbConfigDxe.efi vtable/revision on ruan; whether UEFI can write PMIC SID 8; ruan's touch firmware blob format; Project-Aloha/SurfaceDuo ASL.

## USB host implementation
2026-12-03, built but **not tested on the tablet**. Image: `/DATA/tank/ruan-win/out/uefi-usb.img` (sha256 ef1698a4…b370), built with `ruan/AcpiTablesUSB.inf`. ruan.dsc/fdf are back on AcpiTablesPE.inf, and RUAN_GPT_WRITE / RUAN_INSTALL_WRITE are still 0. Patch: `windows/uefi/usb-host.patch` (RuanTest.c, AcpiTablesUSB.inf, DSDT_UFS→DSDT_USB.asl).

### What it does
`UsbHostSwitch(TRUE)` runs in BootEsp/BootPushed after MarkBootloader and right before StartImage:
1. LocateProtocol(e722b03f…), and require `Revision == 0x00010005`.
2. StopController(0, 4), then StartController(0, 1).
3. Only if Start succeeded: GCTL 0x0A60C110 RMW to PrtCapDir=1, then `dsb sy`, and Print GCTL before/after.

Every failure just prints and Windows still boots. If bootmgfw/BOOTAA64 returns, `UsbHostSwitch(FALSE)` (Stop 0,1 / Start 0,4) puts the core back in device mode for the log window.

DSDT_USB = DSDT_UFS plus USB0 PNP0D10, with:
- `_STA` 0x0F
- one region 0x0A600000/0x100000
- GSIV 165 Level/ActiveHigh
- `_CCA 0`

iasl compiles it with 0 errors. DSDT_UFS.asl recompiles byte-identical to the shipped DSDT_UFS.aml, and DSDT_USB.aml is in the built FVMAIN.Fv.

### Verified in our UsbConfigDxe.efi (Binaries/ruan/QcomPkg/Drivers/UsbConfigDxe, llvm-objdump; file offset = RVA)
- V GUID e722b03f-b250-42ce-8ebd-5bd51812d037 at .data 0x130c8 is **installed**:
  - code 0x3e48 calls gBS+0x148 (InstallMultipleProtocolInterfaces) with x1=0x130c8 and interface 0x13448 (=0x13338+0x110).
  - The interface is filled at 0x3cc8 by a 0xb8-byte copy from the template at 0x131e8.
- V GUID c8591faf-dbcc-479e-9ef2-fd085bc37bc7 (uke's fallback) at 0x131c8 is only **consumed**: 0x61b4 calls gBS+0x140 (LocateProtocol). That makes it a different protocol, so it is not used.
- V Template 0x131e8: **Revision 0x00010005** (uke checks 0x20001, which would never match on ruan).
  - Layout = the leaked QSRC `EFIUsbConfig.h` struct: UINT32 Revision padded to 8, then function pointers. +0x48 ExitUsbLibServices = NULL, **+0x50 = 0x1538, +0x58 = 0x1580**, +0x88 coreNum = 0, +0x8c modeType = 4 (device SS, matching the current MSD use).
  - The code checks this with STATIC_ASSERTs.
- V 0x1538 and 0x1580 are thin wrappers `mov w0,w1; mov w1,w2; bl` → (This, Core, Mode). Their error strings name them "UsbConfigStartController" and "UsbConfigStopController" (0xe820/0xe839).
- V The guard in UsbStartController (0x49b0-0x49d4) accepts core 0 only with mode 1 (host xHCI) or 4 (device SS). (0, 1) is allowed.
- V UsbConfigDxe itself uses dwc3 offset 0xc110 (mov w9,#0xc110 at 0x8f14 and 0xa6e8). That matches Linux GCTL and gives 0x0A600000+0xc110.

### ExitBootServices ordering (why there is no post-EBS write)
- V UsbfnDwc3Dxe, UsbConfigDxe, XhciDxe and UsbInitDxe each contain gEfiEventExitBootServicesGuid. Strings: "UsbfnExitBootService", "UsbInitExitBootService".
- V EDK2 `Mu_Basecore/MdeModulePkg/Core/Dxe/Event/Event.c` L507 uses InsertHeadList for the signal queue. So an EBS event created later by RuanTest at the same TPL is notified **before** the drivers' handlers, not after. "Registered after the others" does not mean "runs last".
- The only way to run truly last is to wrap gBS->ExitBootServices. That would touch dwc3 after four USB EBS handlers that may have gated its clocks, and an unclocked access can hang the bus inside winload's EBS. A working Windows boot could become a dead one, so it was not done.
- V QSRC `UsbfnDwc3Dxe/UsbfnDwc3.c` L140-158: UsbfnExitBootService → `UsbfnDwcCoreShutdown` (UsbfnDwc3Ch9.c L396). That is software-only cleanup (lists, flags, cable-status callback when attached): no GCTL write, no core soft reset. PrtCapDir should survive it (I: leaked SDM670 code, ruan is BOOT.MXF.2.0).
- Not checked: what the UsbConfigDxe, XhciDxe and UsbInitDxe EBS handlers do in host mode. uke uses the same order (host switch before EBS) on the same Qualcomm stack and works.

### Risks
- StartController(0, 1) may switch on OTG 5 V VBUS (QSRC host init calls PmicUsb EnableOtg). Test with a **self-powered hub only**, with the zima USB cable unplugged.
- RuanTest's Prints after SealLog only reach the panel (read them with the camera), not the USB log. Exception: the log window after a failed StartImage.
- `_CCA 0` vs the DT `dma-coherent`. If usbxhci loads but transfers fail or corrupt, try `_CCA 1`.
- The EBS handlers above (code 10 in Device Manager) may undo host mode. Fallback: an image that skips the MSD window/Usbfn, not a post-EBS write.
- The bare PNP0D10 has no role switch or PEP. Expect the port to stay in host mode for the whole session; no charging data role switch.

### How to test
1. `fastboot boot /DATA/tank/ruan-win/out/uefi-usb.img`, with a powered USB-C hub on the tablet (keyboard, USB Ethernet).
2. On the panel, expect:
   - `usb host: stop=… start=Success`
   - `GCTL xxxxxxxx -> yyyy1yyy (PrtCapDir 1)`
3. Pass = Windows Device Manager shows "USB xHCI Compliant Host Controller" and the keyboard and Ethernet work.
4. If start≠Success or the protocol is missing, Windows boots as before.
