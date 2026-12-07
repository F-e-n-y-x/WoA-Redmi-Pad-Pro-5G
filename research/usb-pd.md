# USB-PD on ruan without the ADSP: docks, DR_Swap, DisplayPort (2026-12-03)

Follows usb-dock.md (otg=auto, `uefi-daily2.img`). Symptom: a powered dock keeps the tablet's boost off and the dwc3 switches to host,
but no USB device on the dock appears. Docks: Dell K20A001 (WD19 family) and an LG 34WR550K-class USB-C monitor.
Tags: **V** = read in a file/DT/source here, **C** = third-party claim not re-checked, **I** = inference.
No tablet use for this note. One read-only SSH read: under Windows right now `RuanBattStatus` = `usb=0 chg=disabled ibat=-842mA`, nothing plugged in.

## Short answer
1. The dock is the power **source**, so by Type-C default it is also the data **DFP** (host), and the tablet (sink) is UFP. The dock's hub
   sits behind its upstream port and only works once the dock is UFP. Getting there needs a USB-PD **DR_Swap**, and nothing on ruan speaks PD
   outside Android (there the ADSP does). Forcing the dwc3 to host is only one half of the swap; the dock still thinks it is the host.
2. **Yes, PD without the ADSP looks possible.** The PM7250B has its own PD PHY at SID 8 0x1700 (PPID 0x817), the same block upstream Linux
   drives from the AP (`qcom_pmic_typec_pdphy.c`, compatible `qcom,pm7250b-typec` with pm8150b fallback). A small sink policy engine
   (Request 5 V, accept or send DR_Swap) can run in RuanTest before the host switch. After ExitBootServices nothing is needed as long as the
   dock stays quiet; any dock message needing a reply escalates to a Hard Reset, which drops USB. A Windows KMDF that takes over fixes that.
3. **DisplayPort Alt Mode** is a separate, large project (PD VDMs as DFP + combo PHY + DP controller + a Windows display path). USB data
   and charging come first.
4. First image staged: **`out/uefi-pddump.img`**: L0 register dump + L1 capture of what the dock sends. Not booted. Procedure in §5.

## 1. Why the docks fail
- **V (Linux tcpm, ruan kernel `drivers/usb/typec/tcpm/tcpm.c` L540-542, L3782):** on attach as sink, the data role is
  `tcpm_data_role_for_sink()` = DEVICE (UFP) unless the port is DFP-only. As source it is HOST. So without PD, source = DFP, sink = UFP.
- **V (same file L2797-2809):** a data-role change only happens through `PD_CTRL_DR_SWAP`; a port that is not DRD answers Reject /
  Not_Supported. There is no Type-C-only (CC) way to swap data roles.
- **C (USB Type-C spec, "Sourcing Device"):** a device that supplies power but wants to be the UFP (docks, monitors with a hub) starts as
  Source/DFP and must use PD DR_Swap to become UFP. Dell docks and USB-C monitors are such devices.
- **C / I, to be settled by the test:** whether the WD19 and the LG **send** DR_Swap themselves, or wait for the laptop to ask. The pddump
  capture shows PDO1 b25 (Dual-Role Data = swaps allowed) and b26 (USB communications capable); who sends DR_Swap only shows after a
  contract (milestone M1). Either way, nothing swaps without a PD stack on the tablet: the dock never gets an answer, so its hub stays off (I).
- **Cheap V on Android (the user can run it with the dock attached):**
  `cat /sys/class/typec/port0/data_role /sys/class/typec/port0/power_role; ls /sys/class/typec/port0-partner/; dmesg | grep -i ucsi`.
  Expect `[host]` + `[sink]`: Android (ADSP ChargerPD) did a DR_Swap.
- Our side today (V, usb-dock.md): TYPEC 0x1544 = 02 (EN_SNK_ONLY, correct for a dock), boost off with otg=auto, dwc3 forced host,
  no PD, no lane mux from CC orientation.

