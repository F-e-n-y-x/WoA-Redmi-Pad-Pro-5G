# USB-C docks and several devices under Windows (2026-12-03)

User report on `uefi-daily.img`: Windows "doesn't like" any powered dock, and "doesn't like" several USB devices at once.
OneUI on the same tablet handles a powered dock fine: the dock charges the tablet and its USB devices work.
Fix image: `/DATA/tank/ruan-win/out/uefi-daily2.img`. It is uefi-daily plus the change described here; **not booted yet**.

## 1. What uefi-daily does
In host mode, RuanTest runs `UsbHostSwitch(TRUE)`, then `UsbVbusOn()` (UsbPwrCtrl, a no-op backend), then `PmicOtgOn()`.
`PmicOtgOn()` always does these steps on PM7250B SID 8:
- `0x1153` b1 = 0: software control of OTG.
- `0x1140` b0 = 1: OTG boost on.
- Then the dwc3 host switch, and Windows.

Nothing checks what is plugged in. The decision is made once and stays fixed for the whole Windows session.

Register values from the ctl7 photo (`macOS/testing/20261203_063259.jpg`, read-only probe, before any write):

| Reg | Value | Meaning (ruan kernel `smb5-reg.h`) |
|---|---|---|
| DCDC 0x52 | 02 | OTG current limit, raw 2 = **1.5 A** (see 1c) |
| DCDC 0x53 | 22 | b1 = 1: hardware/Type-C would control OTG, until we clear it |
| DCDC 0x56 | 3F | every OTG fault enable is on (b5 USBIN_MID_COMP, b4 USBIN_COLLAPSE, …) |
| TYPEC 0x44 | 02 | TYPE_C_MODE_CFG **EN_SNK_ONLY**: the port shows only Rd and never acts as a Type-C source |
| TYPEC 0x0B | 82 | CC_ATTACHED (b0) = 0 |

### 1a. Powered dock: two sources on VBUS (main cause)
A powered dock is a Type-C **source**: it puts Rp on CC and drives VBUS itself. Our port is sink-only (Rd), which is correct for a dock. The problem is that uefi-daily also turns the boost on, so the tablet pushes 5 V onto the same VBUS. The consequences:
- **Two supplies on one rail.** The dock's 5 V output and the PM7250B boost output are tied together. Which one wins depends on tolerances, and current can flow backwards into either one. Better docks have reverse-current or over-voltage protection and shut their output off. That reads as "the dock browns out / resets".
- **The dock cannot attach properly.** A Type-C source may only turn VBUS on when VBUS is at vSafe0V (Type-C spec, AttachWait.SRC → Attached.SRC). With our boost already holding 5 V, a spec-following dock never reaches Attached.SRC. PD docks then never send Source_Capabilities, and some keep their hub or PD controller in reset.
- **No charging.** With OTG on, the SCHG buck runs in reverse, so the battery drains even though a charger is connected. ruanbatt shows this as `usb=0` (`ruanbatt.c` treats `0x1140` b0 = 1 as on battery).
- **Fault trips.** The OTG fault enables in 0x56 = 3F include USBIN collapse and mid-comparator faults. An external source fighting the boost can trip them, and nothing in Windows turns the boost back on (1c).

### 1b. How Android does it (and what UEFI/Windows cannot do yet)
From the ruan kernel `arch/arm64/configs/vendor/parrot_GKI.config` (SM7435 = parrot):
- `CONFIG_QTI_PMIC_GLINK=m`, `CONFIG_UCSI_QTI_GLINK=m`, `CONFIG_QTI_BATTERY_CHARGER=m`, `CONFIG_QTI_ALTMODE_GLINK=m`.
- `gki_defconfig` has `CONFIG_TYPEC_UCSI=y`.
- The DT has `qcom,pmic_glink` with `qcom,ucsi-glink`, and the smb5 node is disabled (usb-otg-pmic.md).

So under Android, **Type-C, USB-PD and OTG all run inside the ADSP firmware** (ChargerPD, closed source). It uses the PM7250B Type-C block and the PD PHY. Linux only talks UCSI to it over glink.

