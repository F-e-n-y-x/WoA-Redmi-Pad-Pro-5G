/* ADSP stage A4 UCSI (2026-12-05) = DSDT_ADSP + UCSI (USBC000, mailbox 0xF7FFF000 page carved out of "XNU Payload").
 * Base: ADSP stage 1 (2026-12-04) = DSDT_WIFI + ADSP_SNIPPET.asl (research/adsp-route.md, audio-plan.md 3): ADSP (QCOM0A1B, _STA 0x0F,
 * UEFI RuanTest AdspBootRun starts it; qcsubsys_ext_adsp7280 must keep it, not PAS-load a second one), ABD, PMGK, PMBM (_STA 0).
 * UCSI _STA follows PMGK.LKUP (set by qcpmicglink LKST when the PMIC_RTR_ADSP_APPS link is up): UCSI appearing = ADSP charger PD answers.
 * No PEP0 anywhere (none on ruan). Previous header (DSDT_WIFI): */
/* Wi-Fi/BT draft (2026-12-03) = DSDT_TOUCH (UFS0, USB0, TCH0, BAT0, BTN0, BKL0; superset, keep in sync) + the WPSS/WCN6750 device set of lisa's DSDT (Silicium-ACPI
 * Platforms/Xiaomi/lisa, SM7325 Kodiak, the only Windows port with WCN6750 Wi-Fi), values swapped for ruan from
 * macOS/docs/hardware/private/ruan-live.dts. For lisa's SC7280 driver set (qcscm, qcpil+ext, qcipcc7280, qcglink7280,
 * qcipcrouter7280, qcsubsys7280+ext_wpss, qcwlan7280+ext_wpss, QcTftpKmdf, qcpdsr, qcrpen). Plan: windows/research/wifi-port.md.
 * NOT BOOTED. Differences to lisa, on purpose:
 *  - no PEP0 (qcpep7280 = Kodiak clock/RPMh tables) and no MMU0 (qcsmmu7280 programs the apps SMMU, which Gunyah guards):
 *    their _DEP entries are dropped; UEFI powers the WCN rails and sets an SMMU bypass for SID 0x1C00 instead (wifi-port.md W1).
 *  - no TLOG/QCSK/ARPC/NSP0/ADSP/AMSS: only what the WPSS path needs.
 *  - BT (UAR8/BTH0) present but _STA 0 until stage W4: needs GIO0 (qcgpio), which would overlap TCH0's TLMM window.
 * Previous header (DSDT_TOUCH): */
/* USB host variant (2026-12-03) of DSDT_UFS: UFS0 as DSDT_UFS, USB0 PNP0D10 enabled with uke's resources (one 0x0A600000/0x100000
 * region, GSIV 165, _CCA 0). Needs RuanTest UsbHostSwitch (UsbConfig StartController host + GCTL PrtCapDir=1) before bootmgfw.
 * UFS resources as lisa/peridot/uke: one region 0x01D84000/0x1C000, _CID CC_010901.
 * Netrani/SM7435 (ruan) minimal DSDT. Source: macOS/docs/hardware/private/ruan-live.dts. Compiles with iasl 2026-12-03.
 * Based on Silicium-ACPI Kodiak DSDT_Minimal.asl (CPU0-7 ACPI0007), extended with UFS and XHCI. */