## 2. PD without the ADSP
### 2a. The hardware (V)
| Fact | Source |
|---|---|
| `qcom,usb-pdphy@1700` "qcom,qpnp-pdphy", reg 0x1700/0x100, 8 irqs (sig-tx, sig-rx, msg-tx, msg-rx, msg-tx-failed, msg-tx-discarded, msg-rx-discarded, fr-swap), `qcom,default-sink-caps` 5 V/3 A, 9 V/3 A, 12 V/2.25 A, **status disabled** | ruan-live.dts L9131-9139 (inside `qcom,pm7250b@2` = SID 8) |
| parrot disables charger, QG and pdphy: "Below peripherals are supported over ADSP Glink" | android_kernel_xiaomi_sm7435-devicetrees `qcom/parrot-pm7250b.dtsi` L338-349 |
| Android stack: `qcom,pmic_glink` channel PMIC_RTR_ADSP_APPS, subsys lpass, PD `msm/adsp/charger_pd`, children battery_charger, **ucsi-glink**, **altmode-glink** | ruan-live.dts L9248-9287 |
| Upstream binding: `pm7250b_typec: typec@1500` compatible `qcom,pm7250b-typec`, `qcom,pm8150b-typec`, reg 0x1500 **and 0x1700**, 16 irqs (Type-C 0x15 + PD PHY 0x17) | linux master `arch/arm64/boot/dts/qcom/pm7250b.dtsi` L53-89 |
| AP-side Type-C on PM7250B **is used upstream**: Fairphone 4 (SM7225) `&pm7250b_typec { vdd-pdphy-supply = <&vreg_l3a>; ... pd-disable; }` with the comment "Disable USB Power Delivery for now, seems to need extra work to support role switching while also letting the battery charge still - without charger driver" | linux master `sm7225-fairphone-fp4.dts` L935-955 |
| AP-side **PD** on PM7250B: not shown upstream (FP4 disables it). The driver is the pm8150b one (same register map by compatible fallback) | upstream `qcom_pmic_typec_pdphy.c` (I for "works on PM7250B") |
| PD PHY register map, identical in downstream `qpnp-pdphy.c` and upstream: MSG_CONFIG 0x40 (b3 DFP, b2 source, b1:0 rev, 1 = PD 2.0), TX_SIZE 0x42 (len-1), TX_CONTROL 0x44 (b0 send msg, b1 send signal, b4:2 SOP type, b6:5 retries), EN_CONTROL 0x46 b0, RX_SIZE 0x48 (len-1), RX_STATUS 0x4A b2:0, RX_ACKNOWLEDGE 0x4B (0 = buffer owned by the PHY; non-zero = message pending), FRAME_FILTER 0x4C (b0 SOP, b1 SOP', b5 hard reset), BIST 0x4E, TX buffer 0x60 (header) / 0x62 (data), RX buffer 0x80 | ruan kernel `drivers/usb/pd/qpnp-pdphy.c` L26-63 (map), L471-565 (`pd_phy_write`) |
| Open order: roles + rev, EN 0, EN 1, filter SOP + hard reset, RX_ACK 0. The hardware sends GoodCRC itself, using the MSG_CONFIG roles ("update data and power role to be used in GoodCRC generation") | qpnp-pdphy.c `pd_phy_open` L351-406 |
| Type-C status/config registers (SNK 06, SM 09/0A, MISC 0B b0 attached b1 orientation, MODE 44, VCONN 46, EXIT_STATE 50 b0 EXIT_SNK_BASED_ON_CC) | upstream `qcom_pmic_typec_port.c` L24-139 |
| During a PD hard reset smb5 sets EXIT_SNK_BASED_ON_CC so the VBUS dip does not detach the sink | ruan kernel `smb5-lib.c` `smblib_set_prop_pd_in_hard_reset` L4781-4797 |
| PD timers: tSenderResponse 24-30 ms, tSinkWaitCap 310-620 ms, tPSTransition 500 ms, tSendSourceCap 100-200 ms, nHardResetCount 2 | ruan kernel `include/linux/usb/pd.h` L456-494 |

### 2b. What is not known yet (the dump answers the first two)
- **APID owner of PPID 0x817.** ctl7 showed EE 0 owns DCDC (apid 498) and TYPEC (apid 502) (STATE item 11, V). PDPHY not read yet. If the
  owner is not EE 0, every PD write is denied and only the ADSP route remains.
- **vdd-pdphy.** Disabled node, no supply on ruan. holi used L3A, its USB HS PHY 3.3 V rail (`holi-usb.dtsi` L94 = `holi-mtp-usbc.dtsi`
  L303, V). On parrot the HS PHY vdda33 is **L25B** (`parrot-usb.dtsi` L86, V), so L25B is the likely PD PHY supply (I). It is on while UEFI
  USB runs (I); if the capture sees CC attach + Rp but no message at all, suspect the supply (or ownership) first.
- **Interrupts.** The DT interrupt cells start with 0x02, but the PMIC is SID 8 (`reg <0x08 0x00>`); the nodes are disabled, so do not trust
  that cell. Under Windows use PPID 0x817 irqs 0-7 through the arbiter's periph_irq, or poll (below).
- **Latched IRQ bits without INT_EN.** Linux clears LATCHED before enabling "so that a spurious interrupt cannot be triggered" (ruan
  `spmi-pmic-arb.c` L659-668, V), which suggests latching works while disabled (I). The dump polls both RX_ACK and LATCHED 0x18.

### 2c. ADSP: who owns the PD PHY
- ADSP dump result (STATE "ADSP dump"): GLINK edges idle, ADSP **not started** by UEFI; SCM 0x0200021A unsupported. So nothing else drives
  the PD PHY in UEFI or Windows today (V for UEFI at dump time; I for Windows, nobody loads it there).
- **Either/or:** an AP-side PD engine and any future ADSP start (battery route B, Wi-Fi E2's qcpil/qcsubsys) would both drive the
  Type-C/PD PHY. Pick one per boot; if the ADSP ever runs, our PD code must stay off (check: TYPEC/PDPHY owner or MSG_CONFIG changing
  under us).

### 2d. Where the PD engine runs, and what happens after ExitBootServices
- **UEFI (RuanTest, before `UsbHostSwitch(TRUE)`):** contract + DR_Swap, then host switch, then Windows. Same raw-SPMI path as the OTG code
  (proven writes). Windows keeps seeing the static host mode it already supports (DSDT PNP0D10).
- **After EBS nobody runs the policy engine.** What that means (PD spec behaviour, C; consequences I):
  - In PE_SNK_Ready with a **fixed** PDO there is **no keep-alive**. Periodic re-requests exist only for PPS (tPPSRequest). A PD 2.0 Ping
    needs only the hardware GoodCRC. So a quiet dock stays in contract.
  - Leave the PHY **enabled** after UEFI: messages still get a GoodCRC. Unanswered VDMs and Get_Sink_Cap just time out on the dock side.
    A re-sent Source_Capabilities (the monitor changes its power budget, for example) gets no Request within tSenderResponse, and the
    source sends a **Hard Reset**. That resets both data roles (dock back to DFP), the hub drops off and USB is gone until reboot. Charging
    continues at Type-C current (I). With the PHY disabled it is worse: no GoodCRC, then Soft_Reset, then Hard Reset on the first message.
  - Negotiate **PD 2.0** (our header rev 1). That removes the PD 3.0-only unsolicited traffic (Alerts, Get_Status, extended messages).
- **Windows KMDF `ruanpd` (milestone M3)** closes the gap:
  - It maps the arbiter channels for PPID 0x815/0x817 (owner channel 0x0C500000 + 0x1000*apid for writes, observer for reads; ruanbatt
    already maps the observer + core, read-only).
  - It polls RX_ACK every 2-5 ms with a high-resolution WDF timer. tReceiverResponse is 15 ms, so 5 ms polling is enough (I); IRQ later.
  - It takes over with a **Soft_Reset**: MessageIDs reset on both sides, the source re-sends caps, we Request again. No VBUS drop, no role
    change, and no need to hand over policy-engine state from UEFI.
  - The same driver can own the OTG boost decision at runtime (usb-dock.md §5 "boost watchdog"): hot-plug of docks/adapters, and with the
    dock attached later, PD + DR_Swap while the dwc3 stays host.
- **Alternative (Qualcomm route):** ADSP + pmic_glink + UCSI (`qcucsi`/UcmUcsiCx) from the SC7280 packs. It needs the full GLINK/qcpil
  stack and the ADSP running in Windows (adsp.md §5 step 3). Much bigger, and it conflicts with the AP-side engine. Keep it as the fallback.

## 3. DisplayPort Alt Mode
What exists in hardware (V, ruan-live.dts):
- `qcom,dp-display` at **0xAE90000** (dp_ahb/aux/link/p0/p1, phy 0x88EA200, combo PHY common `usb3_dp_com` 0x88E8000, pll 0x88EA000),
  `qcom,altmode-dev = <altmode-glink 0>`, `qcom,dp-aux-switch` → `fsa4480@42` on `i2c@988000`. That I2C bus node is `status = "disabled"`
  in the live DT, so it is unclear whether ruan has an FSA4480 at all (I; the panel/Android dmesg would show).

What DP over USB-C needs, in order:
1. **PD as DFP** (after DR_Swap): Discover Identity → Discover SVIDs → Discover Modes (SVID 0xFF01) → Enter Mode → DP Status Update →
   DP Configure (pin assignment C/D/E), then **Attention** VDMs for HPD for as long as the monitor is connected. That is a policy engine
   that keeps running in Windows, so it depends on M3.
2. **Lanes:** QMP USB3/DP combo PHY in DP (4-lane) or DP+USB3 (2+2) mode with the CC orientation; SBU/AUX switch (FSA4480 if present).
3. **DP controller:** AUX channel, DPCD read, link training, DISP_CC link + pixel clocks, a DPU INTF/pingpong/layer mixer feeding it.
4. **Windows:** BasicDisplay only knows the single GOP framebuffer. A second display needs our own display driver: IddCx (user-mode,
   copies frames, CPU cost) on top of a kernel driver that programs DPU + DP, or a real WDDM driver (gpu.md).

Honest estimate (I): a UEFI proof that lights the monitor with a test pattern: **4-8 weeks** after M1. A usable extended desktop in Windows:
**3-6 months**, and it shares most of its work with the GPU/display track (gpu.md). Mirroring from UEFI is no shortcut: GOP has one output
and the DPU cannot rotate 90° (STATE item 22). **First milestone: USB data + charging, no video.**

## 4. Plan
**2026-12-03 23:00: M1-M3 shelved in favour of the ADSP route (adsp-route.md §3): ChargerPD owns the PD PHY; never run pddump PD writes in a boot where the ADSP runs.**
| # | Milestone | Content | Done when |
|---|---|---|---|
| M0 | **pddump** (staged) | L0 dump (owners, Type-C, PD PHY, USBIN, DCDC) + L1 capture of the dock's messages, no Request | log shows owner 0, Source_Capabilities decoded (PDO1 flags, rev), hard-reset pattern |
| M1 | UEFI sink + DR_Swap | RuanTest `UsbPd.c` grows a PD 2.0 sink: on Source_Caps send Request for **PDO1 (5 V)**, op/max current = PDO1 current, b25 USB comm, b24 no suspend; Accept → PS_RDY (tPSTransition 500 ms) = Ready. Then: **DR_Swap received → Accept, MSG_CONFIG b3 = 1**; none within ~500 ms and PDO1 b25 set → **send DR_Swap**; VCONN_Swap → Reject; Get_Sink_Cap → Sink_Caps (5 V 3 A, USB comm, DRD); PR_Swap/other control → Reject; Soft_Reset → Accept + restart; VDMs ignored (PD 2.0); hard reset → EXIT_SNK_BASED_ON_CC around it, wait caps again. Store our MessageID counter, drop RX duplicates (same ID). Then otg=auto (no boost: dock VBUS) + `UsbHostSwitch(TRUE)` + Windows. Logs + panel lines as in pddump. ruan.cfg `pd=off|on` (default off until it passes) | dock keyboard/mouse/Ethernet work in Windows; RuanBattStatus `usb=1` |
| M2 | charge current | ICL to the contract current (USBIN_CURRENT_LIMIT_CFG 0x1370, CMD_ICL_OVERRIDE 0x1342, smb5-reg.h L245/L301; exact sequence from smb5-lib to be read). Higher PDOs (9 V) only after the charger input allow/OV settings (USBIN_ADAPTER_ALLOW_OVERRIDE 0x1344 and friends) are understood: requesting 9 V without them can trip USBIN OV | `ibat` > +1 A on the dock |
| M3 | Windows `ruanpd` KMDF | ACPI node with arbiter core/cnfg/chnls/obs ranges; Soft_Reset takeover; poll 2-5 ms; same policy as M1; runtime OTG boost decision; hot-plug | dock survives a monitor power-budget change / replug in Windows |
| M4 | DP Alt Mode | §3, after M3 and the display track | monitor shows Windows |

Rules carried over: RAM-only `fastboot boot`, private tree `/DATA/tank/ruan-win/uefi-pd`, `RUAN_PD_DUMP` early-exit like the ADSP dump.
Every PD write is a volatile PMIC register (PD PHY, later Type-C EXIT_STATE): a power-off resets them.

## 5. First test image: `out/uefi-pddump.img` (staged, not booted)
- `/DATA/tank/ruan-win/out/uefi-pddump.img`, 2170880 B, sha256 `59e28988a252b5e4de1a54eda0244307e1cee8d09fa9a4eea19829d7c2a9d3bb`.
  Build log `out/pddump-build.log` (exit 0). RuanTest.efi (with 19 `pd:` strings) found byte-for-byte in FVMAIN.Fv.
- Tree: `/DATA/tank/ruan-win/uefi-pd` = rsync of uefi-ruan without .git/Build, `DeviceBuild.py` `GetRequiredSubmodules → []`,
  `RUAN_PD_DUMP 1`. The shared tree and the other out/ images are untouched.
- Code (durable): `windows/uefi/RuanTest/UsbPd.{c,h}`, `UsbPdCore.h` (decode, host test `pdtest.c`: `cc -I. pdtest.c && ./a.out` →
  `pdtest ok`), `windows/uefi/usb-pd.patch` (RuanTest.c hook + INF).
- **Flow:** `acpiview -l` → PMIC bootloader mark (first, so a hang still lands in fastboot) → `UsbInitOnce()` (USB controller + HS PHY rail up early, for the L25B vdd-pdphy guess; same call ServeUsb makes) → `PdDump()` → log sealed → USB log window
  **180 s** → mark + reset → fastboot. No menu, no Windows, no ruan.cfg, no UFS.
- **PdDump:**
  1. L0 (reads only): APID + owner of TYPEC 0x815, PDPHY 0x817, USBIN 0x813, DCDC 0x811; register lines `pd: pc typec/pdphy/usbin/dcdc`
     with the PC cable still attached. If PDPHY is not owned by EE 0: stop here (L0 only).
  2. A boost left on by an earlier boot is switched off (existing `PmicOtgOff`).
  3. Panel: **">>> UNPLUG the PC cable now, then plug in the powered DOCK / monitor (60 s each) <<<"**. Waits for CC detach (TYPEC 0x0B b0).
  4. L1 (**writes, volatile**): opens the PD PHY like `pd_phy_open` as a PD 2.0 sink/UFP (MSG_CONFIG, EN 0→1, filter SOP + hard reset,
     RX_ACK 0). Then it polls without printing until attach + 12 s (max 60 s waiting): CC/VBUS changes, PD PHY latched IRQ bits (cleared after
     reading), and every message (RX_SIZE, RX_STATUS, raw bytes from 0x80). Pending = RX_ACK ≠ 0, or msg-rx latched when the previous pass did not already take a message (those lines say `rx (latch)`). On a received hard reset it re-arms the PHY as upstream does.
  5. `pd: dock …` register lines, PHY restored to the values read before (TX 0, filter, EN, MSG_CONFIG), then all events are printed: raw
     messages, decoded header, the first Source_Capabilities PDO by PDO (PDO1 flags DRP / unconstrained / USB-comm / DRD), VDM headers.
  6. Panel: **">>> UNPLUG the dock, plug the PC cable back in for the log (USB window 180 s) <<<"**.
- **Side effects:** the PHY sends a hardware GoodCRC, so the dock expects a Request that never comes and answers with **Hard Reset** (VBUS
  bounce). Expect a few HARD_RESET events and re-sent caps. Harmless on battery: check `battery-voltage` ≥ 3.8 V first. No Request,
  no DR_Swap, no VCONN, no charger/ICL writes.

### Run (tablet in fastboot on this PC's USB, user at the tablet with the dock powered and its cable at hand)
```
cd "/DATA/tower/Projects/Redmi Pad Pro 5G/windows" && tools/ruan-test.sh /DATA/tank/ruan-win/out/uefi-pddump.img
# when the panel says UNPLUG: swap PC cable -> dock cable, wait ~15 s, swap back when the panel says so (ruan-fetch waits 400 s)
grep '^RuanTest: pd: ' logs/<newest>/log.txt
```
Run it once per dock (WD19, then the LG monitor).

### Reading the result
| Log | Meaning / next step |
|---|---|
| `pd: pdphy ppid 817 apid N owner 0 (ee 0)` | writes allowed → M1 possible from the AP |
| `owner` ≠ 0, "capture skipped" | the PD PHY belongs to another EE: only the ADSP/UCSI route |
| `pc pdphy 04=.. 05=..` not 00/ff | the APID map is right (peripheral type/subtype) |
| `+… typec 0b=..` attached 1, `usbin 10` plugin 1, but **no `rx` line and no latched bits** | PHY dead even with UEFI USB initialised first: vdd-pdphy is another rail, or the open order is wrong; read the rail from Android (`/sys/kernel/debug/regulator`) next |
| `rx … Source_Capabilities … rev 2/3` + PDO lines | PD works from the AP. Note PDO1 **DRD** and **USB-comm**, the max PDO, and the rev |
| `latched 02 HARD_RESET` ~30-60 ms after each caps | expected (no Request sent) |
| `rx … Vendor_Defined` + `VDM svid ff00 … cmd 1` | the dock asks Discover Identity as DFP (Dell docks do this, C); M1 ignores it under PD 2.0 |
| caps arrive but `latched` never shows msg-rx | latching needs INT_EN; RX_ACK polling still works |
| no attach seen in 60 s | cable swap too slow, or the dock does not present Rp while off-PD: re-run, photograph the panel |

## Not checked
- PDPHY APID owner, vdd-pdphy, and whether RX_ACK behaves as the Linux code implies: all read by the dump.
- Whether WD19 / LG send DR_Swap themselves, Dell vendor VDMs, and how the LG behaves without a sink Request (it may cut VBUS).
- PM7250B charger behaviour under a PD contract without ICL changes (M2), and the PD 3.0 collision-avoidance rules if we ever go PD 3.0.
- The PMIC arbiter interrupt path (periph_irq) for a Windows driver; polling is planned first.
- Whether ruan has the FSA4480 at all (its I2C bus is disabled in the live DT).
