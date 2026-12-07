# What Qualcomm's PEP does for WPSS, and what ruan loses without it (2026-12-04, static RE, no device)

Tags: **V** = read in a binary or file here (offset given), **C** = consistent across sources or the project logs, **I** = inferred.
Inputs:
- lisa `qcpep7280.sys` (SOC/PowerManagement, 2,741,448 B). VA = file − 0x400 + 0x140001000 for `.text`.
- `RWPS.bin` (1021 B, `/DATA/tank/ruan-win/wifi/e2/qcsubsys_ext_wpss7280/`).
- lisa DSDT (`Silicium-ACPI/.../lisa/Decompiled/DSDT.dsl`).
- ruan stock `RpmhDxe.efi`, `ICBDxe.efi`, `NpaDxe.efi`, `PIL*Dxe.efi` (`macOS/host-work/uefi-ruan/Binaries/ruan/QcomPkg/Drivers/`).

Tools: llvm-objdump and a 15-line Python AeoB parser (in /tmp, not kept; the format is given in §1). Nothing was downloaded.
The kodiak_iot (QCM6490) tree in `prior-art-src` has only the INFs (same layout, `Resources\BinaryPath` = RWPS.bin) and no RWPS.bin.

## TL;DR
- **The PEP's whole WPSS job is one F-state table** (RWPS.bin, §1).
  - F0: cx 384, mx 384, xo 128, plus two token bus votes (WLAN_Q6→EBI1 and WLAN_Q6→CLK_CTL, ab = ib = 1).
  - **F1: every one of them set to 0.** D0/D3 carry no resources. **V**
- So Qualcomm drops every apps-side WPSS vote whenever qcsubsys idles the component. The WPSS keeps running on its own RSC/DRV
  votes. This is the same design as Linux PAS dropping its proxy cx/mx votes at handover. **I**
- **Losing the UEFI's cx/mx vote is therefore not a plausible cause of the 60-90 s hard reset.** Even with the PEP, Windows runs WPSS
  without those votes after REQUEST_F1. **I**, strong.
- **Without a PEP, nothing on Windows retracts the UEFI's votes.**
  - No driver in the lisa chain except qcpep sends AOSS QMP `load_state` (V). No ruan driver or ACPI table touches RSC 0x17A00000 or
    AOSS 0x0C300000 (V, grep of `windows/`).
  - RpmhDxe's ExitBootServices handler only clears each TCS's CONTROL and CMD_ENABLE registers. It issues no vote (V, §3).
  - ICBDxe, NpaDxe, ClockDxe, PILDxe and PILProxyDxe register no ExitBootServices event (V).
  - ruan's ACPI has no `_LPI`, so the APSS only does WFI and the RSC never fires a sleep set (I).
  - The UEFI's active-only (AMC) votes on DRV2 therefore stand for the whole Windows session (I).
- **PoFx without a PEP:**
  - F1 requests complete immediately. qcsubsys's idle callbacks only complete them (wifi-port §20, V).
  - QWLN has `_S0W 3` but no `_PSx`, and its `_PRR WRST` is empty, so D3 runs no ACPI code (V, DSDT_WIFI.asl).
  - So F1 and D3 have **zero hardware effect** on ruan. qcsubsys and qcwlan get no WPSS-vote action from Windows power management.
- **Minimal "keep alive" actions:**
  - The vote side is already as alive as it can get. `IdleInWorkingState` does nothing for QCOM0AE2: qcsubsys drives PoFx itself and
    has no WDF S0-idle (§20).
  - A "pep-lite" driver is not needed for votes. It would only matter if qcsubsys needed the PEP interface for something else; it does
    not after the §14 patch.
  - Optional extras, to close the gap to F0: add xo.lvl and the two ICB paths in the UEFI (§5).