How the roles get set:
- The ADSP attaches as **sink** to the dock's Rp, negotiates a PD contract (fast charging through the dock), and keeps the boost off.
- The data role is decided separately. A dock's USB hub sits behind its upstream port, so the dock wants to be the **UFP**. A source defaults to DFP, so the two sides do a **PD DR_Swap**: the dock asks for it, or the phone does. The ADSP's PD policy engine handles this.
- The ADSP then reports a UCSI connector change. `drivers/usb/typec/ucsi/ucsi.c` `ucsi_partner_change()` (L618-651) maps partner type UFP → `USB_ROLE_HOST` → `usb_role_switch_set_role()` → dwc3-msm switches to host.
- Linux can also request the swap itself: `ucsi_dr_swap()` (`UCSI_SET_UOR`, L987-1012).
- The ADSP also sets the SS lane mux from the CC orientation (altmode glink).

The result on Android is power sink plus data host (DFP): the dock charges the tablet and its devices enumerate. Nothing in UEFI or Windows does any of this today:
- UEFI has no PD stack. UsbPwrCtrl is a no-op backend (usb-vbus.md), and the PmicGlink protocol layout has not been reverse-engineered.
- Windows has no UCSI device (`USBC000`/PNP0CA0) in our DSDT and no pmic_glink client.

What still works without PD:
- The Type-C block in sink-only mode still sees Rp. The dock still drives 5 V once its own CC state machine attaches. Dock firmware usually does that without PD, but not always (see section 4).
- A dock's hub upstream port is always a USB device, whatever the CC roles say. So dwc3 in forced host mode should enumerate it as long as VBUS comes from the dock and we do not fight it.
- That is the fix below.

### 1c. Several devices
- **Current limit.** `DCDC_OTG_CURRENT_LIMIT_CFG` 0x1152 = 02.
  - PM7250B uses `smb5_pm8150b_params` (qpnp-smb5.c L319-321): otg_cl min 500 mA, step 500 mA, max 3 A (L147-152).
  - `smblib_set_charge_param` writes raw = (uA − 500000) / 500000 into the whole register, with no `set_proc`.
  - So 02 = **1.5 A** (7.5 W) and the maximum is raw 5 = 3 A.
  - Linux's default without a DT value is 3 A (`qcom,otg-cl-ua`, qpnp-smb5.c L667-672). On ruan the ADSP firmware chose 1.5 A, and RuanTest never set it.
  - 1.5 A is not a low default. A keyboard, mouse, USB Ethernet and a hub together draw well under 1 A in steady state.
- **More likely: inrush and the latched fault.** 0x56 = 3F enables every OTG fault. Several devices powering up together, a bus-powered hub's bulk capacitors, or a device plugged in hot can trip an over-current or hiccup event. **Nothing in Windows turns the boost back on**: there is no PMIC/charger driver for it. Every device then drops at once and stays gone until reboot.
  - This is a **hypothesis**. The new image dumps DCDC 0x10 (interrupt RT status) after the soft start, and in Windows dark device LEDs show that VBUS is gone. RuanBattStatus cannot tell the two cases apart (`usb=0` both with the boost on and with it tripped).
- Other candidates, not checked:
  - USB2 PHY suspend / LPM behaviour with hubs (GUSB2PHYCFG SUSPHY = 0 is what we have).
  - Lane orientation for USB3 hubs. We never program the QMP lane mux from CC_ORIENTATION, so a flipped USB3 hub may fall back to its USB2 half.
  - A weak OTG adapter or hub.

## 2. Fix (RuanTest, `uefi/usb-dock.patch`, in the shared tree since 2026-12-03 18:41)
New ruan.cfg key `otg=auto|on|off`, default **auto**. `PmicOtgOn(Mode)` runs **before** UsbVbusOn/SetVbusSourceEn:
1. It always dumps three lines (observer reads only):
   - `dcdc`: 0b, 10, 40, 52, 53, 56
   - `typec`: 06, 08, 09, 0b, 44
   - `usbin` (new, PPID 0x813): 07 APSD status, 08 APSD result, 10 RT status
2. `otg=off`: it prints `otg=off, boost not touched` and stops there, with no writes.
3. `otg=auto`:
   - If 0x1140 b0 is already 1 (left on by an earlier boot), it clears it and waits 300 ms, so our own VBUS is not mistaken for a dock.
   - It then reads TYPEC `0x1506` (SNK_STATUS b6:0, the detected source: Rp level or DAM) and USBIN `0x1310` b4 (USBIN_PLUGIN = VBUS present). The same bit is used by `ruanbatt.c`.
   - **Either one set** → `EXTERNAL source … boost OFF`. Nothing is written and charging is left to the charger. The dwc3 still switches to host.
   - Both clear → `no source on the port … boost ON`.
   - Both unreadable → boost OFF, with a hint that `otg=on` forces it.
