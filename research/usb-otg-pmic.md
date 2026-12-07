# USB-C VBUS via PM7250B OTG boost (2026-12-03)

Follows usb-vbus.md: uefi-ctl3 showed UsbPwrCtrl `SetVbusSourceEn(0,1)=Success`, detect=0 and srcok=0. That is the no-op backend.

## Facts (V = verified in a file)
- V ruan-live.dts L8836-8903: `qcom,pm7250b@2` has `reg <0x08 0x00>`, so it is **SPMI SID 8** (the "@2" is only a name). It has `qcom,pm7250b-smb5` with
  `status = "disabled"` (L8855), `dcdc@1100` (irqs otg-fail, otg-oc-*), `usb@1300` and `typec@1500`. The arbiter is `spmi@c42d000`, `qcom,ee = 0` (L7844-7856).
- V ruan kernel `/DATA/tank/ruan-linux/android_kernel_xiaomi_sm7435/drivers/power/supply/qcom/smb5-reg.h`:
  - DCDC_BASE 0x1100 (L12), TYPEC_BASE 0x1500 (L16).
  - DCDC_CMD_OTG_REG 0x1140, OTG_EN_BIT b0 (L143-144).
  - DCDC_OTG_CFG_REG 0x1153, OTG_EN_SRC_CFG_BIT b1 (L150-151). 1 means Type-C hardware turns OTG on; 0 means software CMD_OTG does.
  - TYPE_C_MODE_CFG 0x1544, with EN_SRC_ONLY b2, EN_SNK_ONLY b1 and DISABLE b0 (L379-386).
  - Status registers: SNK 0x1506, SRC 0x1508, state machine 0x1509, MISC 0x150B (b0 CC_ATTACHED, b6 SNK_SRC_MODE) (L336-365).
- V the same tree's `drivers/regulator/qcom_usb_vbus-regulator.c` L17-20, L62-63 and L77: clear OTG_CFG b1, then enable = CMD_OTG b0.
  `qpnp-smb5.c` L2166 and `smb5-lib.c` L1927 do the same. **The register values are verified.** These are the input.md values (0x1153 b1 clear, 0x1140 b0 set).
- PPID = SID<<8 | peripheral: DCDC **0x811**, TYPEC **0x815**.
- V the ADSP owns the charger in UEFI too. `QcomChargerDxe` strings include "ChargerLib:: %a use PmicGlink" and ChargerPD logging over glink. `PmicGlinkDxe` only has
  the channels `PMIC_RTR_ADSP_APPS` and `PMIC_LOGS_ADSP_APPS`, with no UCSI/VBUS strings, and its protocol vtable is not reverse-engineered.
- **Open: APID ownership.** It can only be read at runtime, from arbiter cnfg + 4*apid, bits 2:0. With ADSP ChargerPD live, owner != 0 (ADSP's EE) is the likely
  result. If so, an EE 0 write would come back "denied".

## Build: out/uefi-ctl5.img (AcpiTablesUSB; dsc/fdf set back to AcpiTablesPE)
- New `RuanTest/UsbOtgPmic.c/.h`, `PmicOtgOn()`, called in `UsbHostSwitch()` right after `UsbVbusOn()` (after SetVbusSourceEn).
- By default it only reads, through the observer channel, which needs no ownership. For each peripheral it prints one panel line:
  `usb otg: dcdc ppid 811 apid N owner O (ee 0) irqown I 04=.. 05=.. 0b=.. 40=.. 52=.. 53=.. 56=..`
  `usb otg: typec ppid 815 apid N owner O (ee 0) irqown I 04=.. 05=.. 06=.. 08=.. 09=.. 0b=.. 44=..`
- The write is staged but compiled out: `RUAN_OTG_WRITE 0`. Turning it on also requires owner == EE 0 at runtime. The write is read-modify-write 0x53 &~2, then 0x40 |1,
  then 50 ms, then a re-dump. Every poll is bounded (BR_POLLS). RUAN_GPT_WRITE, RUAN_INSTALL_WRITE and RUAN_TOUCH_FORCE stay 0.
- Patch: windows/uefi/usb-otg-pmic.patch (RuanTest.c, RuanTest.inf, the new files).

## How to test and read it
Boot ctl5 with the **OTG adapter and the mouse plugged in**, so the Type-C status means something. Read the two lines with the camera.
| Reading | Meaning / next step |
|---|---|
| dcdc 04/05 look like a peripheral type (not 00/ff) | the APID mapping is right |
| dcdc owner != 0 | EE 0 writes are dead. The only route is the ADSP: PmicGlink/UCSI (see `drivers/usb/typec/ucsi/ucsi_glink.c` for the message format) |
| dcdc owner == 0 | build with RUAN_OTG_WRITE 1 (self-powered device, zima cable unplugged) |
| typec 44 has b0 (disabled) or b1 (sink only) | the Type-C role blocks sourcing, not the boost |
| dcdc 53 b1 = 1, typec 0b b0 = 0 with adapter attached | hardware-sourced OTG, but no CC attach seen: a CC/role problem |
| dcdc 40 b0 = 1 already but no VBUS | check the 56 fault cfg and the otg-fail irq; possibly the ADSP turns it off |

Not done: the PmicGlink/UCSI source-role request. It needs the PmicGlinkDxe protocol layout and the ADSP opcode set, and neither has been read yet.
