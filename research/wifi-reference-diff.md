# Wi-Fi reference diff: ruan (Windows) vs Android DT, lisa/a52s, mainline ath11k, Renegade (2026-12-04, static only)

Static comparison only. No tablet access, no builds, no commits. Tags: **V** = read in the cited file, **I** = inferred.
Goal: list every place our WCN6750/WPSS setup differs from a working reference, so the next tests target the real gaps.

**Premise (V, PN/uefi-wpss-prior-art.md:27, Device-Binaries uefipil.cfg):** on lisa, a52s, kodiak and garnet (SM7435), UEFI does
not start WPSS. Windows loads it through qcpil/TZ, and PEP executes RWPS.bin for the cx/mx/xo rail and ICB bus votes. Our path is
different: UEFI starts WPSS, Windows attaches, and there is no PEP and no TrEE/PIL_TZ. No SC7280-family device runs Wi-Fi this
way. Every row marked "deliberate" below follows from that choice.

Path legend:
- L = `macOS/docs/hardware/private/ruan-live.dts`. Live merged DT from the tablet, model "Parrot QRD, RUAN based on SM7435", DTBO included.
- B7 = `macOS/handover-2026-11-27-claude/research/dtb/base7.dts`.
- DSDT = `windows/acpi/netrani/DSDT_WIFI.asl`.
- WW = `windows/uefi/RuanTest/WifiWpss.c`.
- E2 = `/DATA/tank/ruan-win/wifi/e2/<pkg>/<inf>`. The INFs are UTF-16; line numbers are after `iconv -f utf-16 -t utf-8`.
- LD = `/DATA/tank/ruan-win/wifi/acpi-ref/lisa-DSDT.dsl`.
- LS = `/DATA/tank/ruan-win/wifi/lisa-src/components/QC7325/Device/lisa/DEVICE.SOC_QC7325.LISA/Extensions/...` (lisa INFs).
- AD = `/DATA/tank/ruan-win/wifi/prior-art-src/a52s-smmu-pil` and `a52sxq-DSDT.dsl`.
- PN = `/DATA/tank/ruan-win/wifi/prior-art-notes`.
- K = torvalds/linux master `arch/arm64/boot/dts/qcom/kodiak.dtsi` (formerly sc7280.dtsi).
- AH = `drivers/net/wireless/ath/ath11k/`. PAS = `drivers/remoteproc/qcom_q6v5_pas.c`.

## 1. Item table

