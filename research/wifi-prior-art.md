# Wi-Fi prior art for WCN6750/WPSS on Windows 11 ARM64 (ruan, SM7435 parrot)

2026-12-03. Research only: no tablet, no builds. Builds on `wifi.md`, `wifi-port.md` §6-11 (E1 results) and `macos-reuse.md` §3 (the iPadOS sequence).
This file does not repeat those.
Tags: **V** = checked here in a local file or binary, or in a primary source (repo file, commit, official doc). **C** = claimed by a credible secondary
source (status table, README, forum, driver database), not checked here. **I** = inference.
Raw notes (147/117/149/120 lines, every fact with file:line or URL): `/DATA/tank/ruan-win/wifi/prior-art-notes/{android-wpss-sequence,uefi-wpss-prior-art,woa-wifi-ports,fallbacks}.md`.
Downloads (untrusted, never executed): `/DATA/tank/ruan-win/wifi/prior-art-src/{qebspil,woa-ports,inbox-inf}`.
DTS = `macOS/docs/hardware/private/ruan-live.dts`. CFG = `/DATA/tank/ruan-win/uefi-ruan/Binaries/ruan/RawFiles/uefipil.cfg`.

## 0. Five findings that matter now (ranked by whether they unblock E1/E2)
1. **Our WPSS ProxyGuid is wrong (V), so PILDxe runs WPSS with no cx/mx vote (V). That is the likely cause of the E1-v2 hang (I).**
   - CFG:120 `[FULL_WPSS] ProxyGuid = 45654140-778E-…` is the kodiak GUID. ruan's PILProxyDxe never installs it.
   - ruan's PILProxyDxe installs the WPSS proxy (subsys 6) as **`1CAAECA0-978B-4472-8B36-1ACD7F06B713`**. The device log shows it:
     `windows/logs/20261203-170158/log.txt:780`.
   - Newer Qualcomm cfgs already use 1CAAECA0 for WPSS (`Binaries/bale_b/RawFiles/uefipil.cfg:169,287`; also peridot, muyu).
   - When LocateProtocol fails, PILDxe returns 0 and goes on to auth_and_reset with no votes. Nothing is logged (disassembly at PILDxe 0x452c-0x45fc).
2. **Even with the right GUID, the stock UEFI DT has no vote entry for WPSS.** **V**
   - Parrot's PILProxyDxe is DT-driven: `/soc/pil/pil_proxy_vote/pil_proxy_vote_<n>`, found in the b40 `xbl_config.elf` FDT at offset 0x26ef8.
   - That DT has only `_1` ADSP and `_12` SLPI (`/vcs/vdd_lpi_*`), `_4` MODEM (`/vcs/vdd_mx`+`/vcs/vdd_cx`) and `_18` CDSP (same rails plus an
     ICB vote). All levels are 0x100 (NOM). **There is no `_6`.**
   - **Cheapest test:** point `[FULL_WPSS] ProxyGuid` at the MODEM proxy `61513695-E0C6-4F07-BF41-A51A7770640E` (same CX/MX rails as WPSS), or
     call that proxy's Vote(1) from RuanTest before ProcessPilImage. Details in §3.
3. **Android holds CX and MX at TURBO (384) across WPSS auth_and_reset. Nothing else is needed before PAS.** **V** for the DT, **C** for the code.
   - The remoteproc node needs only xo, `cx-uV-uA`/`mx-uV-uA = <384 100000>` and AOSS `load_state wpss` (DTS 7807-7841).
   - The WCN rails and WL_EN come only after WLFW (QMI service 69) appears (§4).
   - Our E1 path does load_state and nothing else (`windows/uefi/RuanTest/WifiWpss.c:542`).
4. **Prior art: only lisa and a52sxq (both SM7325) run WCN6750 Wi-Fi under Windows, and on both Windows boots WPSS, not UEFI.** **V**
   - Both run the same Qualcomm build: 7280_WINDOWS_CLS 200.0.15.0, driver 1.0.4056.4400.
   - Their per-device work is INF and ACPI only. No binary patches.
   - Their proxy votes come from PEP via `RWPS.bin`, which has `rail_cx`, `rail_mx`, `rail_xo` and WLAN_Q6→EBI1 bandwidth.
   - Nobody has used qcsubsys's "loaded in UEFI" path, and nobody has booted Windows on SM7435 (garnet is UEFI-only).
   - **So our hybrid E2 has no precedent.** Stock-lisa "Plan B" (Windows loads WPSS) needs a PEP substitute for those votes.
5. **Firmware-branch risk and newer driver lines.** **V** strings, **I** risk.
   - Every public Windows WPSS host pairs with firmware **WLAN.MSL.1.0.1**. ruan ships **MSL.2.0-01183**.
   - Two newer host lines exist: the QCS6490 IoT pack `qcwlan6490` 1.0.4514.8400 (2026-01, host rel 10.8.1, adds WlanSleepMgr) and the Snapdragon X
     `qcwlanmsl8380` 1.0.4458.2600 (2025-10, host rel 10.9).
   - These are the fallback hosts if qcwlan7280 (rel 10.8) fails at QMI/WMI against MSL.2.0.
   - **No USB Wi-Fi dongle has an inbox ARM64 driver** (§5). Keep USB Ethernet plus a travel router as the network path.

## 1. Windows-on-ARM ports with WCN6750 / WPSS Wi-Fi (Q1)
| Device (SoC) | WLAN attach | Windows Wi-Fi | Who boots WPSS | Source |
|---|---|---|---|---|
| lisa, Xiaomi 11 Lite 5G NE (SM7325) | WPSS/AHB WCN6750 | ✅ WLAN + BT **V/C** | Windows qcpil/qcsubsys (`UefiLoadedSubsysDetectionStatus 1` = skip the check) **V** | github.com/AistopGit/windows_oem_xiaomi_lisa (local clone `/DATA/tank/ruan-win/wifi/lisa-src` @cd652412) |
| a52sxq, Galaxy A52s 5G (SM7325) | WPSS | ✅ since v1.0.0 2024-11-20, "Wi-Fi is functional now" **V** | Windows **V** (docs/PIL.md) | github.com/woa-a52s/windows_oem_samsung_a52sxq, windows_silicon_qcom_kodiak; Samsung-A52s-5G-Releases v1.0.0 |
| spacewar, Nothing Phone 1 (SM7325) | WPSS | ✗: no Windows boot, "Inactive"; DSDT is an 8450 stub with no WPSS **V** | — | Project-Silicium/Silicium-ACPI Platforms/Nothing/spacewar |
| garnet, Redmi Note 13 Pro 5G / Poco X6 (**SM7435**) | WPSS | ✗: UEFI only, "Windows Boot ❌", last commit 2026-10-28 **V/C** | — | Mu-Silicium Status.md @ad394b65; no garnet in Silicium-ACPI |
| Radxa Dragon Q6A (QCS6490), official preview | (WCN6750 on board, I) | ✗: no onboard Wi-Fi driver; community "aicwlan" is for a different chip **C** | — | docs.radxa.com/en/dragon/q6a/other-system/windows |
| RUBIK Pi 3 (QCS6490) community pack 2026-11-22 | AP6256 SDIO | not WCN6750 **V** | — | rubikpi-dev/windows_thundercomm_platforms RUBIKPi3.xml |
| Fairphone 5 (QCM6490), RB3 Gen2, taoyao | WPSS | no Windows port found (Linux ath11k only) **V** absence | — | Status.md; mainline qcm6490-fairphone-fp5.dts L1293 |
| 7c+ Gen 3 laptops (SC7280) | WPSS | ✅ OEM | Windows | Qualcomm 7280_WINDOWS_CLS (WOA-Project/Qualcomm-Reference-Drivers) |
| Poco F3, OnePlus 9, S22, Xiaomi 13 Pro, pipa… | PCIe WCN685x/QCA6390/WCN7851 | ✅, but **doesn't transfer** | — | Status.md |
| Pad 5/SM8150, SM7150, SM7125, MSM8998 | SNOC WCN399x | ✅/unstable, **doesn't transfer** | — | Status.md |
- No public SM7435/parrot/"7s Gen 2" Windows port. `gh search repos sm7435` gives Android trees only, and web searches found nothing. **V**
- Recent activity (last 30 days): no WPSS Wi-Fi news. Silicium-ACPI work is on Exynos7885/palawan/peridot. Qualcomm's 2026-11-30 Dragonwing
  Q6/Q5 Windows IoT post says nothing about Wi-Fi. **V**
- **Gap:** the last30days sweep returned nothing usable: Reddit 403, X not enabled, YouTube needs yt-dlp. Telegram (Silicium, Aloha, WOA-Project,
  woa-a52s) was not reachable. "None" here means none public on GitHub or the web.

## 2. Driver packs, versions, per-device patches (Q2)
- **lisa and a52sxq:** Qualcomm 7280_WINDOWS_CLS 200.0.15.0 (7/8/2024). qcwlan7280, qcscm, qcpil, qcipcc7280 and qcsmmu7280 are 1.0.4056.4400;
  qcsubsys7280 and its ext are 2.0.4056.4400. **V**
  - Source: WOA-Project/Qualcomm-Reference-Drivers `7280_WINDOWS_CLS/CHANGELOG.md`. The series runs 200.0.1.0 (2022-03) to 200.0.15.0.
  - Older: Galaxy Book2 Go 5G OEM pack, qcwlan7280 1.0.3607.9400 (github.com/arminask/windows_oem_samsung_galaxy_book2_go_5g). **V**
- **Per-device changes (V, lisa/a52s INFs + a52s docs/PIL.md):**
  1. SUBSYS: lisa keeps `PSUB "IDP07280"`. a52s renamed the whole pack to `SUBSYS_IDP07325` in commit 737b480 (2025-01-30).
     For ruan a private `IDP07435` would follow the a52s pattern; lisa's is less work.
  2. `SubsystemLoad\WPSS`: lisa/a52s 0x9AE00000/0x1900000. ruan 0x85300000/0x1900000 (DTS 128-131; already staged, wifi-port.md §11).
  3. PGCM pool:
     - lisa 0x85800000/0x18D00000.
     - a52s 0x84700000-0x9DC00000 with a per-subsystem table.
     - a52s `docs/PIL.md` is the best write-up of carving the PGCM/WPSS windows out of UEFI's "PIL Reserved" range.
  4. TFTP `wpss_qdb` path hard-codes `\rfs\msm\wpss\readonly\firmware\image\kodiak\wpss.qdb` (I: cosmetic on parrot).
  5. Each device ships its own Android-signed `wpss.mbn` and BDF. lisa updated to OS2.0.8.0 firmware in cf324a6 (2025-12-20). a52s renamed its BDF
     parts `bdwlan.elf1/2/10`.
  - **No binary patches** in either. ruan's IPCC base patch (wifi-port.md §1) is new territory, because Kodiak's IPCC matches the hard-coded base.
- **ACPI (V):** lisa `Device(WPSS)` `_HID QCOM0AE2` `_DEP` = PEP0, PILC, GLNK, IPC0, RPEN, SSDD, TFTP, PDSR; PEP0 `_DSM` subsystem entry
  `{"wpss",1,7}` (Silicium-ACPI `Platforms/Xiaomi/lisa/Decompiled/DSDT.dsl` L2939, L15139). For what ruan's DSDT_WIFI keeps and drops, see wifi-port.md §2.
- **What broke (V/C, Status.md):** lisa has audio and camera ❌, GPU with artifacts. a52sxq has GPU, audio, camera, USB PD and mobile data ❌.
  Neither has public notes on Wi-Fi sleep, SMMU or PEP failures, and lisa has no issues on file.
- **Unresolved:** Silicium-ACPI a52sxq DSDT still has `PSUB "IDP07280"`, but the woa-a52s INFs bind IDP07325. Which ACPI woa-a52s ships is
  unknown. **V** for both strings.
- **Newer host lines (V, extracted INFs in `prior-art-src/woa-ports/`):**
  - `qcwlan6490` 1.0.4514.8400 (DriverVer 01/04/2026) in github.com/rubikpi-dev/windows_silicon_qcom_kodiak_iot (re-signed 2026-11-01).
    - Adds `qcWlanSleepMgr6490` (`ACPI\QCOM06D0`).
    - Uses the **0Exx HIDs**: WPSS `QCOM0EE2`, WLAN `WPSS\VEN_QCOM&DEV_0E28`, PEP `QCOM0E17`. SUBSYS IOT06490/IDP06490.
    - Its wpss.mbn (MSL.1.0.1-01770) is test-signed (I: useless on retail).
  - `qcwlanmsl8380` + `qcwlanmsl_ext_wpss8380` 1.0.4458.2600 (10/16/2025) in 8380PA_CRD 200.0.33.0 / 8380_CRD 200.0.55.0.
    - WLAN `WPSS\VEN_QCOM&DEV_0C28`.
    - Hamoa PEP/subsys stack: hardest to reuse.
