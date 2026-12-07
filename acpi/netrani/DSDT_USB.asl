/* USB host variant (2026-12-03) of DSDT_UFS: UFS0 as DSDT_UFS, USB0 PNP0D10 enabled with uke's resources (one 0x0A600000/0x100000
 * region, GSIV 165, _CCA 0). Needs RuanTest UsbHostSwitch (UsbConfig StartController host + GCTL PrtCapDir=1) before bootmgfw.
 * UFS resources as lisa/peridot/uke: one region 0x01D84000/0x1C000, _CID CC_010901.
 * Netrani/SM7435 (ruan) minimal DSDT. Source: macOS/docs/hardware/private/ruan-live.dts. NOT compiled (no iasl on host).
 * Based on Silicium-ACPI Kodiak DSDT_Minimal.asl (CPU0-7 ACPI0007), extended with UFS and XHCI. */
DefinitionBlock ("DSDT_USB.aml", "DSDT", 2, "QCOMM ", "SM7435 ", 3)
{
    Scope (\_SB)
    {
        // cpu@0..cpu@700 (/cpus), UID n = MPIDR>>8; PPTT/APIC use the same UIDs.
        Device (CPU0) { Name (_HID, "ACPI0007") Name (_UID, 0) Method (_STA, 0, NotSerialized) { Return (0x0F) } }
        Device (CPU1) { Name (_HID, "ACPI0007") Name (_UID, 1) Method (_STA, 0, NotSerialized) { Return (0x0F) } }
        Device (CPU2) { Name (_HID, "ACPI0007") Name (_UID, 2) Method (_STA, 0, NotSerialized) { Return (0x0F) } }
        Device (CPU3) { Name (_HID, "ACPI0007") Name (_UID, 3) Method (_STA, 0, NotSerialized) { Return (0x0F) } }
        Device (CPU4) { Name (_HID, "ACPI0007") Name (_UID, 4) Method (_STA, 0, NotSerialized) { Return (0x0F) } }
        Device (CPU5) { Name (_HID, "ACPI0007") Name (_UID, 5) Method (_STA, 0, NotSerialized) { Return (0x0F) } }
        Device (CPU6) { Name (_HID, "ACPI0007") Name (_UID, 6) Method (_STA, 0, NotSerialized) { Return (0x0F) } }
        Device (CPU7) { Name (_HID, "ACPI0007") Name (_UID, 7) Method (_STA, 0, NotSerialized) { Return (0x0F) } }

        // /soc/ufshc@1d84000: ufs_mem 0x1d84000+0x3000, ICE 0x1d88000+0x8000, SPI 0x109 -> GSIV 297, level-high (type 4).
        // GUESS: _HID "QCOM24A5" is the Windows Qualcomm UFS HID on other SoCs (unverified for Netrani).
        // _CCA 1 = dma-coherent (DT). IORT named component \_SB.UFS0 maps stream ID 0x20.
        Device (UFS0)
        {
            Name (_HID, "QCOM24A5")
            Name (_CID, "CC_010901")
            Name (_UID, 0)
            Name (_CCA, 1)
            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x01D84000, 0x0001C000)
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 297 }
            })
            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        // /soc/ssusb@a600000 (glue 0xa600000+0x100000) / dwc3@a600000 (core 0xa600000+0xd800), SPI 0x85 -> GSIV 165, level-high.
        // XHCI = PNP0D10. IORT named component \_SB.USB0 maps stream ID 0x80. dr_mode otg, max HS (no SS PHY wired in DT).
        // GUESS: Qualcomm's DWC3 glue (PHY/clock/GDSC bring-up) is not covered by ACPI here; needs UEFI/driver support.
        Device (USB0)
        {
            Name (_HID, "PNP0D10")
            Name (_UID, 0)
            Name (_CCA, 0)  // uke and Qualcomm URS0 use 0; DT says dma-coherent, so try 1 if 0 fails
            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x0A600000, 0x00100000)
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 165 }
            })
            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }
    }
}