| # | Item | ruan Android/DT truth | lisa / a52s Windows value | Our value | Match? | Evidence |
|---|---|---|---|---|---|---|
| 1 | WPSS PAS id | Not in DT; driver data gives 6 (I). Mainline sc7280_wpss: pas_id 6 (V) | Not in any INF; Windows qcpil/TZ handles it | 6 (raw SMC 0x42000201/202/205), INF UefiLoadedImageTZProcID 6 | match | L:7807-7841; PAS#L1764; WW:49,986-1043; E2 qcsubsys_ext_wpss7280.inf:75 |
| 2 | WPSS carveout | `wpss_region` 0x85300000/0x1900000 no-map; fw `qca6750/wpss.mdt` | SubsystemLoad\WPSS 0x9AE00000/0x1900000 (kodiak address) | UEFI 0x85300000/0x1900000; INF SubsystemLoad\WPSS and PGCM 0x85300000/0x1900000 | match (ruan DT) | L:128-131,7825; LS qcwlan_ext_wpss7280.inf:67-69; WW:613-614; E2 qcwlan_ext_wpss7280.inf:69, qcpilEXT7280.inf:61-62 |
| 3 | PGCM pool / HypProtection / DoNotReturn | n/a | PGCM 0x85800000/0x18D00000 (a52s 0x86100000/0x17500000), HypProtectionEnabled 1, DoNotReturnMemoryToHLOS 0 | PGCM = wpss only, HypProtection 0, DoNotReturn 1 | deliberate (WPSS already authenticated by UEFI; qcpil must not hand the pool back) | LS qcpilEXT7280.inf:81-86; E2 qcpilEXT7280.inf:57-62; wifi-port.md §10.1 |
| 4 | UEFI-loaded detection | n/a | UefiLoadedSubsysDetectionStatus 1 ("skip"), IgnoreWdog 1 | Detection 0, SubsysUefiLoadedImageAction 1, TZProcID 6, IgnoreWdog 1; P18 nops "mark preloaded" | deliberate | LS qcsubsys_ext_wpss7280.inf:64-81; E2 qcsubsys_ext_wpss7280.inf:66-75; wifi-port.md §18 |
| 5 | WLAN MSA / fw memory | `wlan_fw_region` 0x82A00000/0xC00000 no-map, `qcom,wlan-msa-fixed-region`. No wlan_ce_mem (V) | QWLN Mem32 0x80C00000/0xC00000 (kodiak wlan_fw_mem; on ruan 0x80C00000 is `chipinfo_region`) | DSDT 0x82A00000/0xC00000; UEFI map "WLAN FW" Reserved | match | L:116-119,26330; LD:15200; DSDT:251; uefi-wpss MemoryMapLib.c:17 |
| 6 | WLAN register base (CE/SOC "BAR") | No `membase` in DT; icnss2 gets it at runtime. Mainline: from QMI device_info, bar_size must be 0x200000 (V) | Not in DSDT (QWLN has no BAR window) | Not configured; comes from firmware at runtime | match (same mechanism) | L:26317-26318; AH qmi.c#L2120; LD:15196 |
| 7 | MSI doorbell address | `msi_addr` 0x17210040 = ruan GICD 0x17200000 + 0x10040 | 0x17A10040 = kodiak GICD + 0x10040, Mem32 len 0x10 | 0x17210040/0x10 | match (same GICD+0x10040 rule) | L:26317, L:5081; LD:15196; K#L2183; DSDT:250 |
| 8 | MSI data base | Not in DT. Mainline: ep_base_data = first SPI + 32 (INTID 800) | Not in DSDT; qcwlan derives it | Not set; derivation in qcwlan not traced | unknown (I: same as lisa if qcwlan derives it from the first CE GSIV) | AH ahb.c#L855; DSDT:252 |
| 9 | CE interrupts | 32 SPIs 0x300-0x31F (GSIV 0x320-0x33F), edge | GSIV 0x320-0x33F, edge, 0x33C ExclusiveAndWake | Same | match | L:26321; LD:15205-15329; DSDT:252-283 |
| 10 | WPSS wdog / smp2p IRQs | wdog SPI 587 (GSIV 0x26B) edge; smp2p-in fatal 0, ready 1, handover 2, stop-ack 3, shutdown-ack 7; out "stop" bit 0 | WPSS _CRS GSIV 0x26B | GSIV 0x26B; UEFI polls SMP2P from SMEM | match | L:7820-7823; LD:15139-15165; DSDT:233 |
| 11 | SMP2P / IPCC wiring | SMEM 617 in / 616 out, remote-pid 13, IPCC client 0x18 signal 2 (smp2p) and 0 (glink); IPCC at 0x0ED18000 | glink: host 13, proc 0x18, irq 2 | qcglink7280.inf host 13 / 0x18 / 2; IPCC base patched to 0xED10000 (binary); UEFI out item 616 incl. wlan, wlan_soc_wake, wlan_ep_power_save | match | L:6394-6401,7827-7840; B7:6188-6195; LS qcglink7280.inf:92-115; E2 qcglink7280.inf:113-116; patch-ipcc.py:9-15; WW:1186-1203 |
| 12 | APSS IPC register | Kodiak 0x17C0000C (APSS shared). No parrot node at 0x17C0000x in L (`gdsc@17c000` is 0x0017C000) | 0x17C0000C | 0x17C0000C IPC_REGISTER_PA (copied from kodiak) | unverified on parrot | E2 qcglink7280.inf:97; wifi-port.md:380 (§10.3): nothing at 0x17C00000 in ruan-live.dts; mapped into a {PA,VA} table used only by the exported PA→VA lookup (V). A write through another driver's lookup would hit an unknown parrot block (I) |
| 13 | TCSR mutex / SMEM | SMEM 0x80900000/0x200000 | HW mutex 0x01F40000/0x20000 | Same, mutexes 1-7 skipped by patch | match after P17 | B7:87-89; E2 qcglink7280.inf:93-98; patch-glink.py; wifi-port.md §17 |
| 14 | SMMU stream IDs | apps_smmu SID 0x1C00 mask 1 (0x1C00, 0x1C01), fastmap IOVA pool 0xA0000000+0x10000000, `smmu_iova_ipa` 0xB0000000/0x10000 | qcsmmu7280 S2CB CB53 SID 0x1C00 mask 1, stage 1 off; MMU0 in _DEP of QWLN | qcwlan enableSMMU 0 (DMA with PAs); **no bypass in any running image**: `WifiSmmuBypass()` exists but only the old PILDxe tree calls it | **MISMATCH** | L:26320-26326; LS qcsmmu7280.inf:396-398; E2 qcwlan7280.inf:130-132 (comment claims UEFI bypass: wrong); WW:1348-1380; RuanTest.pclink.c:1548-1551, RuanTest.wpss-e2.c:1528-1531 |
| 15 | Rail / bus votes | cx/mx proxy at 384, xo; WCN VRMs s7 880, s8e 1872, s8 1256 mV | PEP executes RWPS.bin: /arc/client/rail_cx, rail_mx, rail_xo, ICBID_MASTER_WLAN_Q6 to EBI1 | UEFI RPMh active votes on DRV2 TCS 0-2 (cx/mx 384, VRMs); no sleep/wake set; nothing after ExitBootServices; RWPS.bin push patched out (P14) | **MISMATCH** vs lisa (no vote owner after EBS). The ICB part differs from lisa only: ruan's WPSS node has no interconnects | L:7812-7817; PN/uefi-wpss-prior-art.md:16; Renegade RWPS.bin strings (§3); WW:608-690,1093-1126; wifi-port.md §14 |
| 16 | Subsystem restart | Linux: HLOS-handled SSR | WPSSRestartEnabled 1 (works there: TrEE + PIL_TZ present). SM7125 pack sets DSP restart to 0 | WPSSRestartEnabled 1, ADSP/CDSP/AMSS 1, but no PIL_TZ/TrEE: a restart can never complete | **MISMATCH** | E2 qcsubsys7280.inf:113-116; Renegade Atoll qcsubsys7180.inf |
| 17 | Board id / BDF | hwname=ruan, hwc=India; fw dir has bdwlan.elf + .e01-.e17 + bd83u{ce,cn,fcc,gl,in,jp}.elf; India is most likely `bd83uin.elf` (I) | bdwlan.elf + .e01-.e07, BDFileName "bdwlan.elf" | Ships generic `bdwlan.elf` (sha 5dcf8bbe) + e01-e07; no bd83uin.elf | **likely MISMATCH** (I) | L:17; FW dir listing; E2 qcwlan7280.inf:159-160,354-355; build-e2.sh:93-94 |
| 18 | Firmware vs driver | WLAN.MSL.2.0-01183-QCAMSLSWPLZ-1 (qca6750) | WLAN.MSL.1.0.1-01277 with qcwlan 1.0.4056.4400 | MSL.2.0-01183 from modem_a with qcwlan 1.0.4056.4401 (lisa binary), enableFwVerValidation 0 | MISMATCH, inherent (no newer Windows qcwlan for MSL.2.0; QMI/WMI drift possible) | strings of wpss.b*/wpss.mbn; LS wpss.mbn; E2 qcwlan7280.inf:17-19,266-269,358 |
| 19 | regdb / cal | regdb.bin and regdb_6g.bin (they differ), Data.msc, wpss.qdb; cal in BDF | regdb.bin, Data.msc, qdss_trace_config.bin | regdb.bin (= ROM), Data.msc, qdss cfg; no regdb_6g.bin | minor (6 GHz only) | FW dir; build-e2.sh:93-94 |
| 20 | WLAN child creation | n/a | qcsubsys makes QWLN `QCOM0A28` (WaitForD0Entry 1, SkipDeviceResetConfig 1); QWLN _DEP {PEP0, MMU0, IPC0} | Same INF child; QWLN _DEP without PEP0/MMU0 (neither exists) | deliberate | LS qcsubsys_ext_wpss7280.inf:84-95; LD:15171-15190; DSDT |
| 21 | Memory HLOS must not touch | No-map: hyp 0x80000000/0x600000, aop 0x80800000, cmd_db 0x80860000, smem 0x80900000, cpucp 0x80B00000, chipinfo 0x80C00000, wlan_fw 0x82A00000, camera 0x84B00000, wpss 0x85300000, video 0x86C00000, cdsp 0x89400000, ipa 0x89E00000, mpss 0x8BC00000, adsp 0x9A200000, qtee 0xE8F80000, trusted_apps 0xE9480000 | lisa maps its own kodiak equivalents | Mapped by us: QWLN 0x82A00000 (MSA, needed by qcwlan, as on lisa); SMEM; PGCM 0x85300000 (bookkeeping, DoNotReturn 1); DHMSS 0x8B200000/0x600000 (no DT carveout: gpu_microcode ends 0x89E1C000, mpss starts 0x8BC00000; inside UEFI map "PIL Reserved" 0x84B00000/0x1C900000; `Parameters\DHMSS Disable=1`); PAS metadata 4844 B in EfiBootServicesData (Windows reuses it after EBS) | no overlap with a DT no-map region found (V for the ranges checked); the metadata buffer is low risk (I) | L/B7 reserved-memory (B7:32-229); DSDT:41-111,250-251; E2 qcsubsys7280.inf:97-112; WW:961,974 |
| 22 | WPSS stop path | smem-state "stop" + stop-ack/shutdown-ack | Windows PIL via TZ | No PIL_TZ; qcsubsys cannot stop or reload WPSS | deliberate, risky (see 16) | L:7822; wifi-port.md §15c |

## 2. Ranked mismatches

### (a) Early SoC reset (~60-90 s, before services, with qcwlan Start=4)

**Filter.** The 21:15 boot reset with qcwlan disabled (STATE.md:336-348). A cause for (a) must therefore:
- be active while qcwlan is off, and
- differ between the 20:36 good boot and the reset boots.

The 20:36 boot left WPSS in FAILED_POST_START. In the reset boots, WPSS was not failed: at 20:4x qcwlan .4401 drove it, and at 21:15 it stayed up with no WLFW host. The RuanSub autologger was armed in both reset boots. sshd Start=2 is ruled out by timing, because the reset comes before services start. That leaves two confounds, "WPSS stays up" and the autologger, and cycle3 separates them. Rows 14 (SMMU bypass), 8 (MSI), 6 (BAR) and 17 (BDF) only matter once qcwlan programs the chip, so they are **not** (a) causes: a missing bypass cannot explain the Start=4 reset.

**Step 0 (cheapest discriminator, I).** Set `HKLM\SYSTEM\CurrentControlSet\Control\CrashControl\AutoReboot` = 0 in the offline hive. A qcsubsys or Windows bugcheck then stays on screen as a BSOD instead of looking like a hard reset (there is no minidump on UFS today). If the screen still just resets, it is a real SoC/TZ/hyp reset.

1. **Restart path with no TrEE/PIL_TZ (row 16; I).** Unattended WPSS firmware (no WLFW client, or row 15 rails) can go err_fatal or wdog. qcsubsys then starts SSR (`WPSSRestartEnabled=1`) through a PIL path that cannot work on ruan. The likely end is a bugcheck by design or a hang. The 20:36 boot never reached that state because WPSS had already failed.
   - **Fix:** `HKR,Parameters,"WPSSRestartEnabled",%REG_DWORD%,0` in E2 qcsubsys7280.inf:116, WPSS only. ADSP, CDSP and AMSS stay at 1: they were already 1 in the good boot, and the ADSP path works.
   - **Test order:** (1) the cycle3 autologger result; (2) AutoReboot=0, which is diagnostic and can ride on any boot; (3) `WPSSRestartEnabled=0` alone.
   - Not checked: whether qcsubsys bugchecks when restart is 0. That is why it must follow the AutoReboot=0 boot.
2. **Autologger RuanSub (subsys WPP {8601dcb7}/{a77e292c} + qcwlan ETW) (I).** This is the only change present in both reset boots and absent from the good one, other than WPSS staying up. WPP code paths in the binary-patched qcsubsys (P14/P18) only run with tracing on.
   - **Fix:** RuanSub Start=0. cycle3 is testing exactly this.
   - Caveat: the re-queued `once/20-wlantrace` job seems to have run on the pclink-basic boot (QCOM0AE2 phantom). So the Wi-Fi boot in cycle3 will likely produce no ETL; re-queue it after the pclink-basic boot.
3. **Rail votes with no owner after ExitBootServices (row 15; I).** UEFI holds cx/mx at 384 and the WCN VRMs with **active-only** DRV2 TCS requests (WW:641-690), with no sleep/wake set. An RSC sleep-set flush once APSS idles would drop the rails and kill WPSS only after it has been running for a while.
   - ruan's WPSS PAS node has no `interconnects` (L:7807-7841, V), so Android casts no WPSS bus vote either. The missing ICB vote only differs from lisa's PEP, not from ruan's own setup, and is not part of this fix.
   - **Fix:** program the same cx/mx/VRM values into the DRV2 sleep and wake TCS as well (same `RpmhSend` helper, other TCS type). The alternative is to stop WPSS (smp2p "stop") before ExitBootServices when Wi-Fi is not wanted.
4. **QCOM0AE2 started with no PEP0 in its _DEP chain while lisa's WPSS needs PEP0, PILC, GLNK, IPC0, RPEN, SSDD, TFTP, PDSR (rows 15, 20; I).** The F-state transitions qcsubsys requests (D0 to D3 on idle) go nowhere.
   - **Fix:** none cheap. Keep the WPSS device `_STA 0` on daily images until 1-3 are settled.
5. **qcglink resets the lpass (ADSP) edge index (wifi-port.md §10.2) and IPC_REGISTER_PA 0x17C0000C is unverified on parrot (row 12; I).** Both predate .4401 and fail the "differs between boots" test, so they rank low.
   - **Fix:** confirm in qcglink's code that 0x17C0000C is never written while IPCC is in use. If it is written, point it at a parrot address or a harmless page.

### (b) Next qcwlan failures (once WPSS stays up and qcwlan runs)
1. **No SMMU config for SIDs 0x1C00/0x1C01 (row 14, V).** qcwlan uses PAs (enableSMMU 0), but no booted image calls `WifiSmmuBypass()`. CE ring and MSI writes from WLAN will fault, or hit whatever XBL/Gunyah left in that SMR.
   - **Fix:** call the existing `WifiSmmuBypass()` (WW:1348-1380) from the pclink/e2 RuanTest after `WifiWpssRun()`, or add a `wifi_smmu` key to uefi-wpss RuanCfg.h.
   - Also correct the comment at E2 qcwlan7280.inf:130-131.
   - Check whether the hypervisor allows S2CR bypass on that SMR. Android uses an IOVA pool (0xA0000000), so a PA bypass is new ground.
2. **MSI doorbell through the SMMU (rows 7-8, I).** Mainline `dma_map_resource`s 0x17210040 for SID 0x1C00. With bypass, the WLAN writes the GICD PA directly, and under Gunyah GICD is emulated, so the write may be dropped or fault. With no bypass it surely faults.
   - **Fix:** after fix (b)1, look for CE interrupts at all. If none arrive, the next step is identity-mapping the doorbell instead of bypass.
3. **BDF choice (row 17, I).** Firmware may reject or mis-calibrate the generic `bdwlan.elf`.
   - **Fix:** ship `bd83uin.elf` as `bdwlan.elf` (both are in the ROM dir), and check the target-cap board_id in the qcwlan ETW log first.