- **Layout to copy:** DriverUpdater style, `components/<SoC>/{Platform,Device}/…` + `definitions/Desktop/ARM64/Internal/<dev>.xml` (lisa). a52s
  splits it into SoC, OEM and platforms repos.

## 3. UEFI side: who votes, and what to change (follow-up to wifi-port.md §11)
- **Kodiak** (lisa, a52sxq, spacewar, Qualcomm QRD7325 BOOT.MXF.1.0-00872):
  - `[RETAIL]` = ABL, SPSS, FULL_ADSP, ImageFv. There is **no FULL_WPSS**, only `[CORE_WPSS]`. **V**
    (Device-Binaries lisa/a52sxq/spacewar `RawFiles/uefipil.cfg`; Project-Aloha/UEFIFirmwareBackup qcom-kodiak; mu_aloha_platforms qcom-qrd7325.)
  - Kodiak PILProxyDxe has a **hard-coded** table: PIL_WPSS (6) → `/vcs/vdd_mx` + `/vcs/vdd_cx`. **V** (lisa disassembly 0x2308-0x24ac)
- **Parrot** (ruan = garnet, 3 bytes differ):
  - PILProxyDxe installs CDSP 45E14C04 (18), MODEM 61513695 (4), **WPSS 1CAAECA0 (6)**, ADSP 36FE27E1 (1) and SLPI B2DCFC34 (12). **V** (call at
    0x1934; Vote fns 0x1834/0x18f4/0x18b4/0x1750/0x1874.)
  - Each Vote reads its DT node and logs "Unable to find PIL Proxy Vote Configuration in dt for subsystem id: %d" when the node is missing. **V** string
- Interface: `{Revision 0x10000, Vote(mode 1 vote / 2 unvote)}`. The unvote is async (0.3-5 s). qebspil also names 1CAAECA0 "pas_id=6". **V**
  (github.com/stephan-gh/qebspil `src/external/pil-proxy-protocol.h`; local clone `prior-art-src/qebspil` @8e4d9e67)
- qebspil (Linux, SC7180/SC8280XP/X1E) **votes early, before ExitBootServices, and leaves the vote for the OS**
  (`src/pil.c` L70-85). That is the model for our hybrid route. **V**
- rm9-windows-arm64 (SM8650) calls `ProcessPilImage(L"FULL_ADSP")` from its own UEFI app with the same FE2555BE partition-record workaround as our
  wpss2 (github.com/0Re0-8192/rm9-windows-arm64 `src/muchain/MuChain.c` L3068-3110, L4710-4735 @d90e0d76). **V** No public WPSS UEFI load exists.
- **E1-v3 options, cheapest first (all I, RAM-only):**
  - **C1:** CFG:120 ProxyGuid → `61513695 E0C6 4F07 BF41 A51A7770640E` (MODEM, `_4`).
    - Votes vdd_mx+vdd_cx at NOM. CDSP `45E14C04` (`_18`) uses the same rails plus an ICB vote.
    - Open: does Vote use its own instance's subsys (4) or one passed in by PILDxe? If it fails, PILDxe returns rc 5 ("Failed to call PIL Proxy
      HandleEvent"), which is a clean fail.
  - **C2:** RuanTest calls the MODEM (or CDSP) proxy's `Vote(1)` before ProcessPilImage and never unvotes (qebspil style). This also keeps CX/MX up
    for E2.
  - **C3:** NPA or RPMh votes at **TURBO 384** as iPadOS did (cmd-db HLVL index of 384, not a raw 384: `macOS/unixnu-ruan/package/WpssProbe.cpp:420-446`).
    - Use this if NOM (0x100) is not enough.
    - Risk: Qualcomm's RPMh driver is live in this UEFI, and raw writes to the TCS vote registers can collide with it. Prefer a UEFI NPA client.
  - **C4:** our own protocol on GUID 45654140 (shape `{0x10000, HandleEvent}`, from one disassembly: verify first) that votes on PRE_AUTH_AND_RESET.
  - All four assume PILProxyDxe reads its DT under Mu ("PilProxyDxe dt is not loaded successfully" string exists). A `ProcessPilImage(FULL_ADSP)`
    Success in the A1 run (adsp-route.md §5) proves that first.
  - wpss3's live `pil|` text separates the two hang sites. Text stops mid-read = mount/FAT. Segments loaded but no "PAS authenticate" result =
    TZ/power, i.e. CX/MX. Remaining suspects: PILDxe `b .` asserts at 0x450c/0x4528/0x3508/0x3f40.

## 4. What Android does on ruan (Q3), in order
Sources: DTS, Xiaomi modules `work/analysis-vendor/stock/vendor_dlkm_a/lib/modules/`, and msm-5.10 PAS/icnss2 code from
github.com/NothingOSS/android_kernel_msm-5.10_nothing_sm8475. The code is **C**; every log string quoted also appears in Xiaomi's .ko (**V**).
0. **Kernel boot.** cx.lvl (pm6450_s1_level) and mx.lvl (pm6150l_s3_level) are held at 384 by `qcom,proxy-consumer-enable` /
   `qcom,init-voltage-level = <384>`, until late init (DTS 5136-5150, 5760-5773). **V**
1. **Early boot.** `init.vendor.wlan.rc:8-9` writes `/sys/kernel/icnss/wlan_en_delay 1000`, then `wpss_boot 1`. icnss2 calls
   `rproc_boot(qcom,rproc-handle)`. **V**
2. **PAS driver** (`qcom,parrot-wpss-pas`, pas_id 6, `qca6750/wpss.mdt`, DTS 7807-7841; `parrot_wpss_resource` PAS510:1382-1392):
   1. Load: crypto→DDR bandwidth vote (borrowed from another PAS; WPSS has no `interconnects`), then init_image, mem_setup, segment copy to
      0x85300000, then IMEM pil-info.
   2. Start: QMP `{class: image, res: load_state, name: wpss, val: on}` (AOSS 0xc300000 via IPCC client 0 signal 0).
   3. xo on.
   4. cx and mx: set_voltage(384), set_load(100000), enable.
   5. `auth_and_reset(6)`.
   6. Wait 5 s for SMP2P slave-kernel bit 1 (ready).
   7. Handover (bit 2): drop regs, xo and bandwidth.
   - Upstream sc7280 does the same with rpmhpd `proxy_pd_names` cx/mx voted **before** the load (torvalds qcom_q6v5_pas.c L1764).
3. **icnss2** after WLFW svc 69 arrives (node/port logged):
   1. ind_register.
   2. host_cap: wlan_en_delay, GPIO 0xFFFF, because the DT has **no `wlan-en-gpio`**, so the firmware drives WL_EN.
   3. cap: CPR voltage → AOP `{class: wlan_pdc, res: s7b.v, upval}`.
   4. **`icnss_hw_power_on`**: vdd-cx-mx smpb7 880-1120 mV, vdd-1.8-xo smpe8 1872, vdd-1.3-rfa smpb8 1256 (DTS 26332-26341).
   5. REGDB then BDF download, smp2p soc_wake/ep_power_save, FW_READY, cld3 probe.
   - smpb9 and ldob22 belong to the **BT** node (DTS 26288-26313), so the iPadOS 5-VRM set is a superset. **V**