DefinitionBlock ("DSDT_UCSI.aml", "DSDT", 2, "QCOMM ", "SM7435 ", 3)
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
        // ruan A4b: USB role switch (in-box UrsSynopsys via _CID PNP0CA1), from lisa URS0; replaces the fixed PNP0D10 USB0.
        // UCM pairs UCSI.UCN0 with URS0.USB0.RHUB.PRT1 by identical _PLD. No _DEP (no PEP0/UCS0), no GIO0, no PDC wake IRQs.
        Device (URS0)
        {
            Name (_HID, "QCOM0A8B")  // _HID: Hardware ID
            Name (_CID, "PNP0CA1")  // _CID: Compatible ID
            Alias (\_SB.PSUB, _SUB)
            Name (_UID, Zero)  // _UID: Unique ID
            Name (_CCA, Zero)  // _CCA: Cache Coherency Attribute
            Name (_CRS, ResourceTemplate ()  // _CRS: Current Resource Settings
            {
                Memory32Fixed (ReadWrite,
                    0x0A600000,         // Address Base
                    0x000FFFFF,         // Address Length
                    )
            })
            Device (USB0)
            {
                Name (_ADR, Zero)  // _ADR: Address
                Name (_S0W, 0x03)  // _S0W: S0 Device Wake State
                Name (_CRS, ResourceTemplate ()  // _CRS: Current Resource Settings
                {
                    Interrupt (ResourceConsumer, Level, ActiveHigh, Shared, ,, )
                    {
                        0x000000A5,
                    }
                    Interrupt (ResourceConsumer, Level, ActiveHigh, SharedAndWake, ,, )
                    {
                        0x000000A2,
                    }
                })
                Device (RHUB)
                {
                    Name (_ADR, Zero)  // _ADR: Address
                    Device (PRT1)
                    {
                        Name (_ADR, One)  // _ADR: Address
                        Name (_UPC, Package (0x04)  // _UPC: USB Port Capabilities
                        {
                            One, 
                            0x09, 
                            Zero, 
                            Zero
                        })
                        Name (_PLD, Package (0x01)  // _PLD: Physical Location of Device
                        {
                            ToPLD (
                                PLD_Revision           = 0x2,
                                PLD_IgnoreColor        = 0x1,
                                PLD_Red                = 0x0,
                                PLD_Green              = 0x0,
                                PLD_Blue               = 0x0,
                                PLD_Width              = 0x0,
                                PLD_Height             = 0x0,
                                PLD_UserVisible        = 0x1,
                                PLD_Dock               = 0x0,
                                PLD_Lid                = 0x0,
                                PLD_Panel              = "BACK",
                                PLD_VerticalPosition   = "CENTER",
                                PLD_HorizontalPosition = "LEFT",
                                PLD_Shape              = "VERTICALRECTANGLE",
                                PLD_GroupOrientation   = 0x0,
                                PLD_GroupToken         = 0x0,
                                PLD_GroupPosition      = 0x0,
                                PLD_Bay                = 0x0,
                                PLD_Ejectable          = 0x0,
                                PLD_EjectRequired      = 0x0,
                                PLD_CabinetNumber      = 0x0,
                                PLD_CardCageNumber     = 0x0,
                                PLD_Reference          = 0x0,
                                PLD_Rotation           = 0x0,
                                PLD_Order              = 0x0,
                                PLD_VerticalOffset     = 0xFFFF,
                                PLD_HorizontalOffset   = 0xFFFF)

                        })
                    }
                }

                Method (_DSM, 4, NotSerialized)  // _DSM: Device-Specific Method
                {
                    While (One)
                    {
                        Name (TT00, Buffer (0x01)  // _T_x: Emitted by ASL Compiler, x=0-9, A-Z
                        {
                             0x00                                             // .
                        })
                        CopyObject (ToBuffer (Arg0), TT00) /* \_SB_.URS0.USB0._DSM.TT00 */
                        If ((TT00 == ToUUID ("ce2ee385-00e6-48cb-9f05-2edb927c4899") /* USB Controller */))
                        {
                            While (One)
                            {
                                Name (TT01, 0x00)  // _T_x: Emitted by ASL Compiler, x=0-9, A-Z
                                TT01 = ToInteger (Arg2)
                                If ((TT01 == Zero))
                                {
                                    While (One)
                                    {
                                        Name (TT02, 0x00)  // _T_x: Emitted by ASL Compiler, x=0-9, A-Z
                                        TT02 = ToInteger (Arg1)
                                        If ((TT02 == Zero))
                                        {
                                            Return (Buffer (One)
                                            {
                                                 0x1D                                             // .
                                            })
                                            Break
                                        }
                                        Else
                                        {
                                            Return (Buffer (One)
                                            {
                                                 0x01                                             // .
                                            })
                                            Break
                                        }

                                        Break
                                    }

                                    Return (Buffer (One)
                                    {
                                         0x00                                             // .
                                    })
                                    Break
                                }
                                ElseIf ((TT01 == 0x02))
                                {
                                    Return (Zero)
                                    Break
                                }
                                ElseIf ((TT01 == 0x03))
                                {
                                    Return (Zero)
                                    Break
                                }
                                ElseIf ((TT01 == 0x04))
                                {
                                    Return (0x02)
                                    Break
                                }
                                Else
                                {
                                    Return (Buffer (One)
                                    {
                                         0x00                                             // .
                                    })
                                    Break
                                }

                                Break
                            }
                        }
                        Else
                        {
                            Return (Buffer (One)
                            {
                                 0x00                                             // .
                            })
                            Break
                        }

                        Break
                    }
                }

                Method (PHYC, 0, NotSerialized)
                {
                    Name (CFG0, Package (0x00){})
                    Return (CFG0) /* \_SB_.URS0.USB0.PHYC.CFG0 */
                }
            }

            Device (UFN0)
            {
                Name (_ADR, One)  // _ADR: Address
                Name (_S0W, 0x03)  // _S0W: S0 Device Wake State
                Device (RHUB)
                {
                    Name (_ADR, Zero)  // _ADR: Address
                    Device (PRT1)
                    {
                        Name (_ADR, One)  // _ADR: Address
                        Name (_UPC, Package (0x04)  // _UPC: USB Port Capabilities
                        {
                            One, 
                            0x09, 
                            Zero, 
                            Zero
                        })
                        Name (_PLD, Package (0x01)  // _PLD: Physical Location of Device
                        {
                            ToPLD (
                                PLD_Revision           = 0x2,
                                PLD_IgnoreColor        = 0x1,
                                PLD_Red                = 0x0,
                                PLD_Green              = 0x0,
                                PLD_Blue               = 0x0,
                                PLD_Width              = 0x0,
                                PLD_Height             = 0x0,
                                PLD_UserVisible        = 0x1,
                                PLD_Dock               = 0x0,
                                PLD_Lid                = 0x0,
                                PLD_Panel              = "BACK",
                                PLD_VerticalPosition   = "CENTER",
                                PLD_HorizontalPosition = "LEFT",
                                PLD_Shape              = "VERTICALRECTANGLE",
                                PLD_GroupOrientation   = 0x0,
                                PLD_GroupToken         = 0x0,
                                PLD_GroupPosition      = 0x0,
                                PLD_Bay                = 0x0,
                                PLD_Ejectable          = 0x0,
                                PLD_EjectRequired      = 0x0,
                                PLD_CabinetNumber      = 0x0,
                                PLD_CardCageNumber     = 0x0,
                                PLD_Reference          = 0x0,
                                PLD_Rotation           = 0x0,
                                PLD_Order              = 0x0,
                                PLD_VerticalOffset     = 0xFFFF,
                                PLD_HorizontalOffset   = 0xFFFF)

                        })
                    }
                }

                Name (_CRS, ResourceTemplate ()  // _CRS: Current Resource Settings
                {
                    Interrupt (ResourceConsumer, Level, ActiveHigh, Shared, ,, )
                    {
                        0x000000A5,
                    }
                    Interrupt (ResourceConsumer, Level, ActiveHigh, SharedAndWake, ,, )
                    {
                        0x000000A2,
                    }
                })
                Method (_DSM, 4, NotSerialized)  // _DSM: Device-Specific Method
                {
                    While (One)
                    {
                        Name (TT00, Buffer (0x01)  // _T_x: Emitted by ASL Compiler, x=0-9, A-Z
                        {
                             0x00                                             // .
                        })
                        CopyObject (ToBuffer (Arg0), TT00) /* \_SB_.URS0.UFN0._DSM.TT00 */
                        If ((TT00 == ToUUID ("fe56cfeb-49d5-4378-a8a2-2978dbe54ad2") /* Unknown UUID */))
                        {
                            While (One)
                            {
                                Name (TT01, 0x00)  // _T_x: Emitted by ASL Compiler, x=0-9, A-Z
                                TT01 = ToInteger (Arg2)
                                If ((TT01 == Zero))
                                {
                                    While (One)
                                    {
                                        Name (TT02, 0x00)  // _T_x: Emitted by ASL Compiler, x=0-9, A-Z
                                        TT02 = ToInteger (Arg1)
                                        If ((TT02 == Zero))
                                        {
                                            Return (Buffer (One)
                                            {
                                                 0x03                                             // .
                                            })
                                            Break
                                        }
                                        Else
                                        {
                                            Return (Buffer (One)
                                            {
                                                 0x01                                             // .
                                            })
                                            Break
                                        }

                                        Break
                                    }

                                    Return (Buffer (One)
                                    {
                                         0x00                                             // .
                                    })
                                    Break
                                }
                                ElseIf ((TT01 == One))
                                {
                                    Return (0x20)
                                    Break
                                }
                                Else
                                {
                                    Return (Buffer (One)
                                    {
                                         0x00                                             // .
                                    })
                                    Break
                                }

                                Break
                            }
                        }
                        ElseIf ((TT00 == ToUUID ("18de299f-9476-4fc9-b43b-8aeb713ed751") /* Unknown UUID */))
                        {
                            While (One)
                            {
                                Name (TT03, 0x00)  // _T_x: Emitted by ASL Compiler, x=0-9, A-Z
                                TT03 = ToInteger (Arg2)
                                If ((TT03 == Zero))
                                {
                                    While (One)
                                    {
                                        Name (TT04, 0x00)  // _T_x: Emitted by ASL Compiler, x=0-9, A-Z
                                        TT04 = ToInteger (Arg1)
                                        If ((TT04 == Zero))
                                        {
                                            Return (Buffer (One)
                                            {
                                                 0x03                                             // .
                                            })
                                            Break
                                        }
                                        Else
                                        {
                                            Return (Buffer (One)
                                            {
                                                 0x01                                             // .
                                            })
                                            Break
                                        }

                                        Break
                                    }

                                    Return (Buffer (One)
                                    {
                                         0x00                                             // .
                                    })
                                    Break
                                }
                                ElseIf ((TT03 == One))
                                {
                                    Return (0x39)
                                    Break
                                }
                                Else
                                {
                                    Return (Buffer (One)
                                    {
                                         0x00                                             // .
                                    })
                                    Break
                                }

                                Break
                            }
                        }
                        Else
                        {
                            Return (Buffer (One)
                            {
                                 0x00                                             // .
                            })
                            Break
                        }

                        Break
                    }
                }

                Method (PHYC, 0, NotSerialized)
                {
                    Name (CFG0, Package (0x00){})
                    Return (CFG0) /* \_SB_.URS0.UFN0.PHYC.CFG0 */
                }
            }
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

        // ---- Wi-Fi: lisa's WPSS stack. Every Qualcomm extension INF binds on ACPI\VEN_QCOM&DEV_xxxx&SUBSYS_IDP07280, so
        // PSUB must be an SC7280 board id. SOID..SIDM as lisa (left unpatched there too: the drivers do not gate on them).
        Name (PSUB, "IDP07280")
        Name (SOID, 0xFFFFFFFF)
        Name (SIDS, "899800000000000")
        Name (SIDV, 0xFFFFFFFF)
        Name (SVMJ, 0xFFFF)
        Name (SVMI, 0xFFFF)
        Name (SDFE, 0xFFFF)
        Name (SFES, "899800000000000")
        Name (SIDM, 0x0000000FFFFFFFFF)

        // qcscm.sys: SMC transport (PAS 6 for WPSS). No resources. lisa _DEP PEP0 dropped.
        Device (SCM0)
        {
            Name (_HID, "QCOM04DD")
            Alias (\_SB.PSUB, _SUB)
            Name (_UID, Zero)
        }

        // qcrpen.sys (restart/PDR notifier) + qcpil.sys (Hexagon loader). qcpilEXT7280.inf must be edited for ruan's carveouts
        // (its CAMERA entry 0x85300000 is ruan's wpss_region; PGCM 0x85800000+0x18D00000 is Kodiak's).
        Device (RPEN)
        {
            Name (_HID, "QCOM06E1")
            Alias (\_SB.PSUB, _SUB)
            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }
        Device (PILC)
        {
            Name (_HID, "QCOM06E0")
            Alias (\_SB.PSUB, _SUB)
            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        // qcipcc7280.sys. 4 interrupts are required (the driver creates exactly 4). 0x105 (MPROC, DT SPI 0xE5), 0x106, 0x107,
        // 0x2EA: the same numbers as in garnet's (SM7435) own IPCCDxe protocol table. The MMIO base is NOT from ACPI: use the
        // patched driver from windows/drivers/wifi-e2 (base 0xED10000 = DT 0xED18000 - APSS client 8 * 0x1000; compute
        // protocols 1-3 disabled because parrot has them at 0x400000, which one base cannot express).
        Device (IPCC)
        {
            Name (_HID, "QCOM06C2")
            Name (_UID, Zero)
            Alias (\_SB.PSUB, _SUB)
            Name (_CRS, ResourceTemplate ()
            {
                Interrupt (ResourceConsumer, Edge, ActiveHigh, Exclusive) { 0x105 }
                Interrupt (ResourceConsumer, Edge, ActiveHigh, Exclusive) { 0x106 }
                Interrupt (ResourceConsumer, Edge, ActiveHigh, Exclusive) { 0x107 }
                Interrupt (ResourceConsumer, Edge, ActiveHigh, Exclusive) { 0x2EA }
            })
        }

        // qcglink7280.sys: SMEM (0x80900000, same as Kodiak) + TCSR mutex 0x1F40000 (same) from its INF; WPSS = SMEM host 13,
        // IPCC client 0x18 signal 2 (same as ruan DT qcom,smp2p-wpss).
        Device (GLNK)
        {
            Name (_DEP, Package () { \_SB.IPCC, \_SB.RPEN })
            Name (_HID, "QCOM0A84")
            Alias (\_SB.PSUB, _SUB)
            Name (_UID, Zero)
        }
        // qcipcrouter7280.sys (QRTR)
        Device (IPC0)
        {
            Name (_DEP, Package () { \_SB.GLNK })
            Name (_HID, "QCOM0A0D")
            Alias (\_SB.PSUB, _SUB)
        }
        // Subsystem helpers qcsubsys needs (lisa: QSM, SSDD, PDSR, TFTP, SBTD). No resources.
        Device (QSM)
        {
            Name (_HID, "QCOM0A1E")
            Alias (\_SB.PSUB, _SUB)
            Name (_DEP, Package () { \_SB.GLNK, \_SB.IPC0, \_SB.PILC, \_SB.RPEN })
            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }
        Device (SSDD)
        {
            Name (_HID, "QCOM0A20")
            Alias (\_SB.PSUB, _SUB)
            Name (_DEP, Package () { \_SB.GLNK })
            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }
        Device (PDSR)
        {
            Name (_HID, "QCOM06DF")
            Alias (\_SB.PSUB, _SUB)
            Name (_DEP, Package () { \_SB.GLNK, \_SB.IPC0 })   // lisa: + PEP0
            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }
        Device (SBTD)
        {
            Name (_HID, "QCOM06E5")
            Alias (\_SB.PSUB, _SUB)
        }
        Device (TFTP)
        {
            Name (_HID, "QCOM06DC")
            Alias (\_SB.PSUB, _SUB)
            Name (_DEP, Package () { \_SB.IPC0 })
            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        // qcsubsys7280.sys + qcsubsys_ext_wpss7280.inf. remoteproc-wpss@8a00000 (qcom,parrot-wpss-pas): wdog SPI 0x24B edge
        // -> GSIV 0x26B (same number as lisa). The ext INF creates child WPSS\VEN_QCOM&DEV_0A28 ("QWLN") from the registry.
        Device (WPSS)
        {
            Name (_DEP, Package () { \_SB.PILC, \_SB.GLNK, \_SB.IPC0, \_SB.RPEN, \_SB.SSDD, \_SB.TFTP, \_SB.PDSR })  // lisa: + PEP0
            Name (_HID, "QCOM0AE2")
            Alias (\_SB.PSUB, _SUB)
            Method (_STA, 0, NotSerialized) { Return (0x0F) }
            Name (_CRS, ResourceTemplate ()
            {
                Interrupt (ResourceConsumer, Edge, ActiveHigh, Exclusive) { 0x26B }
            })

            // qcwlan7280.sys (WiFiCx). DT qcom,wcn6750: msi_addr 0x17210040 (GICD 0x17200000 + 0x10040; lisa 0x17A10040),
            // MSA = wlan_fw_region 0x82A00000/0xC00000 (lisa 0x80C00000), CE/DP IRQs SPI 0x300-0x31F edge -> GSIV 0x320-0x33F
            // (same as lisa, 0x33C wake as lisa). SMMU SID 0x1C00 (mask 1), IOVA pool 0xA0000000+0x10000000: no MMU0 here,
            // UEFI bypasses SID 0x1C00 (IOVA = PA). lisa _DEP PEP0/MMU0 dropped; _PRR WRST is a no-op power resource as lisa.
            Device (QWLN)
            {
                Name (_ADR, Zero)
                Name (_DEP, Package () { \_SB.IPC0 })
                Name (_PRW, Package () { Zero, Zero })
                Name (_S0W, 0x03)
                Name (_S4W, 0x03)
                Name (_PRR, Package () { \_SB.WPSS.QWLN.WRST })
                Name (_CRS, ResourceTemplate ()
                {
                    Memory32Fixed (ReadWrite, 0x17210040, 0x00000010)
                    Memory32Fixed (ReadWrite, 0x82A00000, 0x00C00000)
                    Interrupt (ResourceConsumer, Edge, ActiveHigh, Exclusive) { 0x320 }
                    Interrupt (ResourceConsumer, Edge, ActiveHigh, Exclusive) { 0x321 }
                    Interrupt (ResourceConsumer, Edge, ActiveHigh, Exclusive) { 0x322 }
                    Interrupt (ResourceConsumer, Edge, ActiveHigh, Exclusive) { 0x323 }
                    Interrupt (ResourceConsumer, Edge, ActiveHigh, Exclusive) { 0x324 }
                    Interrupt (ResourceConsumer, Edge, ActiveHigh, Exclusive) { 0x325 }
                    Interrupt (ResourceConsumer, Edge, ActiveHigh, Exclusive) { 0x326 }
                    Interrupt (ResourceConsumer, Edge, ActiveHigh, Exclusive) { 0x327 }
                    Interrupt (ResourceConsumer, Edge, ActiveHigh, Exclusive) { 0x328 }
                    Interrupt (ResourceConsumer, Edge, ActiveHigh, Exclusive) { 0x329 }
                    Interrupt (ResourceConsumer, Edge, ActiveHigh, Exclusive) { 0x32A }
                    Interrupt (ResourceConsumer, Edge, ActiveHigh, Exclusive) { 0x32B }
                    Interrupt (ResourceConsumer, Edge, ActiveHigh, Exclusive) { 0x32C }
                    Interrupt (ResourceConsumer, Edge, ActiveHigh, Exclusive) { 0x32D }
                    Interrupt (ResourceConsumer, Edge, ActiveHigh, Exclusive) { 0x32E }
                    Interrupt (ResourceConsumer, Edge, ActiveHigh, Exclusive) { 0x32F }
                    Interrupt (ResourceConsumer, Edge, ActiveHigh, Exclusive) { 0x330 }
                    Interrupt (ResourceConsumer, Edge, ActiveHigh, Exclusive) { 0x331 }
                    Interrupt (ResourceConsumer, Edge, ActiveHigh, Exclusive) { 0x332 }
                    Interrupt (ResourceConsumer, Edge, ActiveHigh, Exclusive) { 0x333 }
                    Interrupt (ResourceConsumer, Edge, ActiveHigh, Exclusive) { 0x334 }
                    Interrupt (ResourceConsumer, Edge, ActiveHigh, Exclusive) { 0x335 }
                    Interrupt (ResourceConsumer, Edge, ActiveHigh, Exclusive) { 0x336 }
                    Interrupt (ResourceConsumer, Edge, ActiveHigh, Exclusive) { 0x337 }
                    Interrupt (ResourceConsumer, Edge, ActiveHigh, Exclusive) { 0x338 }
                    Interrupt (ResourceConsumer, Edge, ActiveHigh, Exclusive) { 0x339 }
                    Interrupt (ResourceConsumer, Edge, ActiveHigh, Exclusive) { 0x33A }
                    Interrupt (ResourceConsumer, Edge, ActiveHigh, Exclusive) { 0x33B }
                    Interrupt (ResourceConsumer, Edge, ActiveHigh, ExclusiveAndWake) { 0x33C }
                    Interrupt (ResourceConsumer, Edge, ActiveHigh, Exclusive) { 0x33D }
                    Interrupt (ResourceConsumer, Edge, ActiveHigh, Exclusive) { 0x33E }
                    Interrupt (ResourceConsumer, Edge, ActiveHigh, Exclusive) { 0x33F }
                })
                PowerResource (WRST, 0x05, 0x0000)
                {
                    Method (_STA, 0, NotSerialized) { Return (0x0F) }
                    Method (_ON, 0, NotSerialized) { }
                    Method (_OFF, 0, NotSerialized) { }
                    Method (_RST, 0, NotSerialized) { }
                }
            }
        }

        // ---- ADSP (stage 1, from ADSP_SNIPPET.asl) ----
        // qcsubsys7280 + qcsubsys_ext_adsp7280 (ACPI\VEN_QCOM&DEV_0A1B&SUBSYS_IDP07280). wdog: ruan-live.dts remoteproc-adsp
        // <&pdc 6 EDGE_RISING>, pdc-ranges pin 0 -> SPI 0x1E0, so SPI 0x1E6 = GSIV 0x206 (same as lisa). _DEP as WPSS (lisa: + PEP0).
        Device (ADSP)
        {
            Name (_DEP, Package () { \_SB.PILC, \_SB.GLNK, \_SB.IPC0, \_SB.RPEN, \_SB.SSDD, \_SB.TFTP, \_SB.PDSR })
            Name (_HID, "QCOM0A1B")
            Alias (\_SB.PSUB, _SUB)
            Method (_STA, 0, NotSerialized) { Return (0x0F) }
            Name (_CRS, ResourceTemplate ()
            {
                Interrupt (ResourceConsumer, Edge, ActiveHigh, Exclusive) { 0x206 }
            })
        }

        // ACPI <-> driver bridge (qcabd.sys). Backs the GenericSerialBus field PMGK.UCSI below. No _DEP (lisa: PEP0).
        Device (ABD)
        {
            Name (_HID, "QCOM0427")
            Alias (\_SB.PSUB, _SUB)
            Name (_UID, Zero)
            OperationRegion (ROP1, GenericSerialBus, Zero, 0x0100)
            Name (AVBL, Zero)
            Method (_REG, 2, NotSerialized)
            {
                If ((Arg0 == 0x09)) { AVBL = Arg1 }
            }
        }

        // PMIC GLINK client (qcpmicglink7280.sys, channel PMIC_RTR_ADSP_APPS on edge "lpass"; exposes \\.\QCOMBATTMGR).
        Device (PMGK)
        {
            Name (_HID, "QCOM0A8E")
            Alias (\_SB.PSUB, _SUB)
            Name (_DEP, Package () { \_SB.GLNK, \_SB.ABD })
            Name (LKUP, Zero)
            Method (GEPT, 0, NotSerialized)
            {
                Name (BUFF, Buffer (0x04) {})
                CreateByteField (BUFF, Zero, STAT)
                CreateWordField (BUFF, 0x02, DATA)
                DATA = 0x03
                Return (DATA)
            }

            Name (_CRS, ResourceTemplate () {})
            Method (LKST, 1, NotSerialized)
            {
                LKUP = Arg0
                Notify (\_SB.UCSI, Zero)
                Return (Zero)
            }

            Method (USBN, 1, NotSerialized)
            {
                \_SB.UCSI.OPMR ()
                Notify (\_SB.UCSI, Arg0)
                Return (Zero)
            }

            // DP alt-mode pin assignment notify (INF UsbcPinAssignmentNotifyEn = 1). Stub until A6 (DP Alt Mode).
            Method (UPAN, 1, NotSerialized) { Return (Zero) }

            Field (\_SB.ABD.ROP1, BufferAcc, NoLock, Preserve)
            {
                Connection (I2cSerialBusV2 (0x0003, ControllerInitiated, 0x00000000, AddressingMode7Bit, "\\_SB.ABD", 0x00,
                                            ResourceConsumer, , Exclusive, )),
                AccessAs (BufferAcc, AttribRawBytes (0x30)),
                UCSI,   384
            }
        }

        // Battery miniclass over pmic_glink (qcbattminiclass7280.sys). _STA 0 until A3 shows the opcode dialect matches ruan's
        // ChargerPD; ruanbatt (BAT0) stays the battery meanwhile.
        Device (PMBM)
        {
            Name (_HID, "QCOM0A2A")
            Alias (\_SB.PSUB, _SUB)
            Name (_DEP, Package () { \_SB.PMGK })
            Method (_STA, 0, NotSerialized) { Return (Zero) }
            Name (_CRS, ResourceTemplate () {})
        }

        // UCSI (in-box UcmUcsiAcpiClient + UcmUcsiCx). Mailbox = one reserved 4 KiB page: 0xF7FFF000 is the last page of
        // MemoryMapLib "XNU Payload" (0xF4000000+0x4000000, Reserv, unused on the Windows path). UEFI MemoryMapLib carves it out as its own
        // "UCSI Mailbox" entry (uncached, reserved) (X13s used 0x808A0000, which is "TME" on ruan: not usable).
        Device (UCSI)
        {
            Name (_HID, EisaId ("USBC000"))
            Name (_CID, EisaId ("PNP0CA0"))
            Name (_UID, 0x03)
            Name (_DDN, "USB Type-C")
            Name (_DEP, Package () { \_SB.ABD, \_SB.PMGK })
            Method (_STA, 0, NotSerialized)
            {
                VERS = 0x0100
                CCI = Zero
                MSGI = Zero
                If ((\_SB.PMGK.LKUP > Zero)) { Return (0x0F) }
                Return (Zero)
            }

            Device (UCN0)
            {
                Name (_ADR, Zero)
                Name (_PLD, Package (0x01)  // physical location: UcmUcsiAcpiClient needs it per connector (renoir/lisa; without: Code 10 C0000034)
                {
                    ToPLD (PLD_Revision = 0x2, PLD_IgnoreColor = 0x1, PLD_Red = 0x0, PLD_Green = 0x0, PLD_Blue = 0x0,
                        PLD_Width = 0x0, PLD_Height = 0x0, PLD_UserVisible = 0x1, PLD_Dock = 0x0, PLD_Lid = 0x0,
                        PLD_Panel = "BACK", PLD_VerticalPosition = "CENTER", PLD_HorizontalPosition = "LEFT",
                        PLD_Shape = "VERTICALRECTANGLE", PLD_GroupOrientation = 0x0, PLD_GroupToken = 0x0,
                        PLD_GroupPosition = 0x0, PLD_Bay = 0x0, PLD_Ejectable = 0x0, PLD_EjectRequired = 0x0,
                        PLD_CabinetNumber = 0x0, PLD_CardCageNumber = 0x0, PLD_Reference = 0x0, PLD_Rotation = 0x0,
                        PLD_Order = 0x0, PLD_VerticalOffset = 0xFFFF, PLD_HorizontalOffset = 0xFFFF)
                })
                Name (_UPC, Package (0x04) { One, 0x09, Zero, Zero })  // connectable, Type-C USB2+SS with switch
            }

            Name (_CRS, ResourceTemplate () { Memory32Fixed (ReadWrite, 0xF7FFF000, 0x00000030, ) })
            OperationRegion (USBC, SystemMemory, 0xF7FFF000, 0x30)
            Field (USBC, ByteAcc, NoLock, Preserve)  // NoLock: no FACS on ruan (HW-reduced); Lock -> ACPI.sys AV 0x7E (lisa/renoir use NoLock)
            {
                VERS,   16,
                RESV,   16,
                CCI,    32,
                CTRL,   64,
                MSGI,   128,
                MSGO,   128
            }

            Name (BUFF, Buffer (0x32) {})
            CreateField (BUFF, Zero, 0x08, BSTA)
            CreateField (BUFF, 0x08, 0x08, BSIZ)
            CreateField (BUFF, 0x10, 0x10, BVER)
            CreateField (BUFF, 0x30, 0x20, BCCI)
            CreateField (BUFF, 0x50, 0x40, BCTL)
            CreateField (BUFF, 0x90, 0x80, BMGI)
            CreateField (BUFF, 0x0110, 0x80, BMGO)
            Method (OPMW, 0, Serialized)
            {
                BCTL = CTRL
                BMGO = MSGO
                \_SB.PMGK.UCSI = BUFF
                Return (Zero)
            }

            Method (OPMR, 0, Serialized)
            {
                BUFF = \_SB.PMGK.UCSI
                VERS = BVER
                CCI = BCCI
                MSGI = BMGI
                Return (Zero)
            }

            Method (_DSM, 4, Serialized)
            {
                If ((Arg0 == ToUUID ("6f8398c2-7ca4-11e4-ad36-631042b5008f")))
                {
                    Switch (ToInteger (Arg2))
                    {
                        Case (Zero) { Return (Buffer (One) { 0x0F }) }
                        Case (One) { Return (OPMW ()) }
                        Case (0x02) { Return (OPMR ()) }
                        Case (0x03) { Return (Zero) }
                        Case (0x04) { Return (One) }
                    }
                    Return (Zero)
                }
                Return (Buffer (One) { Zero })
            }
        }

        // ---- Bluetooth (stage W4, disabled): qcuart7280.sys on QUP1 SE5 (DT qcom,qup_uart@a94000, SPI 0x166 level ->
        // GSIV 0x186; lisa uses QUP0 SE? at its own address) + qcbtfmuart_hsp7280.sys on BTH0 (UartSerialBusV2 115200, HW flow).
        // BT_EN = TLMM gpio 35 (lisa 85), SW_CTRL 61, RX-wake gpio 17. Needs GIO0 (qcgpio, TLMM 0x0F100000), PEP for the SE clocks
        // (or UEFI-set clocks), and SE5 in FIFO/SE-DMA mode (macOS RuanBluetooth.cpp uses SE DMA, so not GSI-only).
        Device (UAR8)
        {
            Name (_HID, "QCOM0A16")
            Alias (\_SB.PSUB, _SUB)
            Name (_UID, 0x08)
            Name (_CCA, Zero)
            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x00A94000, 0x00004000)
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 0x186 }
            })
            Method (_STA, 0, NotSerialized) { Return (Zero) }
        }
        Device (BTH0)
        {
            Name (_HID, "QCOM0A6B")
            Alias (\_SB.PSUB, _SUB)
            Name (_DEP, Package () { \_SB.UAR8 })   // lisa: + PEP0, PMIC
            Name (_PRW, Package () { Zero, Zero })
            Name (_S4W, 0x02)
            Name (_S0W, 0x02)
            Name (_CRS, ResourceTemplate ()
            {
                UartSerialBusV2 (0x0001C200, DataBitsEight, StopBitsOne, 0xC0, LittleEndian, ParityTypeNone, FlowControlHardware,
                    0x0020, 0x0020, "\\_SB.UAR8", 0x00, ResourceConsumer, , Exclusive, )
                GpioIo (Exclusive, PullDown, 0x0000, 0x0000, IoRestrictionNone, "\\_SB.GIO0", 0x00, ResourceConsumer, , ) { 35 }
            })
            Method (_STA, 0, NotSerialized) { Return (Zero) }
        }
    }
}
