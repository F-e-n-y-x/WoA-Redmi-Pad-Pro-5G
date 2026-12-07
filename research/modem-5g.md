# 5G modem (MPSS, Snapdragon X62) under Windows on ruan: what other ports did, what we would need

**2026-12-05: re-evaluated, see the last section ("2026-12-05 re-evaluation").** Short version: the control plane (SIM, registration, SMS) does not need IPA, because MBIM→QMI translation runs on the host. Data still needs an IPA v5.2 driver, so it is still months away. Phone tethering works today.

2026-12-03, research only. No tablet use. Tags: **V** = read in a source here (URL or local path), **C** = someone claims it, but not checked here, **I** = inference.
Raw fetches were in /tmp/modemres and are not kept. The lisa sparse clone is at /DATA/tank/ruan-win/wifi/lisa-src, with the full tree listed via `gh api`.

## TL;DR
- Cellular data under Windows has worked on several phone ports. All of them use **Qualcomm's Windows BSP for the same die or a sibling die**, plus the phone's **own Android modem firmware**. **V**
- **The best precedent is lisa (SM7325, X53 5G).** Mu-Silicium's status table lists "Mobile Data ✅, SIM2 doesn't work". The adapter is named "Snapdragon (TM) X53 5G Modem" (qcmbbnetadapter7280.inf). lisa loads Xiaomi's own Android MPSS (`qcmpss7280.mbn` = MPSS.HI.4.3.c2, OEM `pangu-build`). **V**
  - That 5G NR (rather than LTE) ever carried data on Windows is **not shown** anywhere.
- **ruan's main blocker is IPA.**
  - ruan's DT has `qcom,ipa-hw-ver = <0x17>`, which is **IPA v5.2** (downstream enum: `IPA_HW_v5_2 = 23`). **V**
  - lisa's `qcipa7280.sys` targets SC7280 = **IPA v4.11**. **V**
  - No Windows driver for an integrated IPA v5.x is known. **I**
  - Without IPA there is no data path, even if the modem boots.
- **Verdict:**
  - Booting MPSS, up to QMI being alive: **weeks**, but only **after** the Wi-Fi chain (SCM/PIL/IPCC/GLINK/QRTR) works. **I**
  - Mobile data: **months, low odds** (own IPA v5.2 + GSI driver). **I**
  - Calls/SMS: lower still. **I**
- **Realistic cellular today:** once USB host works, a USB MBIM 5G/LTE dongle or phone tethering. The inbox MBIM class driver covers USB MBIM devices (C, MS docs via search). **I**