4. Boost on (`auto` with no source, or `on`):
   - If 0x1152 is below raw 2, it is raised to 02 (1.5 A) and logged. Nothing goes above 1.5 A without a measurement.
   - Then the old two writes (0x1153 &~2, 0x1140 |1), then the 50 ms read-back dump, now including DCDC 0x10.
   - SetVbusSourceEn (no-op) runs only in this case, so its order relative to the PMIC write changed. It never had an effect.
5. `otg=on` is the uefi-daily behaviour. The one difference is the order: SetVbusSourceEn now runs after the boost write.
6. New: `UsbHostSwitch(FALSE)` turns the boost off (`boost off (device mode)`) when the menu goes back to device mode for the PC log window. Before, the tablet kept sourcing 5 V into the PC's VBUS.

Host test: `windows/uefi/RuanTest/cfgtest.c` has otg asserts; `cc -I. cfgtest.c && ./a.out` → `cfgtest ok`.

## 3. Build
`/DATA/tank/ruan-win/out/uefi-daily2.img` details:
- 2166784 B, sha256 `b764a9dbdb3f1b0e3f58348d3ca5524a5548156ab932e3c90907840cbd07311c`, log `out/daily-dock-build.log`.
- Same recipe as uefi-daily: fdf ACPITABLE → `AcpiTablesTOUCH.inf` for the build, then set back to `AcpiTablesPE.inf`. The dsc is unchanged.
- DSDT_TOUCH.aml (TCH0+BAT0+BTN0+BKL0, SE4) and the new RuanTest.efi were both found byte-for-byte in FVMAIN.Fv. The new strings are in RuanTest.efi.
- `uefi-daily.img` is unchanged (`c5b90bca…`).
- The originals of the 4 touched files are in `/DATA/tank/ruan-win/out/usbdock-orig/`.
- **Every later build from the shared tree includes this change** (default auto). `otg=on` brings back the old behaviour.

## 4. Test procedure (the user runs it)
Before each run, read the `usb otg:` lines on the panel with the camera. The host switch holds the panel about 6 s. Then check in Windows.

| # | Setup (plugged in **before** choosing the menu entry) | Panel should show | Windows should show |
|---|---|---|---|
| A | OTG adapter + mouse, no dock, no charger | `otg=auto: no source on the port (typec 06=00 usbin 10=..)`, `boost write rc=0`, dcdc `40=01` | mouse works (as uefi-daily); RuanBattStatus `usb=0` |
| B | Powered dock (charger connected to the dock), keyboard/mouse/Ethernet on the dock | `otg=auto: EXTERNAL source (typec 06=xx usbin 10=yy)`, yy with b4 set (0x10, 0x30, 0x50, 0x90…) or 06 non-zero, **no** boost write line | devices work **and** RuanBattStatus `usb=1 chg=fullon/taper`, `ibat` negative (charging) |
| C | Unpowered hub with 3 devices (keyboard, mouse, USB Ethernet) on the OTG adapter | as in A; the dump after the write shows `10=` (DCDC RT status) | all 3 enumerate. If they all vanish together later, look at the device LEDs: all dark = VBUS gone, the boost tripped (hypothesis 1c); lit = VBUS fine, an enumeration/PHY problem. (RuanBattStatus shows `usb=0` either way.) |

RuanBattStatus is at `HKLM\SYSTEM\CurrentControlSet\Enum\ACPI\RUAN0002\0\Device Parameters` (over SSH: `reg query …`).

How to read case B:
- **Charges, but no USB devices.** The dock wants a PD DR_Swap, or keeps its hub off without a PD contract. That is the data-role gap (section 5), not a VBUS fight. Note the typec 06/0b values and the dock model.
- **Nothing works and it does not charge.** Check `usbin 10` b4. If it is 0 while the dock has power, the dock never turned VBUS on toward a non-PD sink. Some docks only power the port after a PD contract.
- **USB2 devices work, USB3 ones do not (or the reverse after flipping the plug).** That is the lane orientation (1c); note typec 0b b1.
- To get the old behaviour for comparison, put `otg=on` in `\ruan\ruan.cfg`.

