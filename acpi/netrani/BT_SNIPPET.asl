        // ---- Bluetooth stage B3 (research/bluetooth.md 3). Replaces the "stage W4, disabled" UAR8/BTH0 block of DSDT_UCSI.asl.
        // NOT in any built image yet. Needs: UEFI leaving QUP1 wrap1 + SE5 clocked at 7.3728 MHz, gpio14-17 func 1, BT_EN gpio35 high
        // (uefi-bt RUAN_BT_PROBE 2), and the /DATA/tank/ruan-win/bt/pkg drivers (qcuart7280 patched for no PEP).
        // UAR8: qcuart7280 reads _UID (Instance\8\EnableDma = 0 in its INF -> FIFO, no SMMU) and _STR "QUP_%d_SE_%d" + "4W"/"BT".
        // DT qcom,qup_uart@a94000: SPI 0x166 level-high -> GSIV 0x186. lisa: _DEP PEP0 and GpioInt (RX wake) on GIO0; both dropped
        // (no PEP0, no GIO0 on ruan; qcuart counts only the primary interrupt).
        Device (UAR8)
        {
            Name (_HID, "QCOM0A16")
            Alias (\_SB.PSUB, _SUB)
            Name (_UID, 0x08)
            Name (_CCA, Zero)
            Name (_STR, Unicode ("QUP_1_SE_5,4W,BT"))
            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x00A94000, 0x00004000)
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 0x186 }
            })
            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }
        // BTH0: qcbtfmuart_hsp7280 binds ACPI\VEN_QCOM&DEV_0A6B&SUBSYS_IDP07280. Only the UART connection: its GPIO open is skipped
        // when no GpioIo is present (RadioGPIOControled 0 in our INF); BT_EN stays as UEFI left it. lisa: _DEP + PEP0, PMIC.
        Device (BTH0)
        {
            Name (_HID, "QCOM0A6B")
            Alias (\_SB.PSUB, _SUB)
            Name (_DEP, Package () { \_SB.UAR8 })
            Name (_PRW, Package () { Zero, Zero })
            Name (_S4W, 0x02)
            Name (_S0W, 0x02)
            Name (_CRS, ResourceTemplate ()
            {
                UartSerialBusV2 (0x0001C200, DataBitsEight, StopBitsOne, 0xC0, LittleEndian, ParityTypeNone, FlowControlHardware,
                    0x0020, 0x0020, "\\_SB.UAR8", 0x00, ResourceConsumer, , Exclusive, )
            })
            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }
