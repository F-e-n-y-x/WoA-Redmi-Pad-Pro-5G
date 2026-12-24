# IPA v5.2 bring-up on ruan (SM7435) under Windows: AP-side plan

2026-12-09, research only. Nothing was run on the tablet.
Goal: stop the modem assert `ipa_sio.c:2854 ipa_ipfltr.init_done == TRUE failed: Init message from A7 not yet received`
(MODEM-STATE.md 2026-12-09 21:05), then later carry mobile data.

Tags: **[V]** = verified, with the source and line. **[I]** = inferred.
Upstream line numbers are from torvalds/linux master as fetched 2026-12-09 (git.kernel.org plain) and can drift.
Abbreviations used below:
- `L:` = `macOS/docs/hardware/private/ruan-live.dts`
- `M:` = upstream `arch/arm64/boot/dts/qcom/milos.dtsi`
- `D:` = `drivers/net/ipa/data/ipa_data-v5.2.c`
- `dmesg:` = `logs/dsu-b2/stock_dmesg.txt` (stock HyperOS on ruan)
- `ipam.ko` = `work/analysis-axion29/fs/vendor_dlkm/vendor_dlkm/lib/modules/ipam.ko` (downstream ipa3)

**Corrections to older notes:**
- `modem-ipab-if.md` says "ipa@1e00000" and "GSI v2.11". Both are wrong for ruan. The IPA node is at **0x3E00000**. GSI is **5.2**: upstream `ipa_version.h:26` says "IPA version 5.2/GSI version 5.2". GSI 2.11 belongs to IPA 4.11 (SC7280).
- `modem-5g.md` R.2 says `ipa_fws` goes to `ipa_fw_region`. The DT does not settle this (see §1, last row).

## 1. Is ruan's IPA the hardware upstream supports as v5.2?

The upstream v5.2 SoC is **milos** (SM7635, Fairphone 6): `ipa_main.c:676-677` maps `qcom,milos-ipa` to `ipa_data_v5_2`.
Verdict: **same IP block, same SRAM layout, same endpoints.** The only differences are board/SoC carve-out addresses (DDR regions, IMEM).

| Item | ruan (downstream DT / ipam.ko) | milos (upstream) | Same? |
|---|---|---|---|
| HW version | `qcom,ipa-hw-ver = <0x17>` (L:11742). Downstream enum `IPA_HW_v5_2 = 23` per modem-5g.md | `IPA_VERSION_5_2` (D:443) | yes [V] |
| IPA register base | `ipa-base` 0x3E00000 + `qcom,ipa-cfg-offset` 0x140000 = **0x3F40000** (L:11734,11739) | `ipa-reg` 0x3F40000/0x10000 (M:1995) | yes [V] |
| IPA shared SRAM | not in the ruan DT. It lies inside `entire-ipa-block-size` 0x200000 (L:11746) | `ipa-shared` 0x3F50000/0x5000 (M:1996) | [I], take it from milos |
| GSI base | `gsi-base` 0x3E04000/0xFC000 (L:11734) | `gsi` 0x3E04000/0xFC000 (M:1997) | yes [V] |
| IRQ "ipa" | SPI 0x28E = 654, level-high (L:11740) | SPI 654, edge-rising (M:2002) | the number matches [V]. The trigger type differs; check it when we write ACPI. GSIV = 686 |
| IRQ "gsi" | SPI 0x1B0 = 432, level-high (L:11740) | SPI 432, level-high (M:2003) | yes [V], GSIV 464 |
| SMP2P | `smp2p-ipa-1-out`/`-in`, entry name "ipa", on `qcom,smp2p-modem` (L:6280-6291, 11795-11805) | `ipa-ap-to-modem`/`ipa-modem-to-ap` "ipa": out bits 0 = valid, 1 = enabled; in bits 0 = clock-query, 1 = setup-ready (M:1071-1080, 2002-2029) | yes [V] |
| SRAM partition | `ipa_5_2_mem_part` (ipam.ko `.data`+0x6620, 384 B) dump: flt 0x288/0x308/0x388/0x408 ×0x78, rt 0x488/0x528/0x5C8/0x668 ×0x98, modem hdr 0x708/0x240, ap hdr 0x948/0x1E0, modem proc-ctx 0xB40/0xB20, ap proc-ctx 0x1660/0x200, stats quota 0x1868/0x60 + 0x18C8/0x48, tethering 0x1910/0x3C0, flt/rt stats 0x1CD0/0xBA0, drop 0x2870/0x20, modem 0x2898/0xD48, NAT 0x35E0/0x900, PDN 0x3EE8/0x100, uC 0x0/0x80 + 0x80/0x200, end 0x3FE8, modem routes 0..10 | D:277-409, identical region by region. `modem_route_count = 11` (D:446) | **yes [V]**: the strongest evidence |
| SMEM for modem tables | `qcom,ipa-q6-smem-size = <0xb000>` (L:11814) | `smem_size = 0xb000` (D:416), SMEM item 497 (`ipa_mem.c:30`) | yes [V] |
| IMEM mapping | `qcom,additional-mapping = <0x146a8000 0x146a8000 0x2000>` (L:11811) | `sram` = IMEM 0x14680000+0x3000, size 0x2000 (M:2969) | **different** [V]. Use ruan's 0x146A8000 |
| SMMU SIDs | `ipa_smmu_ap` 0x4A0, `wlan` 0x4A1, `uc` 0x4A2, `11ad` 0x4A3 (L:11809-11836) | `iommus` 0x4A0, 0x4A2 (M:2021-2022) | yes [V] |
| Core clock | `clocks = <0x2e 0x16>`. Phandle 0x2E = `qcom,parrot-rpmh-clk` (L:5128) | `RPMH_IPA_CLK`, 120 MHz (M:2011, D:436) | [I] index 0x16 = IPA clock = RPMh BCM "IP0" (cmd-db name not yet checked) |
| Interconnects | `ipa_to_llcc`, `llcc_to_ebi1`, `appss_to_ipa`. SVS = 1.2 GB/s ab / 2.8 GB/s ib (L:11784-11790) | `memory` (MASTER_IPA→EBI1, 1.3 GB/s peak), `config` (APPSS→IPA_CFG, 76.8 MB/s) (D:420-432) | same paths [I] |
| Endpoints / GSI channels | not checked in the downstream DT | AP: CMD_TX ep9/ch6, LAN_RX ep11/ch7, MODEM_TX ep2/ch5, MODEM_RX ep18/ch9. Modem EE: ep7/ch0, ep16/ch7, ep10/ch2 (D:57-172) | [I] same (the SRAM layout is identical) |
| GSI firmware loader | AP via PAS 15: `pas-ids = <0x0f>`, `firmware-names = "ipa_fws"` (L:11736-11737). dmesg 4896 "IPA FW loaded successfully" | FP6 `qcom,gsi-loader = "self"`, `memory-region = <&ipa_fw_mem>`. `IPA_PAS_ID 15` (`ipa_main.c:72`) | yes [V]: the **AP** loads it |
| PAS 15 carve-out | DT `memory-regions = <0x188>`, which is **`ipa_gsi_region` 0x89E10000/0xA000** (L:158-162, 11738). `ipa_fw_region` 0x89E00000/0x10000 also exists (L:152) | FP6 uses the 0x10000 "fw" region | **open [I]**: the `ipa_fws.mdt` phdr `p_paddr` decides (modem-5g.md says "relocatable") |
| Retention (QMP `ipa_pc`) | stock fails it: "mailbox channel request failed" (dmesg:8470) | `ipa_power.c:220-231` | skip it [V] |

## 2. What upstream does on the AP before the modem can use IPA, in order

From `ipa_probe()` (`ipa_main.c:793-940`). The `(a)` column marks what milestone (a) needs (§4).

| # | Linux function (file:line) | What it does in hardware | (a)? |
|---|---|---|---|
| 1 | `ipa_interrupt_init` | request the "ipa" IRQ (SPI 654) | later |
| 2 | `ipa_power_init` (`ipa_power.c:237`) | core clock set to 120 MHz; ICC `memory` + `config` bandwidth | **yes** |
| 3 | `ipa_reg_init`, `gsi_reg_init` (`gsi_reg.c`) | map 0x3F40000 and 0x3E04000. IPA v5.2 uses `ipa_regs_v5_0` / `gsi_regs_v5_0` (`ipa_reg.c:128`, `gsi_reg.c:113`) | yes |
| 4 | `ipa_mem_init` (`ipa_mem.c:618`) | map the shared SRAM; `ipa_imem_init` = IOMMU identity map of IMEM; `ipa_smem_init` = `qcom_smem_alloc(HOST_MODEM, 497, 0xB000)` + IOMMU identity map | SMEM alloc: yes. IOMMU: see §4 risks |
| 5 | `ipa_cmd_init`, `gsi_init`, `ipa_endpoint_init`, `ipa_table_init` | software state only (no MMIO) | – |
| 6 | `ipa_smp2p_init` | out "ipa" bits; in-IRQ clock-query | already done (ruanipab 1.0.0.10, valid=1 enabled=0) |
| 7 | `pm_runtime_get_sync` (885) → `ipa_power_enable` | `icc_bulk_enable` + `clk_prepare_enable(core)` | **yes, before any MMIO** |
| 8 | `ipa_config` (526) → `ipa_hardware_config` (495) | BCR, TX_CFG, CLKON_CFG, COMP_CFG, QSB max writes/reads (13/13), timers/QTIME, hashing, DCD | yes |
| 9 | `ipa_mem_config` (`ipa_mem.c:321`) | read `SHARED_MEM_SIZE` (reg+0x40): **M = 8 × MEM_BADDR**; write canaries before each region by CPU | **yes (M is needed for QMI)** |
| 10 | `ipa_interrupt_config`, `ipa_uc_config` | IPA IRQ enable; uC event handlers | later |
| 11 | `ipa_endpoint_config` | read the endpoint count/direction registers | later |
| 12 | `ipa_table_config` | hash cache config | yes (cheap) |
| 13 | `ipa_resource_config` (`ipa_resource.c`) | SRC/DST resource-group min/max (D:177-264) | yes [I] |
| 14 | `ipa_modem_config` | register the SSR notifier | – |
| 15 | `ipa_firmware_load` (586-640) | `qcom_mdt_load(..., PAS 15, carve-out)` + `qcom_pas_auth_and_reset(15)`. TZ loads GSI firmware → `GSI_STATUS.ENABLED`. **The clock must be on** (step 7 holds it) | **yes** |
| 16 | `ipa_setup` (111) → `gsi_setup` | check `GSI_STATUS` (gsi+0x25000) ENABLED; GSI IRQs; ring setup; AP channels 6/7/5/9 | (a2) |
| 17 | `ipa_endpoint_enable_one(CMD_TX)` | start channel 6 (the immediate-command channel; needs DMA + SMMU SID 0x4A0) | (a2) |
| 18 | `ipa_mem_setup` (`ipa_mem.c:78`) | immediate commands: HDR_INIT_LOCAL (modem+AP header), zero modem/AP proc-ctx and modem regions; write `LOCAL_PKT_PROC_CNTXT` | (a1 by CPU) / (a2) |
| 19 | `ipa_table_setup` (`ipa_table.c`) | immediate commands: v4/v6 route + filter init (hashed + non-hashed), zero unused filter entries | (a1 by CPU) / (a2) |
| 20 | enable LAN_RX ep11 + `ipa_endpoint_default_route_set` | exception path to the AP | (a2) |
| 21 | `ipa_qmi_setup` (`ipa_qmi.c:468`) | QMI server 0x31/1 + lookup 0x31/2 → §3 handshake | **yes** |
| 22 | `ipa_modem_start` (on QMI ready) | netdev; modem endpoint pause/HOL/table reset | (b) |

Stock ruan order [V] (dmesg):
- IPA SMMU context banks at 3.80 s.
- `ipa_fws` (PAS 15) loaded at 4.88 s (lines 3842-4896).
- MPSS BEFORE_POWERUP at 9.38 s, then "up" at 9.96 s.
- `INIT_MODEM_DRIVER_REQ` sent at 10.41 s (line 8467); the response comes 22 ms later (8471).
- So on Windows: **IPA power → PAS 15 → SRAM init, all before PAS 4 (MPSS)**; ruanipab's DeferMpssBoot already lets us choose the order. The QMI exchange starts once the modem publishes 0x31/2.

## 3. QMI handshake (exact)

Services [V] `ipa_qmi.c:69-75`. Android ruan has both live [V] (`windows/logs/android-qrtr-20261207.txt:15,59`):

| Role | svc | ver | inst | On the wire (QRTR NEW_SERVER `instance` = ver \| inst<<8, `qmi_interface.c:176`) | Android ruan |
|---|---|---|---|---|---|
| modem server (AP is the client) | 0x31 | 1 | 2 | 0x201 | node 0 port 41 |
| AP server (modem is the client) | 0x31 | 1 | 1 | 0x101 | node 1 port 16406 |

QMI header: `u8 type (0 req / 2 resp / 4 ind), le16 txn, le16 msg_id, le16 len`, then TLVs `u8 type, le16 len, value` (as in qmi_probe.c).

| Msg | ID | Direction | TLVs [V `ipa_qmi_msg.c` / `.h:18-21`, max sizes `.h:24-30`] |
|---|---|---|---|
| INDICATION_REGISTER req | 0x20 | modem → AP server | all optional u8: 0x10 master_driver_init_complete, 0x11 data_usage_quota_reached, 0x12 ipa_mhi_ready_ind, 0x13 endpoint_desc_ind, 0x14 bw_change_ind. AP reply: 0x02 result {u16 result, u16 error} = {0,0} |
| DRIVER_INIT_COMPLETE req | 0x35 | modem → AP server | 0x01 status u8 (mandatory). AP reply: 0x02 result {0,0}. Means "uC is loaded": next INIT_DRIVER after SSR sets skip_uc_load=1 |
| INIT_DRIVER req | 0x21 | AP client → modem | table below, max 162 B. Response: 0x02 result; optional 0x10 ctrl_comm_dest_end_pt u32, 0x11 default_end_pt u32, 0x12 modem_driver_init_pending u8 (max 25 B). Upstream waits up to 60 s |
| INIT_COMPLETE ind | 0x22 | AP server → modem | 0x02 status {result 0, error 0}. Sent only after the INDICATION_REGISTER reply. Required on the first modem boot (`ipa_qmi.c:55-66`) |

"Ready" means all of: INIT_DRIVER success, a DRIVER_INIT_COMPLETE answered, an INDICATION_REGISTER answered, and INIT_COMPLETE sent (`ipa_qmi_ready`, `ipa_qmi.c:122-148`).
The modem state is reset on QRTR BYE (`ipa_server_bye`), so after a modem restart the handshake runs again.

**INIT_DRIVER for v5.2.** Built by `init_modem_driver_req()` (`ipa_qmi.c:279-399`) from the D: regions.
- M = runtime SRAM base from step 9: **0** [V, Android gen_reg 2026-12-09: SHARED_MEM_RESTRICTED 0, SHARED_MEM_SIZE 0x880 = 0x4400 B].
- Route `end` values are *indexes* (modem_route_count−1 = 10), not byte offsets.

| TLV | Field | Value | Source region |
|---|---|---|---|
| 0x10 | platform_type (enum, 4 B) | **3** MSM_ANDROID (`ipa_qmi_msg.h:85`). This is proven with this Netrani MPSS on Android. 4 (MSM_WINDOWS) is an untested variant | – |
| 0x11 | hdr_tbl_info {start,end} | M+0x708, M+0x947 | MODEM_HEADER 0x708/0x240 |
| 0x12 | v4_route_tbl_info {start,end} | M+0x528, 10 | V4_ROUTE |
| 0x13 | v6_route_tbl_info | M+0x668, 10 | V6_ROUTE |
| 0x14 | v4_filter_tbl_start u32 | M+0x308 | V4_FILTER |
| 0x15 | v6_filter_tbl_start u32 | M+0x408 | V6_FILTER |
| 0x16 | modem_mem_info {start,size} | M+0x2898, 0xD48 | MODEM |
| 0x17 | ctrl_comm_dest_end_pt u32 | **18** | AP_MODEM_RX endpoint_id (D:126-129) |
| 0x18 | skip_uc_load u8 | 0 on the first boot, 1 after DRIVER_INIT_COMPLETE | – |
| 0x19 | hdr_proc_ctx_tbl_info {start,end} | M+0xB40, M+0x165F | MODEM_PROC_CTX 0xB40/0xB20 |
| 0x1A | zip_tbl_info | not sent | – |
| 0x1B | v4_hash_route_tbl_info | M+0x488, 10 | V4_ROUTE_HASHED |
| 0x1C | v6_hash_route_tbl_info | M+0x5C8, 10 | V6_ROUTE_HASHED |
| 0x1D | v4_hash_filter_tbl_start | M+0x288 | V4_FILTER_HASHED |
| 0x1E | v6_hash_filter_tbl_start | M+0x388 | V6_FILTER_HASHED |
| 0x1F / 0x20 | hw_stats_quota base / size | M+0x1868 / **M+0x60** | STATS_QUOTA_MODEM |
| 0x21 / 0x22 | hw_stats_drop base / size | M+0x2870 / **M+0x20** | STATS_DROP |

Upstream quirk: the two *size* fields are sent as `mem_offset + size` (`ipa_qmi.c:383,393`). This only matters if M ≠ 0. If M ≠ 0, check what downstream sends (ipam.ko, the code that fills `ipa3_init_modem_driver_req_msg_data_v01`; the sender symbol was not identified) before copying the quirk.
Encoded length is 151 B (18 TLVs) [I, computed].

