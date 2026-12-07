/* USB host variant (2026-12-03) of DSDT_UFS: UFS0 as DSDT_UFS, USB0 PNP0D10 enabled with uke's resources (one 0x0A600000/0x100000
 * region, GSIV 165, _CCA 0). Needs RuanTest UsbHostSwitch (UsbConfig StartController host + GCTL PrtCapDir=1) before bootmgfw.
 * UFS resources as lisa/peridot/uke: one region 0x01D84000/0x1C000, _CID CC_010901.
 * Netrani/SM7435 (ruan) minimal DSDT. Source: macOS/docs/hardware/private/ruan-live.dts. Compiles with iasl 2026-12-03.
 * Based on Silicium-ACPI Kodiak DSDT_Minimal.asl (CPU0-7 ACPI0007), extended with UFS and XHCI. */
DefinitionBlock ("DSDT_TOUCH.aml", "DSDT", 2, "QCOMM ", "SM7435 ", 3)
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

        // Touch: NT36532 (DT spi@a8c000 touch@0) driven by ruantouchbb.sys (/DATA/tank/ruan-win/touch/ruan-bb), which
        // bit-bangs SPI mode 0 on TLMM GPIO 10 MISO / 11 MOSI / 12 CLK / 13 CS and polls every 8 ms. No GENI/GPI access
        // (GPI register access hangs the bus on ruan), so no SpiSerialBus, GpioInt, GIO0 or PEP; no IRQ resource.
        // Region: TLMM base 0x0F100000, 0x1000 per pin, GPIO 0-54 (54 = touch irq, for later). The driver refuses any other base.
        // A future GIO0 (qcgpio) owning TLMM would overlap this region: then move touch to GpioIo/SpiSerialBus.
        Device (TCH0)
        {
            Name (_HID, "RUAN0001")
            Name (_UID, 0)
            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x0F100000, 0x00037000)
            })
            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        // Battery: ruanbatt.sys (windows/drivers/ruanbatt) reads the PM7250B gauge/charger READ-ONLY through the SPMI
        // arbiter v7 apps (EE 0) observer channel, as macOS RuanBattery.c. Core (APID map) + EE 0 observer window only;
        // no cnfg/chnls (no writes). The ADSP keeps owning charging. The driver refuses any other base.
        Device (BAT0)
        {
            Name (_HID, "RUAN0002")
            Name (_UID, 0)
            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x0C400000, 0x00003000)
                Memory32Fixed (ReadWrite, 0x0C440000, 0x00008000)
            })
            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        // Buttons: ruanbuttons.sys (windows/drivers/ruanbuttons), HID lower filter under mshidkmdf. Power = PMK8350 PON
        // KPDPWR, Vol-down = PON RESIN, Vol-up = PM6450 GPIO1, all read-only over the same EE 0 observer as BAT0.
        // No _CRS on purpose: the arbiter ranges are BAT0's; the driver maps them itself (a second claim risks Code 12).
        Device (BTN0)
        {
            Name (_HID, "RUAN0003")
            Name (_UID, 0)
            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        // Backlight: ruanbacklight.sys (windows/drivers/ruanbacklight). Silergy SY7758 at I2C 0x2E on QUP0 SE1 (GENI,
        // DT i2c@984000), polled FIFO I2C. GCC pages are read only (CBCR "clock off" checks before the SE is touched).
        Device (BKL0)
        {
            Name (_HID, "RUAN0004")
            Name (_UID, 0)
            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x00984000, 0x00004000)
                Memory32Fixed (ReadOnly, 0x00127000, 0x00001000)
                Memory32Fixed (ReadOnly, 0x00133000, 0x00001000)
                Memory32Fixed (ReadWrite, 0x00990000, 0x00004000)   // QUP0 SE4: second SY7758 (mirror)
            })
            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }
    }
}