## 1. Who got cellular working on Windows (Qualcomm, integrated modem)
| Device / project | SoC (modem) | Cellular on Windows | Drivers | Tag |
|---|---|---|---|---|
| Lumia 950/XL (WOA-Project) | MSM8994/8992 | data; calls/SMS only up to 18363; MMS no | own MSM8994 pack | C (woa-project.github.io/LumiaWOA/status, via search) |
| Renegade SDM845 phones | SDM845 (X20) | data/SMS after "modem provisioning"; skipping Format Data "fatally breaks cellular" | **SDM850 laptop drivers**: qcmbb850, qcipa850, qcsubsys850, mcfg_subsys_ext850 + per-OEM `ipa_fws.elf` | drivers V (github.com/edk2-porting/WOA-Drivers, sdm845-drivers), status C (renegade-project.tech/en/install, page body not readable) |
| Surface Duo 1 (WOA-Project) | SM8150 (X24) | Data ✅ SMS ✅ Calls ✅ (manual call provisioning) eSIM ✅ | Surface Duo 8150 BSP | V (WOA-Project/SurfaceDuo-Guides Status-SurfaceDuo1.md) |
| Mi 9 cepheus / Poco X3 Pro vayu | SM8150 | Data ✅ (vayu: SIM1 only; calls ❌) | 8150 packs | V (Mu-Silicium Status.md; WaLoVayu status) |
| Poco X3 NFC surya | SM7150 | Data/Texts/Calls ✅ | Aloha windows_silicon_qcom_moorea (qcmbb.wp7150, qcipa7150, qcpep.wd7150) | V |
| Note 9S miatoll | SM7125 | Data + SMS ✅ (SIM1), calls ❌ | **SC7180 drivers** (qcmbb7180, qcsubsys7180, qcpep.wd7180) | V (woa-miatoll status, Aloha Atoll-Drivers) |
| **lisa** | **SM7325 (X53 5G)** | **Mobile Data ✅, SIM2 broken** | SC7280 BSP: qcipa7280, qcmbbnetadapter7280 ("Snapdragon X53 5G Modem") | V (Mu-Silicium Status.md, local clone e51cd877; AistopGit/windows_oem_xiaomi_lisa) |
| Surface Pro X (SQ1/SQ2) | SC8180X (X24 LTE) | OEM, works | `qcsubsys8180.inf`, ACPI\QCOM041E ("Snapdragon X24 LTE Modem"). The names qcmbb8180/qcipa8180 were **not found** | V-listing (treexy) |
| 7c+ Gen 3 laptops | SC7280 (X53) | OEM | `qcmbbnetadapter7280.inf` 1.0.4056.4400 arm64 (the same version as lisa's) | V-listing (treexy) |
| X55/X62/X65 M.2 cards (Dell DW5932e, HP, Quectel) | discrete, PCIe | OEM | `qcmbbnetadapter.inf` (no IPA: PCIe/MHI) | V-listing; MHI I |

Also: Surface Duo 2 (SM8350) cellular is ⚠️ "Requires Modem Processor Subsystem" (V, Status-SurfaceDuo2.md). nabu, pipa, uke and peridot have no modem row (V/I).

Every working reuse pairs the phone SoC with its own die or a laptop sibling: 845→850, 7125→7180 (`sm7125.dtsi` includes `sc7180.dtsi`, V), 7325→7280 (`sm7325.dtsi` includes `kodiak.dtsi`, V). **SM7435 (Parrot) has no Windows PC sibling.** **I**

## 2. The lisa driver chain for the modem (all V, from INFs in AistopGit/windows_oem_xiaomi_lisa)
| Role | INF (.sys) | ACPI / bus ID | Notes |
|---|---|---|---|
| SCM, PIL, RPEN | qcscm, qcpil + qcpilEXT7280, qcrpen | QCOM04DD, QCOM06E0, QCOM06E1 | Shared with Wi-Fi. The MPSS extension sets `SubsystemLoad\MODEM` MemoryAddress **0x8B800000**, Reservation **0xF600000**, Align 0x400000 |
| IPCC, GLINK, QRTR | qcipcc7280, qcglink7280, qcipcrouter7280 | QCOM06C2, QCOM0A84, QCOM0A0D | Shared with Wi-Fi. qcipcc7280 hard-codes the IPCC base (patch, see wifi-port.md) |
| Modem subsystem | qcsubsys7280 + **qcsubsys_ext_mpss7280** | `AMSS` QCOM0A1C (+`_SUB` IDP07280) | ImagePath `qcmpss7280.mbn` (88 MB, flat), `RAMS.bin`, `UefiLoadedSubsysDetectionStatus=1`, restart clients = GLINK + IPA |
| PD service registry | qcpdsr | QCOM06DF | `modemr.jsn` |
| Carrier config | mcfg_subsys_ext7280 | (extension) | 323 `mcfg_hw/sw.mbn.*` files copied to DriverStore\MCFG |
| Remote FS (EFS) | qcremotefs7280 + QcSOCPartition + QcTftpKmdf | QCOM0A15, QCOM06DD | .sys opens `/boot/modem_fs1`, `modem_fs2`, `modem_fsg`, `modem_fsc` via `\Device\Harddisk%u\Partition%u`, so it **reads and writes the raw EFS partitions on UFS** |
| IPA (data plane) | **qcipa7280** + qcipaext7280 | QCOM0A6A / QCOM0AE6. `_DEP` PEP0, RPEN, TREE, MMU0, GLNK, IPC0, IMM0. MMIO 0x01E40000 | Ships `ipa_fws.elf` + `ipa_resources.bin`, creates child `IPAB\QCOM0AD7` |
| WWAN adapter | **qcmbbnetadapter7280** (+filter) | IPAB\QCOM0AD7 | NetAdapterCx WWAN (IfType 243). The .sys has MBIM CID strings incl. `MS_UICC_*` (SIM), `DEVICE_SLOT_MAPPING` |
| Bridges, diag, GNSS | qcmbrg7280, qcrmnetbridge7280, qcdiag*, qcgnss7280, qcremoteat7280, qcccidbridge7280 | QCOM0A07, QCOM0A95, … | GPS works on lisa (V status) |
| SMS app | LumiaWOA.Chat (apps/IPA/Chat) | — | from WOA-Project |
- The control path is MBIM CIDs from qcmbbnetadapter. Whether MBIM is terminated inside MPSS (QBI) or translated on the host is not settled. Both modem images contain `RDM_QBI_DIAG_DEV` and `ps_iface_ipfltr_mbim` strings. **V strings / I meaning**

## 3. ruan side (V unless tagged)
- SoC modem: **X62 5G**. C, from Qualcomm's 7s Gen 2 page via search.
- DT (`macOS/docs/hardware/private/ruan-live.dts`):
  - `qcom,parrot-modem-pas` at 0x4080000.
  - IRQs: wdog SPI 0x108 (GSIV 296, **I**), plus fatal/ready/handover/stop-ack via SMP2P.
  - cx/mx rails, interconnects rproc_ddr/crypto_ddr, `qcom,qmp`.
  - GLINK edge `mpss`, remote-pid 1, IPCC mbox client 2, channel IPCRTR.
- Memory regions:
  - `mpss_region` **0x8BC00000/0xE600000**: lisa's INF uses 0x8B800000/0xF600000, so it must be edited.
  - `ipa_fw_region` 0x89E00000/0x10000.
  - `ipa_gsi_region` 0x89E10000/0xA000.
  - IPA MMIO 0x3E00000.
  - The UEFI "PIL Reserved" range 0x84B00000+0x1C900000 covers all of these.
- `qcom,ipa-hw-ver = <0x17>` = **IPA v5.2 / GSI 5.2**:
  - Downstream enum: msm_ipa.h in OnePlusOSS/android_kernel_oneplus_sm8550.
  - Upstream Linux maps `qcom,sc7280-ipa` → v4.11 and `qcom,milos-ipa` → v5.2 (torvalds/linux `drivers/net/ipa/ipa_main.c`, `ipa_version.h`).
- Firmware, in modem_a `NON-HLOS.bin` `image/`:
  - `modem.mdt` + 28 `modem.bNN` (b14/b21/b29 missing, which is normal for split images), ~121 MB, **MPSS.DE.3.1.1.c1-00021-NETRANI_GENALL_PACK**, OEM `pangu-build`.
  - `ipa_fws.mdt` + b00–b04.
  - `modemr.jsn`.
  - `modem_pr/` (MCFG tree, ~460 .mbn entries).
  - For Windows, merge mdt+bNN into one flat ELF (as lisa's file is).
- EFS: **LU5** holds `modemst1` (32–2079), `modemst2`, `fsg`, `fsc`; `persist` is on LU0 (`/DATA/tank/ruan-win/backup/20261203/lu*-partitions.txt`).
  - Only the GPTs are backed up so far. The **partition contents (IMEI, RF calibration) are not**.
- **Collision risk with the Wi-Fi/ADSP work:**
  - The macOS WPSS/ADSP code uses 0x8BC00000 (mpss_region) as PAS-metadata scratch, "the modem is never started" (`RuanAdsp.cpp`, `wifi/plan.md`).
  - macos-reuse.md's ath11k DMA window 0x8C000000–0x9A200000 lies inside mpss_region.
  - If the Windows Wi-Fi route keeps either, MPSS cannot start. **V/I**

## 4. Blockers, ranked
1. **IPA v5.2 data plane.**
   - All integrated-modem Windows SoCs stop at SC7280/IPA 4.11. Newer Windows Snapdragons (8cx Gen 3, X Elite) use discrete PCIe modems. **I**
   - So a Windows IPA v5.x driver is not expected to exist anywhere. **I**
   - Option: our own KMDF IPA v5.2 + GSI driver, modelled on upstream `drivers/net/ipa` (which has v5.2 data), loading `ipa_fws`.
   - It must then present whatever interface qcmbbnetadapter's child expects (unknown), or we write our own MBBCx client.
   - Estimate: **several months**. **I**
2. **PEP** (same as Wi-Fi): MPSS and IPA `_DEP` PEP0 for the cx/mx/RPMh/interconnect votes. Options: stub, or votes left on by UEFI/XBL (see sleep-pep.md). **I**
3. **Gunyah:**
   - PAS 4 (MPSS) from the HLOS VM is untested.
   - mpss_region may need hyp mem-assign to the modem VM. qcpil has `HypProtectionEnabled`, see wifi-port.md.
   - IPA stream IDs under the Gunyah-guarded SMMU. **I**
4. **Host vs. modem ABI:** Netrani MPSS.DE 3.1.1 against a host stack built for Kodiak MPSS.HI 4.3. QMI/QMAP/MBIM service versions may differ. **I**
5. **EFS writes to UFS:** qcremotefs writes modemst1/2 on LU5. A partition **write** by Windows needs the user's OK and a full backup first. How qcremotefs maps `modem_fs1` → a GPT partition (type GUID or name) is not checked. **I**
6. Hard-coded Kodiak constants (IPCC base, PIL carveouts), shared with Wi-Fi. **V** (wifi-port.md)

## 5. Ordered prerequisites (W = also needed for Wi-Fi)
0. **Read-only dump of LU5 modemst1/modemst2/fsg/fsc + LU0 persist** (EFS = IMEI/RF calibration, irreplaceable). Hard gate.
1. W: SCM/PAS works from Windows (the Wi-Fi E2 gate in wifi-port.md): qcscm + qcpil with ruan carveouts.
2. W: IPCC (patched base) → GLINK/SMP2P → QRTR (qcipcrouter).
3. W: power: PEP stub or rails held by UEFI.
4. Free mpss_region: move any Wi-Fi/ADSP scratch or DMA out of 0x8BC00000–0x9A200000.
5. MPSS boot test in UEFI/RuanTest: PAS 4 with ruan's own `modem.mdt` + bNN, same order as the WPSS hybrid route. Pass = SMP2P "ready" + a QRTR HELLO from the modem node.
   - qcsubsys_ext_mpss also sets `UefiLoadedSubsysDetectionStatus=1`, so the UEFI-start hybrid route in wifi-port.md applies here as well.
6. Windows side, modem alive: AMSS device + qcsubsys_ext_mpss (edited INF: ruan region, flat `qcmpss` image from ruan's files).
   - PDSR `modemr.jsn`, MCFG from `modem_pr`, RemoteFS/TFTP on LU5 EFS (user OK).
   - Pass = "Modem Subsystem" started, no restart loop.
7. IPA v5.2 + GSI driver (own) + `ipa_fws` PAS load + SMMU SIDs.
8. WWAN: qcmbbnetadapter7280 on the IPA child (if the interface fits) or our own MBBCx client, then SIM (UICC CIDs), registration, data.
   - Calls/SMS would need the LumiaWOA apps and IMS extensions on top.

## Sources
- github.com/AistopGit/windows_oem_xiaomi_lisa (INFs qcsubsys_ext_mpss7280, mcfg_subsys_ext7280, qcipa7280, qcipaext7280, qcmbbnetadapter(_ext)7280, qcmbrg7280, qcrmnetbridge7280, qcremotefs7280 + .sys strings, QcSOCPartition)
- github.com/Project-Silicium/Mu-Silicium Status.md (local clone /DATA/tower/Projects/mu-silicium-ruan, e51cd877): lisa, cepheus, vayu, surya, miatoll rows
- github.com/WOA-Project/SurfaceDuo-Guides Status-SurfaceDuo1.md / -2.md; github.com/edk2-porting/WOA-Drivers, edk2-porting/sdm845-drivers; github.com/Project-Aloha/Atoll-Drivers (README: based on SurfaceDuo-Drivers, 8cx + Duo binaries), windows_silicon_qcom_moorea, windows_silicon_qcom_yupik, msmnile-Drivers; woa-miatoll/Miatoll-Guide, woa-surya/POCOX3NFC-Guides, WaLoVayu/POCOX3Pro-Windows-Guides status pages
- treexy.com listings: X24 LTE (qcsubsys8180.inf), X53 5G (qcmbbnetadapter7280.inf), X62 (qcmbbnetadapter.inf); torvalds/linux drivers/net/ipa (ipa_main.c, ipa_version.h, data/); OnePlusOSS sm8550 include/uapi/linux/msm_ipa.h
- Search-only (C): renegade-project.tech/en/install, woa-project.github.io/LumiaWOA/status, qualcomm.com 7s Gen 2 page
- Local: ruan-live.dts (lines 152-175, 7764-7800, 11724-11742), NON-HLOS.bin (b40 release), backup/20261203/lu*-partitions.txt, windows/research/wifi.md, wifi-port.md, macos-reuse.md, macOS/docs/research/wifi/plan.md

---

## 2026-12-05 re-evaluation

Research only. No tablet use, no EFS/persist/IMEI reads. Tags as above (**V** / **C** / **I**). Downloads went to `/tmp/modemres2` (not kept).
What changed since 12-03:
- Wi-Fi works through the pattern UEFI raw-SMC PAS start + lisa qcsubsys "loaded in UEFI" + QRTR (STATE 2026-12-04).
- The ADSP works through the same pattern (adsp-stage1.md, STATE 2026-12-05).
- Powered docks give USB 2.0 host today.

### R.1 Verdict (honest)
| Goal | Route | Effort | Odds |
|---|---|---|---|
| Internet on the tablet now | Phone Wi-Fi hotspot (Wi-Fi works) or **USB tethering on the powered dock** (inbox `netrndis.inf`/`usbncm.inf` are in the image, **V** usb-function-rdp.md) | minutes | high |
| Own SIM, data, Windows UI | **USB MBIM 4G/5G dongle on the dock**: inbox MBIM class driver (install image has MBIM, **V** wifi-prior-art.md), the Windows cellular UI comes for free. USB 2.0 only, so roughly 200-300 Mbit/s at most (**I**). | an afternoon + a dongle | high (**I**) |
| Integrated X62: modem running, QRTR services visible | UEFI PAS 4 (third use of the proven pattern) + lisa qcsubsys/PDSR/TFTP | 1-2 weeks | good (**I**) |
| Integrated: SIM, signal, SMS in Windows (no data) | above + lisa QBI/MBB stack on **our stub of qcipa's child interface** + qcremotefs on EFS | +3-6 weeks after a static RE pass decides it is feasible | medium-low (**I**) |
| Integrated: mobile data | above + **own IPA v5.2/GSI KMDF driver** (port of upstream Linux `drivers/net/ipa`, v5.2 data merged 2026-04) | +2-4 months | low-medium (**I**) |

What is new:
- The blocker is narrower than on 12-03.
  - lisa's Windows cellular **control plane runs on the host** (QBI inside `qcmbbnetadapterfilter7280.sys`, R.3) and talks QMI to the modem over QRTR. ruan's QRTR already works.
  - Only the **data plane** needs IPA, and `qcipa7280.sys` is IPA-v4-only (R.3).
  - A Linux reference for v5.2 now exists upstream.
- Even so, mobile data is still a months-long own-driver project with real risk.
  - No WoA port has mobile data on IPA ≥ 5 (R.4).
  - Even Surface Duo 2 (IPA 4.9, OEM BSP) is still ⚠️.
- The One UI ROM adds certainty, not binaries. It shows exactly what Android does on ruan (R.2), and it proves this unit's modem/EFS work (NR SA n28 data on Jio, `live-changes/issues/signal-speed.md`). Nothing Samsung-specific touches the modem: the port runs Xiaomi's **byte-identical stock HyperOS vendor** (README.md:92) and QCRIL.

### R.2 How Android brings up the modem on ruan (V)
Sources:
- `logs/dsu-b2/stock_dmesg.txt` (stock HyperOS boot; the port uses the same vendor and NON-HLOS: b37 release `NON-HLOS.bin` == stock, `cmp`).
- `work/analysis-vendor/stock/vendor_a` (init rc + bin), `stock/info/lsmod.txt`, `macOS/docs/hardware/private/ruan-live.dts`.
- Line numbers refer to the dmesg. Some of its lines carry per-device ids (socinfo serial, panel lockdown, WLAN MAC). They are **not quoted here**.

1. **Kernel pieces (lsmod):**
   - `qcom_q6v5_pas` + `mdt_loader` + `qcom_sysmon` + `pdr_interface`/`q6_pdr_dlkm`;
   - `qrtr` + `qrtr-smd` (GLINK) + `qrtr-gunyah` + `qrtr-mhi`;
   - IPA: `ipa_fmwk`, `gsim` (GSI), `ipam` (downstream ipa3), `ipanetm`, `ipa_clientsm`, `rndisipam`;
   - data: `rmnet_core`/`_ctl`/`_shs`/`_perf`/`_offload`/`_wlan`/`_aps`.
   - `sipa*` is the SIA81x9 **speaker amp**, not IPA.
2. **DT:**
   - `remoteproc-mss@04080000`, `qcom,parrot-modem-pas`. Memory regions `mpss_region` 0x8BC00000/0xE600000 + a `shared-dma-pool` (metadata).
   - Supplies: cx/mx at level 0x180 (384). Interconnects `rproc_ddr` + `crypto_ddr`. `qcom,qmp`.
   - IRQs: wdog SPI 0x108 (GSIV 0x128) + SMP2P fatal/ready/handover/stop-ack/shutdown-ack.
   - SMP2P `qcom,smp2p-modem`: `qcom,smem = <435 428>` (in 435 / out 428, same order as ADSP 443/429 and WPSS 617/616), remote-pid 1.
   - GLINK edge `mpss`, IPCC client 2, channels `IPCRTR` and `DS` (DS = AT port, **I**).
   - `qcom,rmtfs_sharedmem` = uio, dynamic, 8 MiB, client-id 1.
3. **Order on a stock boot:**
   - IPA probes first: 3.80 s SMMU CBs; `ipa_fws.mdt` from `/vendor/firmware_mnt/image` at 4.31 s; "IPA FW loaded successfully" 4.88 s. This is PAS 15 (`qcom,ipa_fws` node), carveout `ipa_fw_region` 0x89E00000/0x10000.
   - `rmnet_ipa` is ready at 4.89 s.
   - Then `modem_a` is mounted as vfat on `/vendor/firmware_mnt` (line 4380).
   - MPSS power-up at 8.07 s. `modem.mdt` + bNN from `firmware_mnt/image`. "remote processor … is now up" at **9.96 s (~1.9 s)** (lines 7296-7338, then ~9.96 s).
   - IPA sees MPSS BEFORE/AFTER_POWERUP via its SSR notifier.
4. **Right after "up":**
   - `rmt_storage` gets Open for `/boot/modem_fs1` and `/boot/modem_fs2` and serves reads from an 8 MiB buffer (10.02 s). That is **EFS = modemst1/2 through the AP's rmtfs QMI service**. The modem has no own path to UFS (**I**, consistent with the design).
   - `tftp_server` serves `/vendor/firmware_mnt` (MCFG `modem_pr`) and `persist/rfs/msm/mpss` (init.target.rc sarnv lines).
   - `pd-mapper` serves `modemr.jsn`.
   - `qrtr-ns` runs.
5. **IPA ↔ modem handshake:**
   - "Sending QMI_IPA_INIT_MODEM_DRIVER_REQ_V01" at 10.41 s, response at 10.44 s.
   - Then netmgrd sets up `rmnet_data0` over `rmnet_ipa0` (11.21-11.29 s, QMAP aggregation 32 KiB).
   - Control: QCRIL (`rild -c 2/3`, two slots) → QMI NAS/WDS/UIM/DMS over QRTR. SIM through UIM.
6. **Firmware headers** (`modem_a` image, stock == b37; contents not copied into the repo):
   - `modem.mdt` is 6284 B = ELF32 header/phdrs + **hash segment inside the mdt** (ph30, flags 0x02000000). This is the same layout as `adsp.mdt`, which our UEFI parser already loads (Android also asks for `.b30`/`.b42`).
   - The 29 PT_LOAD segments span **0x8BC00000-0x9A200000 = exactly `mpss_region`**. They link at the region base (relocatable bit set) and end where `adsp_region` 0x9A200000 begins.
   - `ipa_fws.mdt`: 3 segments, 0x6348 B, relocatable → `ipa_fw_region`.
   - `modemr.jsn` is present.

### R.3 Windows side: what exists, what it needs (V unless tagged)
Inspected: lisa repo `AistopGit/windows_oem_xiaomi_lisa` @ main (tree via the public API). Downloaded into `/tmp/modemres2/dl`: `qcipa7280.sys/.inf`, `qcipaext7280.inf`, `qcmbbnetadapter7280.sys/.inf`, `qcmbbnetadapterfilter7280.sys`, `qcsubsys_ext_mpss7280.inf`, `qcremotefs7280.inf`. Only `strings` was run on them; nothing was executed.
- **Control plane = host QBI.**
  - `qcmbbnetadapterfilter7280.sys` (1.1 MB, LowerFilter of the MBB adapter) contains Qualcomm's QBI MBIM service code (`qbi_svc_bc` ×2704, `_sms`, `_msuicc`, `_pb`, `_ussd`, `_stk`, `_voice`, …).
  - It also contains QMI clients (WDS, UIM, WDA, DSD, PDC, CAT) and `ipcr_xport_open` (IPC router = QRTR).
  - So Windows MBBCx → `qcmbbnetadapter7280` (MBIM CIDs) → filter (QBI: MBIM→QMI) → `qcipcrouter7280` → modem QMI services. This settles the 12-03 "not settled" note.
  - QMI is TLV-versioned, so lisa's Kodiak host code against Netrani MPSS.DE 3.1.1 is a moderate risk, not a wall (**I**).
- **The adapter hangs off IPA.**
  - `qcmbbnetadapter7280.inf` binds only `IPAB\QCOM0AD7`, a child PDO that `qcipa7280.sys` creates. The child HID and `mbbntad_resources.bin` are set by `qcipaext7280.inf` as registry values under `MBBNTAD_CHILD`.
  - Parent↔child is a private interface: `IPABusPublishInterfaceToChild`, `IpaBusChildEvtIoInternalDeviceControl`, `IPASetupConnection`, plus the QBI `qbi_hc_get_ep_id` "Prod/Cons EP ID" query.
  - Without some driver behind that interface, there is no MBB adapter, so no SIM/SMS UI either.
- **`qcipa7280.sys` cannot drive ruan's IPA.**
  - PDB path `Z:\b\WP\IPAv4\rel\10.8\…` = the IPA **v4** code line, one SoC per build.
  - INF hard-codes `NumPipes 4` + `PipeCfg` (Kodiak endpoint numbers) and `OciMemAddr 0x146A8000`. That address matches ruan's `qcom,additional-mapping`.
  - It loads `ipa_fws.elf` itself (`IPAFirmwareLoadIpaGsiElfImage`, `…ImageAuthAndReset` through qcpil "TREE").
  - Upstream Linux keeps separate register files for v4.11 and v5.0+ (`reg/ipa_reg-v5.0.c`, `gsi_reg-v5.0.c`). v5.2 changes the endpoint/channel numbers (AP_MODEM_TX ep 2/ch 5, AP_MODEM_RX ep 18/ch 9, AP_LAN_RX ep 11, AP_COMMAND_TX ep 9: `data/ipa_data-v5.2.c`, added 2026-04-10, compatible `qcom,milos-ipa`).
  - No binary patch route (**I**).
- **IPA state machine (strings) = what our own driver must reproduce:**
  - INITIALIZE_HW → INIT_MODEM → COMPLETE_QMI_COMM (`IPAQMIClientPopulateInitModemDrvMsg` = Android's `QMI_IPA_INIT_MODEM_DRIVER_REQ`) → MODEM_READY;
  - SSR_MODEM_RESET; GSI channel start/stop; power via PEP (`IPAPowerQueryForPEPInterface`).
  - Upstream's minimal model uses the same 4 AP endpoints (command TX, LAN RX, modem TX/RX). That subset is what a port needs: GSI init, IPA HW config, ipa_fws PAS 15, the QMI exchange, QMAP de/framing (**I**).
- **Other ready parts on ruan:**
  - qcglink7280's hard-coded edge table already has `mpss` host 1 / IPCC client 2 = ruan DT (wifi-port.md §10).
  - `QcTftpKmdf` (installed for Wi-Fi) serves `\rfs\msm\mpss` from the Windows disk, so **persist is never touched**.
  - `qcpdsr` is installed and only needs ruan's `modemr.jsn`.
- **`qcremotefs7280`** opens `/boot/modem_fs1|fs2|fsg|fsc` as raw partitions. Windows does see LU5 as Disk 5 (STATE.md:125, 32 MB, Offline). Whether raw partition access works on an Offline disk is **I**. It **writes** modemst1/2: this is the EFS gate.
- **Not public elsewhere (C/I):**
  - No ARM64 IPA ≥ v5 Windows driver turned up (searches 2026-12-05). Newer Windows Snapdragons (8cx Gen 3, X Elite) use discrete PCIe X55/X62/X65/X72 cards with `qcmbbnetadapter.inf` over MHI (treexy listings), where IPA lives inside the card.
  - So there is nothing to borrow for an integrated IPA v5.2.
- **Lite trims:** `ruan-lite.ps1` disables only DiagTrack, dmwappushservice and SysMain, and sets WSearch to Manual. It does not touch WwanSvc, MBIM, RNDIS or NCM (**V**). Whether the Pro image has WwanSvc enabled: check on the tablet (**I**).

### R.4 Prior art recheck (V: Mu-Silicium Status.md @ e51cd877, WOA-Project SurfaceDuo-Guides main)
- **Windows** "Mobile Data ✅": cepheus/vayu (SM8150), lisa (SM7325, IPA 4.11), surya (SM7150), miatoll (SM7125).
  - All are IPA ≤ 4.11 with a Qualcomm Windows BSP for the same or a sibling die.
- Xiaomi 13 Pro (nuwa, SM8550) and a Galaxy S9 show ✅ under **Linux**, not Windows.
  - nuwa is still useful: mainline Linux (upstream IPA v5.5) gives mobile data on a downstream MPSS, so an upstream-based IPA v5 port can work in principle (**I**).
- Every SM8250+ Windows port shows ❌, and Surface Duo 2 (SM8350) is ⚠️ "Requires Modem Processor Subsystem".

### R.5 Staged plan (no stage runs without the main session; tablet steps only with the user's OK)
**Gate G0 (before ANY modem boot, also the UEFI-only one): EFS backup + explicit user OK.**
- The **user** (or the main session with the user's explicit OK, on the rooted Android) backs up:
  - LU5 `modemst1`, `modemst2`, `fsg`, `fsc`;
  - LU0 `persist`.
- The images go to a private place outside every git repo, with sha256 noted. They are never committed, published or read by agents.
- No agent opens or parses them.
- This is irreplaceable per-device data (IMEI, RF calibration). Without G0 nothing below starts.

**R1 (desk only, no device, decides the integrated route): static RE of the IPA bus ↔ MBB child interface.**
- Work on `qcipa7280.sys` + `qcmbbnetadapter7280.sys` + the filter: find the published interface GUID/size/function table and the internal IOCTL codes on both sides, and what the child calls at D0 (EP-ID query, connection setup, TX/RX buffers).
- Pass = a written interface spec in `research/modem-ipab-if.md`.
- Outcome A: small and data-only → stub bus (M4a) is feasible.
- Outcome B: deep (shared rings, IPA HW pointers) → skip lisa MBB and do our own NetAdapter + user-mode QMI client (M4b-alt).

**M1 (RAM-only UEFI test, after G0): MPSS = PAS 4 from UEFI.**
- One more `RUAN_SUBSYS` entry in RuanTest `WifiWpss.c`, same path as ADSP:
  `{ "mpss", L"FULL_MODEM", "modem", 4, 1, 435, 12000, L"\\image", L"modem", 0x8BC00000, 0xE600000 }`.
  - QMP `load_state modem on`; cx/mx RPMh votes at 384.
  - ADSP worked without its DT `crypto_ddr` vote. MPSS also has `rproc_ddr`, so add the vote only if auth or boot fails (**I**).
  - The 12-03 collision note is **resolved**: PAS metadata now comes from AllocatePages, no fixed 0x8BC00000 scratch (`WifiWpss.c` 966-988). ADSP's 0x9A200000 region is adjacent, not overlapping.
- No Windows: RuanTest logs, then the PMIC "bootloader" mark + reset (full SoC reset stops the modem).
- **EFS-safe by construction:** no rmtfs server exists in UEFI, so the modem cannot write modemst1/2 (R.2 step 4).
- **Pass:**
  - init_image / mem_setup / auth_and_reset rc 0;
  - SMP2P 435 `slave-kernel` ready bit within ~3 s (Android: 1.9 s);
  - GLINK `mpss` SMEM items present.
- **Expected and not a failure:** the fatal bit some seconds later (no rmtfs / pd-mapper / TFTP).
- **Rollback:** reboot. Nothing is written.

**M2 (Windows, after M1): modem alive under Windows, with the ADSP stage-1 lessons applied.**
- ACPI: `AMSS` QCOM0A1C `_STA 0x0F`, wdog GSIV 0x128, `_SUB` IDP07280, same `_DEP` style as ADSP.
- Ext INF from `qcsubsys_ext_mpss7280.inf`:
  - **no ImagePath + `DynamicallyObtainedImageConfig 1`** (the Code 31 cause on ADSP);
  - `UefiLoadedSubsysDetectionStatus 0`, `SubsysUefiLoadedImageAction 1`, `UefiLoadedImageTZProcID 4`;
  - `RPE_RestartingClientList ""` (lisa lists GLINK + IPA); modem restart off; PIL `SubsystemLoad\MODEM` 0x8BC00000/0xE600000;
  - ruan's `modemr.jsn`.
- Install with `pnputil /add-driver … /install` (staging alone left PDSR/PIL unapplied on ADSP).
- No qcremotefs yet.
- **Pass:**
  - AMSS OK, no reload;
  - QRTR lookup lists modem services: WDS 0x01, DMS 0x02, NAS 0x03, UIM 0x0B (**I**: needs a tiny lookup tool on `qsocketipcrum.dll`, or qcipcrouter debug output);
  - Wi-Fi and ADSP unaffected.
- **Expected:** a modem err-fatal without rmtfs. Restart is off, so it stays down until a cold boot.

**M3 (after M2 + user OK for EFS writes): rmtfs.**
- `qcremotefs7280` + `QcSOCPartition` on LU5. First check which `\Device\HarddiskN\PartitionM` it opens (strings/RE, and Offline-disk behaviour).
- **Windows will then write modemst1/2**, and the QBI stack also writes NV items over QMI (`qmap_dfc` strings). So Windows use changes the EFS that Android's cellular uses.
- **Rollback = restore G0 images from Android** (user step).
- **Pass:** the modem stays up for 10 min or more, no fatal.

**M4a (if R1 says A): stub IPAB bus driver.**
- Enumerates `IPAB\QCOM0AD7` with lisa's ext registry values and answers the interface with "no data path".
- Add `qcmbbnetadapter7280` (+filter, `mcfg` from ruan's own `modem_pr` via TFTP or the PDC path).
- **Pass, checked without identifiers:**
  - Settings shows a Cellular page;
  - `netsh mbn show interfaces` read **only** for State/Provider Name/Signal/Data Class (filter the output: it also prints Device Id = IMEI, Subscriber Id and SIM ICCID);
  - an SMS round-trip by hand.
- Keep qcdiag/DPL drivers out (diag logs carry IMEI).

**M4b (data): own IPA v5.2 + GSI KMDF bus driver.**
- Port the upstream subset (4 AP endpoints, ipa_qmi INIT_MODEM_DRIVER, QMAP) for ipa_fws PAS 15 (UEFI can preload it like M1).
- SMMU: UEFI pass-through for SIDs 0x4A0/0x4A2 as for WPSS/ADSP.
- PEP: none, so clocks/ICB come from UEFI votes (**I**).
- It exposes the M4a interface with real TX/RX, or (alt) its own NetAdapter Ethernet-style NIC + a user-mode QMI WDS client.
- **Pass:** a data call up, ping over the cellular interface with Wi-Fi off.
- **Rollback for every Windows stage:** `pnputil /delete-driver` / `sc config … start= disabled` over SSH, plus the last device-proven UEFI image.

### R.6 Comparison
| | Integrated X62 | USB MBIM dongle | Phone tethering |
|---|---|---|---|
| Works today | no | yes, on the powered dock (USB 2.0) | yes (Wi-Fi hotspot or USB RNDIS/NCM on the dock) |
| Own drivers | 1 UEFI entry, INF edits, stub bus, IPA v5.2 driver | none (inbox class driver) | none |
| Effort | M1-M2 1-2 wk; M3+M4a +3-6 wk; M4b +2-4 months | hours + buying a dongle | minutes |
| Risk | EFS writes (G0), Gunyah/SMMU, PEP, ABI drift; months of work | throughput capped by USB 2.0; a dock or OTG power needed | needs a phone |
| Windows cellular UI / SMS | after M4a | yes | no |

### R.7 Smallest first step
**R1: static RE of the `qcipa7280` → `IPAB\QCOM0AD7` child interface (desk only, no device, no rule risk).**
- It decides whether lisa's whole MBB/QBI stack can sit on a ruan IPA shim, or whether data needs a fully own NIC + QMI client.
- The first device step after it is M1. M1 is gated on G0 (user's EFS backup) and the user's explicit OK.
- Meanwhile: for cellular today, use USB tethering or a USB MBIM dongle on the powered dock.

### R.8 Sources (2026-12-05)
- **Local:**
  - `logs/dsu-b2/stock_dmesg.txt` (lines 2970-3003, 3842-3919, 4380, 4506-4922, 7247-7338; timestamps 9.38-11.29 s);
  - `work/analysis-vendor/stock/vendor_a/etc/init/{vendor.qti.rmt_storage.rc,vendor.qti.tftp.rc,ipacm.rc,hw/init.target.rc,hw/init.qcom.rc}`;
  - `stock/info/lsmod.txt`;
  - `macOS/docs/hardware/private/ruan-live.dts` (lines 152-175, 6258-6265, 7083-7088, 7763-7800, 11712-11830);
  - stock `NON-HLOS.bin` `image/modem.mdt`, `ipa_fws.mdt` (headers only);
  - README.md:92; `live-changes/issues/signal-speed.md`;
  - `/DATA/tank/ruan-win/uefi-adsp3/…/RuanTest/WifiWpss.c` (lines 42-52, 966-999, 1278);
  - `/DATA/tank/ruan-win/wifi/e2/qctftpkmdf/QcTftpKmdf.sys` (strings);
  - STATE.md:125; `research/usb-function-rdp.md`; `wifi-prior-art.md`; `adsp-stage1.md`; `wifi-port.md` §7, §10;
  - `ruan-lite.ps1` (pe-INSTALLPRO payload).
- **lisa repo** (raw.githubusercontent.com/AistopGit/windows_oem_xiaomi_lisa/main, tree via api.github.com): the INFs and .sys files listed in R.3.
- **Upstream Linux** (raw.githubusercontent.com/torvalds/linux/master): `drivers/net/ipa/ipa_main.c` (compatibles), `data/` and `reg/` listings, `data/ipa_data-v5.2.c` (commit "net: ipa: add IPA v5.2 configuration data", 2026-04-10).
- **Status pages:** Mu-Silicium `Status.md` (local clone e51cd877); WOA-Project `SurfaceDuo-Guides` `Status-SurfaceDuo1.md` / `-2.md` (main, fetched 2026-12-05).
- **Search only (C):**
  - [treexy MBB NetAdapter listings](https://treexy.com/products/driver-fusion/database/network-adapters/qualcomm/mbb-netadapter/)
  - [Dell DW5932e X62](https://treexy.com/products/driver-fusion/database/network-adapters/dell/dw5932e-snapdragon-x62-5g/)
  - [Microsoft X65 NTAD](https://treexy.com/products/driver-fusion/database/network-adapters/microsoft/snapdragon-x65-5g-modem-rf-ntad/)
  - [Microsoft Windows Arm PCs FAQ](https://support.microsoft.com/windows/477f51df-2e3b-f68f-31b0-06f5e4f8ebb5)