Downstream sends **three more optional TLVs** than upstream [V]. This comes from the `ipam.ko` `ipa3_init_modem_driver_req_msg_data_v01_ei` dump (`.data`+0x30E88): TLVs 0x10..0x22 are identical, then:
- 0x23 = a 12 B struct
- 0x24 = an 8 B {start,size}
- 0x25 = an 8 B {start,size}

The field names are [I]: probably hw filter-stats info, `smem_info` and `per_stats_smem_info` (downstream `ipa_qmi_service_v01.h`).
Upstream works without them on milos. Start without them. If the modem rejects the request or asserts, fill 0x24 with the SMEM 497 address/size.

## 4. Windows paths

### (a) Modem-only: IPA powered and initialized, handshake done, no AP data path

Each step is one RAM-boot test with a pass check.
Pass check for the whole of (a): Airtel activation no longer gives the `ipa_sio.c:2854` assert, SMEM 435 stays 0x6, and 0x31/2 answers INIT_DRIVER with result 0.

| Step | Work | Where | Effort [I] |
|---|---|---|---|
| a0 | **QMI only, zero MMIO.** User-mode tool: client to 0x31/2, server 0x31/1, M assumed 0. Tells us whether the modem needs more than the message. It may then assert on IPA hardware access (uC load with skip_uc_load=0), which is itself informative. **Gate:** can `qsocketipcrum.dll` publish a server? It exports `qbind` (export list checked 2026-12-09) but the name-bind semantics are unverified. Disassemble `qbind`. Also note the qmi_probe scan loop covers inst 0..255 as a raw value, while the modem publishes 0x201: `find_remote` must use the encoded instance | `windows/tools/modem/` (new mode in qmi_probe.c or a small ipa_qmi.c) | 1–2 days |
| a1-0 | **Power + first touch in UEFI RuanTest** (a hang only resets to fastboot; the GPI hang in STATE.md is the precedent). (1) RPMh BCM vote for IP0, using cmd-db lookup (PA 0x80860000, as in `ruangpu.c:72`) + the TCS writer from `macOS/unixnu-ruan/package/QcomRpmh.h` (`RuanVideo.cpp:283` shows the BCM_TCS_CMD form). (2) ICC: BCM votes for the `config` path (APPSS→IPA_CFG) and the `memory` path. (3) Read `FLAVOR_0` (0x3F40000), `SHARED_MEM_SIZE` (0x3F40040) → M, and `GSI_STATUS` (0x3E29000, expect ENABLED=0 before PAS 15) | RuanTest | 2–4 days |
| a1-1 | **PAS 15** in RuanTest or ruanipab: flat `ipa_fws` (mdt+b01..b04 from modem_a `image/`), copy to the carve-out named by `p_paddr`, SCM PAS init_image / mem_setup / auth_and_reset(15), the same SCM path ruanipab already uses for PAS 4. Pass: `GSI_STATUS.ENABLED` = 1 | ruanipab (it already has PAS, SMEM, IPCC) | 2–3 days |
| a1-2 | **HW config by CPU** (steps 8, 9, 12, 13): hardware_config + resource groups + canaries, **plus header/route/filter SRAM init by CPU writes** instead of immediate commands (upstream already writes canaries by CPU in `ipa_mem_config`). Route tables: every entry points to a zero rule. Zero the modem header, proc-ctx and modem regions. Set `LOCAL_PKT_PROC_CNTXT` = M+0xB40. SMEM 497 alloc 0xB000 (in the modem partition). This skips GSI channels, DMA and SMMU. Risk: hashed-table caches → flush via `FILT_ROUT_CACHE_FLUSH` (0x404) | ruanipab | 3–5 days |
| a1-3 | Handshake from a0 with the real M, run after PAS 15 and before/around PAS 4 (order as in §2). Set the SMP2P "ipa" enabled bit = 1 while we hold the vote | user-mode tool + ruanipab IOCTL for M | 1 day |
| a2 | Only if a1 is not enough: the full `ipa_setup` (GSI init, CMD_TX ch6 + LAN_RX ch7 rings, immediate commands, IRQ 464/686) | ruanipab | 2–3 weeks |

Total for (a): about **1.5–3 weeks** if a1 works; **4–6 weeks** if the modem needs a2.

### (b) Full data path