**Hot-plug is not handled by UEFI** (ruanbatt 1.0.0.5 does it in Windows, §6). The UEFI decision is made once at the host switch:
- If the dock is unplugged in Windows, VBUS is gone and the devices drop.
- If a charger is plugged into a dock while booted with the boost on, the two-source fight from 1a happens again.
- So plug the dock and its power in before choosing the menu entry.

## 5. Remaining gap vs Android
- **USB-PD**: no contract, so there is no fast charging through the dock. Charging stays at whatever the ADSP firmware and Rp allow (≤ 5 V; APSD/ICL in ruanbatt `apsd=`/`icl=`).
- **Data-role swap**: there is no DR_Swap. Docks that insist on PD before they enable their hub will not work.
- **Runtime behaviour**: handled in Windows since ruanbatt 1.0.0.5 (§6): boost off within 1 s when Rp appears, on again when the port is empty.
- **USB3 lane orientation**: the lane mux is not set from CC orientation.
- **Fix path**: ADSP pmic_glink/UCSI (`ucsi_glink.c` message format) from a Windows driver, with a UCSI device in the DSDT, the way Qualcomm's own Windows BSPs do it (UcmUcsiCx + pmic_glink client). The interim boost watchdog is §6.

## 6. Runtime boost control in Windows (ruanbatt 1.0.0.5, built 2026-12-03, not on device)
Why: with the PC cable in at the menu, `otg=auto` leaves the boost off and an OTG adapter plugged later gets no power; dock ↔ adapter needed a reboot.
- **Writes** (the only PMIC writes in ruanbatt): DCDC 0x40 b0 (read-modify-write), 0x53 b1 clear, 0x52 raised to 02 only if below. `OtgWrite()` refuses any other register or bit change, reads back after every write. One 4 KiB page mapped: the write channel of the DCDC APID (0x0C500000 + 0x1000·apid), only if cnfg 0x0C42D000 + 4·apid says EE 0 owns it (ctl7: apid 498, owner 0). Not in BAT0 `_CRS` (no UEFI rebuild); mapped like ruanbuttons' ranges. dwc3 and the Type-C mode (0x1544) are never touched, so host mode stays as UEFI left it.
- **Policy** (`drivers/ruanbatt/otg.h`, host test `test/otg_test.c`), 1 s passive timer, same SPMI lock as the battery:
  - Boost on + Rp in TYPEC 0x06 → off at once, in every mode (never two sources).
  - USBIN b4 is trusted only with the boost off; while boosting it sees our own 5 V (that is why UEFI auto switches the boost off before reading it). So a source with no Rp (broken A-to-C cable) is not seen while boosting.
  - Auto (`Services\ruanbatt\Parameters\OtgAuto`, default 1): boost on after 2 ticks with no Rp and no USBIN. **The task's "Rd on CC" trigger cannot be read**: TYPE_C_MODE_CFG = 02 (sink only), Rd-Rd never attaches (ctl7: 0x0B = 82 with the adapter in), so this is the UEFI auto rule (boost whenever nothing supplies the port; a few mA idle cost).
  - Fault (DCDC 0x10 b0 otg-fail, b1 oc-disable-sw, b2 oc-hiccup) or the boost dropping by itself → off, 2 s, re-check the port with the boost off, on; 3 retries, then give up until a source is seen with the boost off or the user switches. 30 s fault-free resets the count. Rp-offs count too, so Rp that shows only while boosting cannot flap the port.
  - Manual on/off (SET 0/1) ends auto (OtgAuto=0). Manual on is refused (STATUS_DEVICE_BUSY) with Rp or USBIN present; a manual on is fault-supervised. OtgAuto=0 at load keeps the boot state untouched: only the Rp safety-off can write.
  - **Auto overrides ruan.cfg** while Windows runs: `otg=off` and `usb=device` (PC link) boots get the boost too when the port is empty.