4. **Firmware/driver generation gap (row 18, I).** MSL.2.0 firmware with the MSL.1.0.1-era qcwlan; the version check is already disabled.
   - **Fix:** none cheap. Watch the WLFW cap/BDF/wlan_cfg QMI steps in the ETW log for an unknown-TLV or version error. The mainline sequence for reference: ind_register → host_cap (no mem request, fixed_fw_mem) → target_cap → device_info (BAR) → regdb → BDF → wlan_ini → wlan_cfg → wlan_mode (AH qmi.c#L1793-2840).
5. **MSA ownership (row 5, I).** Android icnss2 hyp-assigns `wlan_fw_region` to the WLAN/WLAN_CE VMIDs after `msa_info`. With Gunyah on parrot, the region belongs to HLOS until someone does that. If lisa's qcwlan does it through an SCM path that ruan lacks (no TrEE), the firmware's first MSA access faults.
   - **Fix:** trace qcwlan for the SCM/hyp-assign call around msa_info before the first real run.
   - Smaller items: regdb_6g.bin missing (6 GHz only); a 60 s wait if enableSMMU is ever set to 1 without qcsmmu (E2 qcwlan7280.inf:130).

## 3. Renegade/edk2-porting (and Aloha / WOA-Project / Silicium)

Question asked: how did these projects bring up subsystems on SoCs without a matching Qualcomm driver set (no qcpep, no TrEE), and is any of it reusable for ruan's WPSS?
Sources were cached under `/tmp/renegade-ref/` (not kept in the project).

- **Nobody solved "no matching PEP and no TrEE" (V).** Every working port uses the vendor's own pack, or the full pack of a sibling SoC whose PEP resource names match:
  - SM7125 (Project-Aloha/Atoll-Drivers) runs the stock SC7180 PEP: `components/QC7125/Platform/PLATFORM.SOC_QC7125.BASE_MINIMAL/SOC/PowerManagement/qcpep.wd7180.inf`: `%PepDevice.DeviceDesc%=Pep_Device, ACPI\QCOM0819`.
  - SM8250 alioth (Project-Silicium/Silicium-ACPI `Platforms/Xiaomi/alioth/Decompiled/DSDT.dsl`) reuses the SC8180X HIDs wholesale: `Device (PEP0) … Name (_HID, "QCOM2517")`, `Device (PILC) … "QCOM25E0"`, `Device (ADSP) … "QCOM251B"`.
  - SDM845 (edk2-porting/sdm845-drivers: `qcpep.wd850`, `QcTrEE850`) and SM8150/SM8350 (edk2-porting/LGE-SM8150-Drivers `components/QC8150|QC8350/...qcpep.wp8150/8350.inf`, Surface Duo packs) are real vendor packs, not foreign-SoC cases.
- **The rail votes come from the subsystem's AeoB table, executed by PEP (V).** qcsubsys loads `RWPS.bin` (`HKR,Resources,"BinaryPath",%REG_SZ%, %13%\RWPS.bin`, Kodiak-Drivers `.../Extensions/Subsystems/qcsubsys_ext_wpss7280.inf`). Its strings are: `DEVICE \_SB.WPSS … FSTATE NPARESOURCE /arc/client/rail_cx … /arc/client/rail_mx … /arc/client/rail_xo BUSARB ICBID_MASTER_WLAN_Q6 ICBID_SLAVE_EBI1 … ICBID_SLAVE_CLK_CTL`. Without a PEP that resolves those NPA/ICB names on parrot, the WPSS F0 votes go nowhere (I). This is row 15 / (a)3.
- **INF patterns (V):**
  - Atoll `qcsubsys7180.inf`: `"ADSPRestartEnabled",0`, `"CdspRestartEnabled",0`, `"AMSSIgnoreWdogEnabled",1`, `Parameters\DIAG,"FreeReservedMemory",1`. Restart is turned off where it cannot work, which is the template for (a)1.
  - Kodiak `qcsubsys_ext_wpss7280.inf`: `IgnoreWdogEnabled 1`, `UefiLoadedSubsysDetectionStatus 1`, `RPE_PreShutdownClientList` = the WLAN client GUID.
  - WOA-Project/SurfaceDuo-Drivers `docs/PIL.md`: "PGCM area is configured in PILE (qcpilEXT8150) and must match above table allocation plan".
  - Every pack still lists `GUID_DEVINTERFACE_PIL_TZ` and ships `qcscm<soc>.inf`. No registry switch or patched HexagonLoader for a missing TrEE exists.
- **Wi-Fi (V):**
  - SM7125: no qcwlan anywhere in Atoll-Drivers, although its DSDT has `AMSS\QWLN`.
  - SM8250: QCA6390 is on PCIe with no Windows driver; there is no QWLN.
  - Only SM7325 (lisa/a52s, matching 7280 set + RWPS.bin) has working WPSS Wi-Fi.
  - No public report of a "reset N s after WPSS is up".
- **UEFI-loaded subsystems (V):** Project-Silicium/Device-Binaries `garnet/RawFiles/uefipil.cfg` is the stock-derived config of the SM7435 sibling. It defines `[FULL_WPSS] SubsysID = 6, ResvMemoryStart = 0x85300000, ResvMemorySize = 0x01900000` but `[RETAIL]` loads only `FULL_ADSP`. This confirms our PAS id and carveout, and confirms that nobody attaches Windows to a UEFI-started WPSS.
- **Watchdog side note (I):** Atoll ships `HalExtQCWdogTimer7180.inf`. ruan's Windows boots fine for hours without Wi-Fi, so an APSS watchdog bite is unlikely to be the 60-90 s reset, but it is worth a line in the step-0 check.
- **Verdict:**
  - Nothing can be dropped in.
  - Reusable now: `WPSSRestartEnabled=0` (Atoll style), and keeping `IgnoreWdogEnabled=1` and the 0x85300000/0x1900000 values (confirmed by garnet).
  - The real long-term fix for WPSS staying up is a PEP that resolves RWPS.bin's `rail_cx/mx/xo` + `ICBID_MASTER_WLAN_Q6` on parrot, or, short of that, UEFI-held sleep/wake/bus votes ((a)3).
  - Until then, keep WPSS `_STA 0` on daily images.

## 4. Not checked
- qcsubsys behaviour with `WPSSRestartEnabled=0` (bugcheck or not).
- How qcwlan derives MSI data and whether it makes an MSA hyp-assign SCM call.
- Which BDF the firmware actually requests.
- Whether Gunyah lets HLOS set S2CR bypass for SID 0x1C00.
- ruan kernel source (the grep timed out). The PAS id 6 rests on msm-5.10 driver data plus garnet `uefipil.cfg`.