What it needs:
- (a2) as the base.
- AP_MODEM_TX ep2/ch5 and AP_MODEM_RX ep18/ch9 with QMAP, checksum offload and aggregation (D:101-148).
- `ipa_modem_start` steps: modem endpoint pause/HOL clear, table reset, exception reset.
- The IPA uC event handling.
- IF2 `IPASetupConnection/Connect/TransferData` filled in behind the existing `IPAB\QCOM0AD7` PDO, so the stock `qcmbbnetadapter7280` keeps working (modem-ipab-if.md §5).
- SSR re-init.

Estimate: **2–4 months** [I], in line with modem-5g.md.

### Risks

| Risk | Detail | Mitigation |
|---|---|---|
| Bus hang / reset on first MMIO | IPA_CFG behind CNOC plus the IP0 clock. With no vote, an AP read stalls (same class as the GPI hang, STATE.md line 173). The modem's own IP0 vote may or may not cover AP accesses [I] | first touch in UEFI; vote → short delay → read FLAVOR_0 only |
| PAS 15 with the clock off | TZ writes GSI IRAM. Linux holds power across `ipa_firmware_load` (885→903) | vote before PAS; keep the vote |
| SMMU (Gunyah-managed apps SMMU) | IPA DMA to SMEM 497, IMEM 0x146A8000, AP rings (SIDs 0x4A0/0x4A2). Without a mapping you get context faults or a hard reset [I] | (a1) avoids AP DMA. For a2/b: UEFI `SmmuBypass.h` pattern (wifi-reference-diff.md row 14; whether Gunyah allows S2CR bypass is still open) or an identity map |
| Carve-out ownership | 0x89E00000 vs 0x89E10000 (§1). It may need SCM MP_ASSIGN as rmtfs did [I] | read the mdt phdrs first; log the SCM return codes in the registry, as ruanipab already does |
| RPMh TCS sharing | ruangpu and RuanTest already write the apps RSC. Two KMDF drivers picking the same TCS → corruption [I] | a fixed TCS index per driver, or votes only from UEFI (they persist into Windows) |
| Windows power drivers | there is no PEP for IPA. Nothing else in Windows touches IPA (qcipa7280 is not installed). If the UEFI vote is dropped at ExitBootServices/AOP, the clock can go off under us [I] | re-vote from ruanipab D0Entry; never collapse IPA |
| Modem SSR | after a restart the modem expects INIT_DRIVER again (skip_uc_load=1) and AP state reset | the tool watches for 0x31/2 to reappear (BYE → NEW_SERVER) |
| `platform_type` | 3 is proven on Android; Windows-type behaviour (4) is unknown | keep 3 |

## 5. Licensing (Linux IPA is GPL-2.0, our code is MIT)

Not legal advice. The working rule:

| OK to reuse as facts (restate in our own tables and words) | Must be written from scratch |
|---|---|
| Register offsets and bit fields (ipa_reg-v5.0.c, gsi_reg-v5.0.c), base addresses, IRQs, SIDs | Driver structure: GSI transaction/ring/channel state machines (`gsi.c`, `gsi_trans.c`), the `reg_encode` framework |
| SRAM region offsets/sizes, endpoint and channel numbers, resource limits, QSB values, clock rate, bandwidths | Immediate-command payload builders (`ipa_cmd.c`), table code (`ipa_table.c`) as code |
| QMI service/instance, message IDs, TLV numbers and layouts, handshake order | Comments, macro names and table syntax copied verbatim |
| SMEM item 497 / size 0xB000, PAS id 15, SMP2P bit meanings, init sequence order | Anything taken from `ipam.ko` (also GPL; use it only to cross-check facts, as done in §1) |

`ipa_fws` is Qualcomm firmware. Load it at runtime from modem_a; never commit it.

## 6. Open checks (each one has its discriminator)

1. Which PAS 15 carve-out: `ipa_fws.mdt` phdr `p_paddr` (modem_a `image/`).
2. What IP0 is: cmd-db lookup of "IP0" and confirmation that `parrot-rpmh-clk` index 0x16 = IPA (downstream clk-rpmh binding).
3. The value of M: `SHARED_MEM_SIZE` read in a1-0. An Android cross-check (debugfs ipa regs) needs the ROM session's OK.
4. Can `qbind` publish a QRTR server from user mode: disassemble it in qsocketipcrum.dll (`/DATA/tank/ruan-win/modem/m2/`).
5. Does the modem publish 0x31/2 under Windows: run qmi_probe scan with the encoded instance 0x201.
