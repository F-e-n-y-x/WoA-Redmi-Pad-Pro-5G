/*
 * ADSP + pmic_glink nodes for ruan (research/adsp-route.md, milestones A3/A4). NOT in any image yet.
 * Merge into DSDT_WIFI.asl (which already has SCM0, RPEN, PILC, IPCC, GLNK, IPC0, QSM, SSDD, PDSR, TFTP and PSUB "IDP07280").
 * Standalone here only so iasl can check it: iasl -tc ADSP_SNIPPET.asl
 * Sources: lisa DSDT (Silicium-ACPI) PMGK/PMBM/ABD/ADSP, ThinkPad X13s DSDT UCSI (aarch64-laptops/build misc/lenovo-thinkpad-x13s).
 * Removed vs lisa: every _DEP on PEP0 (no PEP on ruan), UCS0 (qcusbcucsi7280: needs PEP0 + GIO0 pin 0x23), PMGK.UPAN body.
 */
DefinitionBlock ("", "SSDT", 2, "RUAN", "ADSPSNIP", 1)
{
    External (\_SB.PSUB)
    External (\_SB.GLNK, DeviceObj)
    External (\_SB.PILC, DeviceObj)
    External (\_SB.IPC0, DeviceObj)
    External (\_SB.RPEN, DeviceObj)
    External (\_SB.SSDD, DeviceObj)
    External (\_SB.TFTP, DeviceObj)
    External (\_SB.PDSR, DeviceObj)

    Scope (\_SB)
    {
        // ADSP subsystem (qcsubsys7280 + qcsubsys_ext_adsp7280, ACPI\VEN_QCOM&DEV_0A1B&SUBSYS_IDP07280).
        // wdog: ruan-live.dts remoteproc-adsp interrupts-extended <&pdc 6 EDGE_RISING>; pdc-ranges pin 0 -> SPI 0x1E0, so
        // SPI 0x1E6 = GSIV 0x206 (same value as lisa). ARPC (FastRPC) left out of _DEP until A5 (sensors).
        // _STA 0 until A5: the E2 set's qcsubsys7280 binds QCOM0A1B and, without the ext_adsp edits (DetectionStatus 0, Action 1,
        // TZProcID 1), would PAS-load a second ADSP on top of the one our UEFI started.
        Device (ADSP)
        {
            Name (_DEP, Package () { \_SB.PILC, \_SB.GLNK, \_SB.IPC0, \_SB.RPEN, \_SB.SSDD, \_SB.TFTP, \_SB.PDSR })
            Name (_HID, "QCOM0A1B")
            Alias (\_SB.PSUB, _SUB)
            Method (_STA, 0, NotSerialized) { Return (Zero) }
            Name (_CRS, ResourceTemplate ()
            {
                Interrupt (ResourceConsumer, Edge, ActiveHigh, Exclusive, , , ) { 0x206 }
            })
        }

        // ACPI <-> driver bridge (qcabd.sys). Backs the GenericSerialBus field PMGK.UCSI below.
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
        // ChargerPD (Linux qcom_battmgr: SC7280/QCM6490 = property-based "SM8350" set); ruanbatt (BAT0) stays the battery meanwhile.
        Device (PMBM)
        {
            Name (_HID, "QCOM0A2A")
            Alias (\_SB.PSUB, _SUB)
            Name (_DEP, Package () { \_SB.PMGK })
            Method (_STA, 0, NotSerialized) { Return (Zero) }
            Name (_CRS, ResourceTemplate () {})
        }

        // UCSI (in-box UcmUcsiAcpiClient + UcmUcsiCx). Mailbox = one reserved 4 KiB page: 0xF7FFF000 is the last page of
        // MemoryMapLib "XNU Payload" (0xF4000000+0x4000000, Reserv, unused on the Windows path). A4 splits it into its own
        // "UCSI Mailbox" entry first (X13s used 0x808A0000, which is "TME" on ruan: not usable).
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
    }
}