4. **BDF.** Xiaomi's icnss2 picks `qca6750/bd83{,u}{ce,cn,fcc,in,jp}{,f}.elf` from cmdline `icnss2.hwname=ruan hwc=India hwarea=n83unotgl
   factorybuild=0` (DTS 17). This tablet most likely gets **`bd83uin.elf`** (I: mapping not disassembled). Generic fallback is `bdwlan.elf` /
   `bdwlan.e%02x`.
   - The staged `bd83ugl.elf` matches **no** name in the module. **V**
   - For qcwlan, copy `bd83uin.elf` as `bdwlan.elf` (I).
5. **SMMU and memory.** iommus apps_smmu 0x1c00 mask 0x1, IOVA pool 0xa0000000+0x10000000, `dma-coherent`, MSA `wlan_fw_region` 0x82a00000/0xc00000,
   msi_addr 0x17210040, 32 CE IRQs SPI 0x300-0x31f (DTS 26315-26359). **V**
- **For Windows:** before PAS: QMP load_state plus CX/MX ≥ NOM (TURBO to match Android), held until handover or forever. After WLFW: the 3 WLAN VRMs
  (any time earlier is harmless). WL_EN is not needed from us.

## 5. Fallbacks (Q4)
- **(a) lisa SC7280 drivers on ruan (our E2):**
  - There is no public case of qcwlan7280 on a non-Kodiak SoC. **V** (absence)
  - The DriverStore has the Wi-Fi stack (WifiCx.sys, WdiWiFi.sys, nwifi.sys, wlansvc), **but our WinPE boot.wim has none of them**. **V**
    (`prior-art-src/inbox-inf/`)
  - So any Wi-Fi test needs full Windows, not WinPE.
- **(b) Linux WLAN driver on Windows:**
  - No ath10k/11k/12k Windows port exists. **V**
  - The template is **rtw89-win** (github.com/Meari-Prototype/rtw89-win, BSD-3, 2026-10). **V**
    - It runs upstream rtw89 unchanged on ARM64 WiFiCx: LinuxKPI-style compat, its own mac80211 replacement, and a WDI-TLV front end.
    - It is young: 3 commits, PCIe only, test-signed.
  - ath11k-AHB on it: **5-9 weeks after WPSS boots** (I). New work: QMI/QRTR/GLINK + WPSS bus + an ath11k mac layer, against 6-10 weeks for the
    own-code plan in wifi-port.md §5.
  - Other skeletons: MS WiFiCx sample (no hardware), MS WDI rtwssample (RTL8723BS SDIO), coolstar/wificx-skeleton, eggfly CYW43455 NDIS. **V**
- **(c) USB Wi-Fi dongle: none has an inbox ARM64 driver.** **V**
  - install-pro.wim (26100, 25 Net-class INFs) has no physical WLAN INF and no USB WLAN VID (0BDA/0E8D/148F/0CF3/2357/0846/7392).
  - The MS Update Catalog has only AMD64/x86 builds for RTL8852BU/8832BU (5001.19.128.2), 8811CU, 8821CU, 8188EU, 8812BU and MT7612U.
    MT7921AU: first 25 hits are BT only (C).
  - Microsoft: "emulation … doesn't support drivers" (learn.microsoft.com/windows/arm/apps-on-arm-x86-emulation).
  - TP-Link forum, late 2025: no USB Wi-Fi with Windows ARM drivers (C).
  - **Inbox ARM64 USB Ethernet:** rtucx21arm64 (RTL8152/8153/8156/8157 + TP-Link 2357:0601-0604), rtuarm64w10, ASIX AX88179/AX88772, all in WinPE
    too; NCM/RNDIS/MBIM are in the install image only. **V**
  - **Recommendation:** RTL8153/8156 USB-C Ethernet (already works on ruan, STATE.md:179) plus a travel router in WISP/client mode (e.g. GL.iNet
    Opal/Beryl AX), or phone USB tethering.
  - Dev target only: RTL8852BU dongle with an ID in Linux `rtw8852bu.c` (ASUS USB-AX57 Nano 0b05:1a62/1cb6, Edimax EW-7822UMX 7392:6822) for a
    rtw89-win USB port, 2-4 weeks (I).

## 6. Not checked / gaps
- Telegram, X, Reddit and YouTube not reached; private garnet/parrot progress there is unknown.
- Leaked Qualcomm `PILDxe.c` sources (gh hits mobstyle10-arch/BOOT.MXF.2.5.1, SwedMlite/BOOT.XF.3.3, buci317/uefi) were **not opened**
  (licence/provenance). Whether to use them is the user's call.
- PILProxyDxe's 0x1554 path for a missing DT node, and whether the UEFI DT can take a `pil_proxy_vote_6` node at runtime: not traced.
- Which PILDxe event id is PRE_AUTH_AND_RESET; whether PILDxe waits for anything after auth_and_reset.
- Whether our memory map reserves `wlan_fw_region` 0x82A00000+0xC00000 from Windows.
- icnss2 hwc/hwarea → BDF mapping (disassemble `icnss_get_bdf_file_name`).
- Whether the 6490/8380 host packs refuse a non-Kodiak chip.
- How the drivers behave under Gunyah SMMU/PEP: no public data from any port.
- Skill check (find-skills): the only plausible match is `microsoft/win-dev-skills@windbg-kernel-bugcheck-triage` (official, 61 installs), for E2 bugchecks.
  Not installed. Nothing exists for Qualcomm/WoA bring-up.