- **Look elsewhere for the reset.** The STATE.md 20:36 boot had the same UEFI votes and EBS. It survived for minutes and ran scripts
  and a restart, with qcsubsys failing WPSS early (C).
  - The vote/EBS state is identical in surviving and resetting boots. The difference is what qcsubsys does after ENUMERATE
    (§20: RPE/PDR notification, REQUEST_F1, IDLE), or a WPSS-side fatal (I).
  - Next data: the PMIC PON/reset reason and the AOP/TZ reset reason on the following UEFI boot.

## 1. RWPS.bin = "AeoB" encoded ACPI package (V, whole file decoded)
Format:
- Header: `0x00` "AeoB", `0x04` u32 total size 0x3FD, `0x08` u32 1. The root node starts at 0x0C.
- Node: u16 type, u16 payload length, then the payload, unaligned.
  - type 0 = integer (len 8, u64 LE);
  - type 1 = NUL-terminated string;
  - type 3 = package (payload = child nodes).

It is the same `DEVICE`/`COMPONENT`/`FSTATE`/`DSTATE` grammar as the PEP's ACPI `_DSM` config. qcpep has the matching tags
"qpepAeoBAeiC_DSM" and "qpeHAeoB" (V, strings). qcsubsys pushes the file through interface {A0E1DD36-…} (§14) so the PEP can
load it as if it came from ACPI (I).
```
DEVICE "\_SB.WPSS"
  COMPONENT 0
    FSTATE 0                                          (package @0x46)
      NPARESOURCE {1, "/arc/client/rail_cx", 0x180}   value @0xA2
      NPARESOURCE {1, "/arc/client/rail_mx", 0x180}   value @0xEA
      NPARESOURCE {1, "/arc/client/rail_xo", 0x80}    value @0x132
      BUSARB {3, "ICBID_MASTER_WLAN_Q6", "ICBID_SLAVE_EBI1",    1, 1}
      BUSARB {3, "ICBID_MASTER_WLAN_Q6", "ICBID_SLAVE_CLK_CTL", 1, 1}
    FSTATE 1                                          (package @0x20A)
      same five resources, all values 0
  DSTATE 0   (no resources)
  DSTATE 3   (no resources)
```
Reading the values:
- 0x180 = 384 = RPMh vlvl TURBO. 0x80 = 128, the xo "on" vlvl. The PEP maps vlvl→hlvl through the cmd-db aux table, as our
  `qcom_rpmh_level_index` does (I).
- The leading 1 in NPARESOURCE is the NPA client type (I: required).
- In BUSARB, 3 is the request type (I: ab/ib pair) and 1, 1 = ab, ib. That is a token bandwidth that only keeps the NoC/DDR path
  powered (I).
- `qxm_wlan_q6` is the PEP's internal node name for the master (V, .rdata 0x1401B2118). `ICBID_MASTER_WLAN_Q6` is at .data
  0x1401B8744 (V).

## 2. lisa ACPI PEP entries for WPSS and QWLN (V, DSDT.dsl)
- `PEP0._DSM` "SUBI" (l. 2900-2945): the subsystem list `{"adsp",1,2}`, `{"slpi",0,3}`, `{"cdsp",1,4}`, `{"modem",1,5}`, `{"spss",0,6}`,
  `{"wpss",1,7}`.
  - Functions 2..7 return each subsystem's `_STA` (WPSS = function 7, l. 3038).
  - The PEP uses this for subsystem sleep accounting (qcpep strings "SubSystemStatsReadFailure", "SocSubsystemAccountingResetError";
    I).
- `PEP0.EWMD` → `WBRC` (l. 12975-13170), for the **QWLN** child:
  - COMPONENT 0 has only FSTATE 0 (no resources).
  - DSTATE 0: `/arc/client/rail_xo` 0x80, plus three PMICVREGVOTE entries, each {type 2, µV, enable 1, mode 6, 0}:
    - `PPP_RESOURCE_ID_SMPS1_B`: 1.872 V (0x1C9080);
    - `SMPS7_B`: 0.952 V (0x0E86C0);
    - `SMPS8_B`: 1.256 V (0x132A40).
  - DSTATE 2 and DSTATE 3: xo 0, all three SMPS at 0 V, enable 0, mode 5.
  - `ABANDON_DSTATE 2`.