- **IOCTL** `\\.\RuanUsbPower` (symbolic link to the BAT0 FDO, handled before battc and completed inline): GET 0x80022000, SET 0x80022004 (in ULONG 0 off / 1 on / 2 auto); both return the 108-byte RUAN_USBPWR (ruanbatt.c). Admin only: per-call `SeAccessCheck` against SY+BA, so the battery FDO keeps its default security.
- **Status**: RuanBattStatus gains `| otg=on|off|nowrite mode= rp= usbin= cc=att/ori fault= retry= regs=… n= last="…"`, rewritten on every decision; DbgView `ruanbatt: otg: …`.
- **App** (Ruan Fixes 1.1.0): USB & boot page "USB power now" (Power USB devices toggle, Automatic toggle, status line refreshed every 1 s only while the page is open); tray flyout USB power toggle. Switching off asks first (it drops USB Ethernet, so SSH/RDP).

### Live install (tablet running 1.0.0.3/1.0.0.4; never restart a running ruanbatt)
```sh
K=/DATA/tank/ruan-win/ssh/ruan_ed25519; T=ruan@192.168.10.102; D=windows/drivers/ruanbatt/out
scp -i $K $D/ruanbatt.sys $D/ruanbatt.inf $D/ruanbatt.cat $T:C:/ProgramData/ruan/drivers/ruanbatt/
ssh -i $K $T "sc query ruanbatt"     # RUNNING -> step 1; already STOPPED (Code 32) -> step 3 without the reboot
# 1. auto off for the first boot (SSH rides on OTG-powered USB Ethernet), disable, stage only
ssh -i $K $T "reg add HKLM\SYSTEM\CurrentControlSet\Services\ruanbatt\Parameters /v OtgAuto /t REG_DWORD /d 0 /f && reg add HKLM\SYSTEM\CurrentControlSet\Services\ruanbatt /v Start /t REG_DWORD /d 4 /f && pnputil /add-driver C:\ProgramData\ruan\drivers\ruanbatt\ruanbatt.inf"
# 2. reboot; pick the USB host entry with the OTG adapter + Ethernet in
ssh -i $K $T "shutdown /r /t 5"
# 3. after boot: must say STOPPED, then enable + install (binds 1.0.0.5 to a device that is not running)
ssh -i $K $T "sc query ruanbatt"
ssh -i $K $T "reg add HKLM\SYSTEM\CurrentControlSet\Services\ruanbatt /v Start /t REG_DWORD /d 3 /f && pnputil /add-driver C:\ProgramData\ruan\drivers\ruanbatt\ruanbatt.inf /install > C:\ProgramData\ruan\ruanbatt-1005.log 2>&1"   # log survives an SSH drop
# 4. check: RUNNING, 1.0.0.5, otg= fields (mode=manual, last="load: manual (OtgAuto=0), boot state kept"; otg=nowrite = no EE 0 ownership)
ssh -i $K $T "sc query ruanbatt & reg query \"HKLM\SYSTEM\CurrentControlSet\Enum\ACPI\RUAN0002\0\Device Parameters\" /v RuanBattStatus"
```
**Gate before Automatic** (checks the two inputs never read while boosting): adapter + Ethernet in, RuanBattStatus must show `otg=on rp=0 fault=0`. `fault≠0` at idle = wrong fault mask, `rp=1` while boosting = Rp unusable: then leave auto off and report. Only after the gate: swap the app (app/RuanControl/README.md "Update a running tablet") and, at the tablet, turn **Automatic** on in USB & boot (writes OtgAuto=1; check `reg query HKLM\SYSTEM\CurrentControlSet\Services\ruanbatt\Parameters`). The rebuilt pe-INSTALLPRO ships OtgAuto default 1: don't reinstall with it before the gate passed. Recovery if the safety-off ever cuts the boost wrongly: local admin cmd `reg add …\Services\ruanbatt /v Start /t REG_DWORD /d 4 /f`, reboot (UEFI boost stays).

## Not checked
- Protocol route instead of raw SPMI: UsbPwrCtrl SetVbusSourceEn is a confirmed no-op here (ctl3: detect 0, srcok 0). The ChargerEx and PmicGlink vtables were not reverse-engineered. Raw SPMI was kept because it is the path proven on hardware (ctl8).
- Bit names of DCDC 0x10 (DCDC interrupt RT status) on PM7250B. Only the raw value is logged.
- Whether ADSP firmware rewrites 0x1152/0x1153/0x1140 after ExitBootServices.
- The sink-only TYPE_C_MODE_CFG (0x44 = 02) was left as is. Source mode (Rp for OTG adapters) would need DRP or EN_SRC_ONLY, and the ADSP may own that decision.