- These are Kodiak PM7325 rails. ruan's UEFI votes its own WCN set through RPMh VRM (`smpb7` 880 mV, `smpe8` 1872, `smpb8` 1256,
  `smpb9` 2200, `ldob22` 1800, mode 7/HPM). The lisa entries are not portable 1:1, and the PEP's mode-6 D0 set is not something ruan
  lacks.

## 3. What the PEP itself sends, and what survives without it
- **AOSS QMP** (V): qcpep is a QMP client ("/init/qmp_client", `xport_qmp` 7280). Its format strings sit at .text 0x140197998 onwards:
  - `{class: ddr, perfmode: %s}`, then `lpm_mon`;
  - the name table adsp/slpi/cdsp/spss/modem/**wpss** (wpss @0x140197A38);
  - `{class: image, res: load_state, name: %s, val: %s}` @0x140197A40;
  - `{class: image, res: pwr_state, …}` and `{class: ddr, res: fixed|capped …}`.
  - 0x14017B920 (called from 0x140003CAC and INIT 0x14020B924) walks a 6-entry table (BSS 0x1402024E0, 30 B per entry, val at +0x14)
    and sends `load_state` per entry through 0x14017B6B0.
  - 0x14017C250 (caller 0x14000E3D8) maps internal subsystem ids 1/2/3/4/5/8 to entries 0/1/5/2/3/4 (entry names assumed to follow the string order adsp/slpi/cdsp/spss/modem/wpss, so id 3 = wpss: I) and copies "on" into the entry's
    val (memcpy of 3 B from 0x140197988).
  - No writer of "off" into that table was found (the only other "on"/"off" selector, 0x14017A8E8, formats the DDR perfmode message).
  - What triggers 0x14017C250 is **I** (not traced; likely the subsystem-up notification).
  - `grep -rl load_state` over all of lisa-src hits only qcpep7280 (V).
  - So under Windows without the PEP, nobody sends `load_state wpss off`. Our UEFI's `load_state wpss on` stays in the AOP (I).
- **RPMh at ExitBootServices** (V, RpmhDxe.efi):
  - Entry: `CreateEventEx(EVT_NOTIFY_SIGNAL, TPL_CALLBACK, 0x14A8, NULL, &gEfiEventExitBootServicesGuid @0xE028, …)` at 0x1520-0x1558
    (gBS+0x170).
  - The notify 0x14A8 calls `UninstallMultipleProtocolInterfaces` (gBS+0x150, RPMh protocol {e1d0b573-f29f-495d-9352-ca0dd42a0a74})
    and tail-calls 0x3C30.
  - 0x3C30 loops over the DRVs (0x30 B each) and their TCSs, calling only:
    - 0x8054: `str wzr` to DRV base + 0xD14 + tcs×0x2A0 (TCS CONTROL; +0x20D14 for the other DRV layout);
    - 0x8134: the same at +0xD1C (TCS CMD_ENABLE).
  - So EBS idles and erases the TCS slots but sends no request. The `rpmh_enter_sleep` path (string user 0x33B4) is not reached from
    0x3C30.
  - RPMh keeps each DRV's last active vote per resource until that DRV writes the address again, so the votes from
    `WifiWpss.c` RpmhSend (DRV2 TCS1/TCS2 AMC) survive EBS (I).
- **Other DXEs:** ICBDxe, NpaDxe, ClockDxe, PILDxe and PILProxyDxe do not contain the ExitBootServices, BeforeExitBootServices or
  ReadyToBoot event GUIDs (V). PILProxyDxe's `proxy_unvote` and `IcbUnvote` act only for procs with a ProxyGuid; WPSS has none
  (wifi-port §12).
- **Windows side:**
  - Without the PEP no driver owns DRV2. No `_LPI` means the APSS never enters the RSC solver/sleep, and the sleep/wake TCSs are empty
    anyway after EBS (I).
  - Our sources reference 0x17A00000 or 0x0C300000 only in `uefi/RuanTest/WifiWpss.c` (V, grep).
  - Caveat (I): Gunyah or TZ could still own a DRV write path. Neither is known to touch DRV2.

## 4. PoFx with no PEP for QCOM0AE2 / QWLN
- qcsubsys imports PoFxRegisterDevice, PoFxActivateComponent, PoFxIdleComponent, PoFxCompleteIdleState/Condition and
  PoFxCompleteDevicePowerNotRequired (V).
  - It also registers a power-setting callback for **GUID_CONSOLE_DISPLAY_STATE** (V, GUID bytes in the binary). qcwlan does the same,
    plus GUID_ACDC_POWER_SOURCE.
  - Display off therefore reaches both drivers (what they do there is I).
  - Keep the display timeout at "never" during Wi-Fi tests, as sleep-pep.md §4 already recommends, so this path stays out of the
    picture.
- With no PEP registered for the device, PoFx accepts F1 and the device-power-not-required notification at once. The only actions are
  the driver's own callbacks, which §20 shows are pass-through (V there).
- **With the PEP, F1 = drop cx/mx/xo/ICB. Without it, F1 = nothing.** The no-PEP case keeps WPSS's apps-side resources *higher* than
  the vendor design (I).
- `IdleInWorkingState` (`Device Parameters\WDF`) affects only WDF's own S0-idle. That exists only on SSDD QCOM0A20 (§20), so it is
  useless for QCOM0AE2 (V/I).
  - The only real "pin F0" lever would be a qcsubsys patch: NOP the PoFxIdleComponent call in REQUEST_F1 0x1400CCEB0.
  - That is worth doing only as a test of "REQUEST_F1 triggers it". Since F1 has no hardware effect without a PEP, expect no change (I).

## 5. If we still want the UEFI to mirror the PEP's F0 set (belt and braces, not the fix)
In `WifiWpss.c` step 2a (same RpmhSend helper, DRV2, AMC):
- **xo:** `qcom_cmd_db_find("xo.lvl")` → `qcom_rpmh_level_index(&Xo, 128, &idx)` → write idx to `Xo.address`. It is not voted today.
  - Other HLOS clients probably already keep XO on (I), so the effect is likely nil.
- **ICB:** WLAN_Q6→EBI1 and WLAN_Q6→CLK_CTL with ab = ib = 1.
  - On RPMh these become BCM votes; the BCM names for parrot are **not known here**. Look them up in cmd-db (BCM entries, `MC0`/`SH0`
    for DDR and `CN0` for config NoC by Linux convention, I) and the parrot interconnect driver before voting.
  - The minimum BCM value that keeps a node on is 1 with the commit bit (I).
  - UEFI's own BCM votes for DDR/CNOC also persist (ICBDxe has no EBS hook, V), so this is likely redundant.
- No AOSS change is needed: `load_state wpss on` stays.
- A KMDF "pep-lite" is not needed for any of this. The votes are fire-and-forget and nothing on Windows undoes them.

## 6. What to measure instead (I)
- On the next UEFI boot after a reset, read and log:
  - the PMIC PON reason and warm-reset reason (PON_REASON / WARM_RESET_REASON on PMK8350-class `pon_hlos`; register addresses from
    the ruan DT);
  - IMEM restart reason and download-mode cookie, if readable.
- Readings:
  - Watchdog bite or bark points at an apps-side hang, for example an unclocked/XPU access by qcglink/qcsubsys after RPE/PDR.
  - PS_HOLD / TZ points at a secure-side fault.
  - An AOP-initiated reset points at power.
- Pair the readings with §20's park test (`DisableTimeoutForWaitStates=1`).

Not done: the SC7180 (qcpep7180) / SDM850 PEP comparison and the a52s GitHub tree (no download).
