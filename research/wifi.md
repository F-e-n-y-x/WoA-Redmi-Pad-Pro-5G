# Wi-Fi (WCN6750 via WPSS) under Windows on ruan: feasibility + plan

2026-12-03, research only. No tablet use, no builds. Tags: **V** = read in a file or a primary source here, **I** = inference.
Raw fetches (lisa INFs, decompiled lisa DSDT) were in /tmp/wifires, not kept.

## TL;DR
- Only one Windows port runs WCN6750 Wi-Fi: **lisa** (SM7325 Kodiak). It does that with Qualcomm's **7c+ Gen 3 (SC7280) laptop drivers** and lisa's own Android WPSS image. **V**
- ruan's ACPI side maps 1:1 onto lisa's (same IRQ numbers, same MSA size). The **drivers** are the problem: Kodiak's PEP, the SMMU under Gunyah, and a newer WPSS firmware branch. **V/I**
- Honest estimate: Kodiak-driver reuse is **weeks to months, with low odds**, gated on PEP. A custom ath11k-style driver would take **months**. For RDP, **USB Ethernet is hours once USB host works** (`uefi-usb.img` is built, not yet tested).

## 1. Who runs WCN6750 on Windows
| Device | SoC | Wi-Fi | How |
|---|---|---|---|
| Xiaomi 11 Lite 5G NE `lisa` | SM7325 Kodiak | **OK** (Silicium device table, see ecosystem.md) **V** | github.com/AistopGit/windows_oem_xiaomi_lisa, built from SC7280 reference drivers **V** |
| 7c+ Gen 3 laptops / QCS6490 IoT | SC7280 / QCS6490 | OK (OEM) | `qcwlan7280.inf`, `qcsubsys7280.inf`; later `qcsubsys6490.inf` (2025-10). Third-party catalog listing (treexy) **V-listing** |
| Xiaomi Pad 7 `uke` | SM7675 | **none** | no driver **V** (uke README) |
| Radxa Q6A (QCS6490, official) | Kodiak | not in preview | **V** (article) |
Nobody has shown WCN6750 Wi-Fi on Windows on a non-Kodiak SoC.

## 2. Driver chain (from lisa's INFs, V)
| Role | INF / .sys | ACPI HID |
|---|---|---|
| SCM (TrustZone calls, PAS) | `qcscm.inf` / qcscm.sys | `QCOM04DD` (`SCM0`) |
| SecApp | `qcsecapp.inf` | `QCOM0AE3` |
| PIL (Hexagon loader) | `qcpil.inf` + `qcpilEXT7280.inf` (+ `qcpilfilterext`) | `QCOM06E0` (`PILC`), RPEN `QCOM06E1` |
| IPCC mailbox | `qcipcc7280.inf` | `QCOM06C2` |
| GLINK / SMP2P | `qcglink7280.inf` (registry: SMP2P WPSS Host 0xD, IPCC client 0x18) | `QCOM0A84` (`GLNK`) |
| IPC router (QRTR) | `qcipcrouter7280.inf` | `QCOM0A0D` (`IPC0`) |
| SMMU | `qcsmmu7280.inf` | `QCOM0A09` (`MMU0`/`MMU1`) |
| PEP (clocks/rails/ICB) | `qcpep.wd7280.inf` | `QCOM0A17` (`PEP0`) |
| Subsystems (+ QSM `QCOM0A1E`, SSDD `QCOM0A20`, PDSR, TFTP) | `qcsubsys7280.inf` + `qcsubsys_ext_wpss7280.inf` | **WPSS `QCOM0AE2`** |
| WLAN (WiFiCx) | `qcwlan7280.inf` + `qcwlan_ext_wpss7280.inf` | child **`WPSS\VEN_QCOM&DEV_0A28`**, created by qcsubsys from the registry (`_HID QCOM0A28`, object `QWLN`) |
- The ext INFs bind only on `ACPI\VEN_QCOM&DEV_xxxx&SUBSYS_{IDP07280,CRD07280,...}`. lisa sets `Name(PSUB,"IDP07280")` + `Alias(\_SB.PSUB,_SUB)`. ruan's DSDT must do the same, or the extensions (WPSS children, firmware paths) never apply. **V**
- `qcwlan7280.inf` copies `wpss.mbn`, `bdwlan.elf`, `regdb.bin` (+ `qdss_trace_config.bin`) to `%13%` (DriverStore). The subsystem ext also wants `RWPS.bin`. **V**
- `qcsubsys_ext_wpss7280` interfaces: TFTP, PIL_TZ (TrustZone PAS), GLINK. **V**

## 3. ACPI devices + resources: lisa → ruan
lisa `DSDT.aml` (Project-Silicium/Silicium-ACPI Platforms/Xiaomi/lisa) decompiled. ruan values from `macOS/docs/hardware/private/ruan-live.dts`.
| Item | lisa (Kodiak) | ruan (Parrot) | |
|---|---|---|---|
| `WPSS` `_CRS` | Interrupt 0x26B (edge) | wpss `wdog` SPI 0x24B → GSIV **0x26B** (identical) | V |
| `WPSS._DEP` | PEP0, PILC, GLNK, IPC0, RPEN, SSDD, TFTP, PDSR | same set needed | V |
| `QWLN` MSI | Mem 0x17A10040/0x10 (Kodiak GICD+0x10040) | wcn6750 `msi_addr` **0x17210040** (GICD 0x17200000 + 0x10040) | V |
| `QWLN` MSA | Mem 0x80C00000/0xC00000 | `wlan_fw_region` **0x82A00000/0xC00000** | V |
| `QWLN` IRQs | 0x320… (32 edge) | wcn6750 SPIs 0x300–0x31F → GSIV **0x320–0x33F** | V |
| `QWLN._DEP` / `_PRR` | PEP0, MMU0, IPC0; reset `WRST` power resource; PEP0 `WBRC` package for QWLN | needs a Parrot PEP or a stub | V/I |
| WPSS carveout / PAS | (in PIL/PEP data) | `wpss_region` 0x85300000/0x1900000, `qcom,parrot-wpss-pas`, PAS id 6 (sc7280 upstream) | V/I |
| GLINK/SMP2P | Host 13, IPCC client 24 | DT: remote-pid 0xD, IPCC 0x18 signals 0/2, SMEM items 617/616 | V |
| SMMU stream | (IORT/MMU0) | apps SMMU SID **0x1C00** (mask 1), `dma-coherent`, IOVA pool 0xA0000000+0x10000000 | V |
| WLAN enable / rails | via PEP + TLMM | WL_EN TLMM GPIO 36 (base 0xF100000), vdd-cx-mx s7b, 1.8-xo, 1.3-rfa (RPMh) | V |
So the table translation is mechanical. The driver binaries are what decides this.

## 4. Firmware (V)
- ruan: modem_a FAT `NON-HLOS.bin` (`/vendor/firmware_mnt` on Android). Example: `work/release/OneUI8.5-ruan-v2.5-b40-20261110/images/NON-HLOS.bin`, folder `image/qca6750/`:
  - `wpss.mdt` + `wpss.b00–b10, b12` (split), `wpss.qdb`, `Data.msc`
  - `bdwlan.elf` + `bdwlan.e01–e17`, Xiaomi region BDFs `bd83u{in,gl,cn,ce,fcc,jp}.elf`
  - `regdb.bin`, `regdb_6g.bin`
- Version: **`WLAN.MSL.2.0-01183-QCAMSLSWPLZ-1`**, signed with the Xiaomi secure-boot chain ("Generated Xiaomi Root CA", "Xiaomi Attestation CA").
- lisa's Windows package ships **its own Android WPSS image** as `wpss.mbn` (7.6 MB): **`WLAN.MSL.1.0.1-01277-QCAMSLSWCBT-1`**, Xiaomi-signed. So qcwlan7280 works with an OEM Android WPSS image **of the 1.0.1 branch** (V). ruan's is **2.0**: a newer branch, with a QMI-WLFW/WMI/HTT ABI difference possible (I, main firmware risk).
- Windows wants one flat `wpss.mbn`: merge mdt + bNN into one ELF (pil-squasher style, as lisa's file is). BDF: `bd83uin.elf` (India unit) or `bdwlan.elf`, renamed `bdwlan.elf`. Signing: only ruan's own image will authenticate in TZ; lisa's or linux-firmware's will not. `.cat` mismatch is OK with testsigning on.
- WCN6750 does **not** use `amss.bin`/`m3.bin` (macOS/docs/research/wifi/plan.md). **V**

## 5. PAS / TrustZone under Gunyah
- **V (ruan, macOS port):** SCM PAS from an EL1 guest under ruan's Gunyah works. The A710 zap shader (PAS 13) loaded. Lessons:
  - `is_supported` returned 0, but the calls still worked.
  - Load segments must be written **before** init_image/mem_setup. Writing after mem_setup reset the SoC.
  - init_image **failed with an SHM bridge**.
- **V (asteroids, SM7635 under Gunyah):** WPSS PAS 6 + GLINK + QRTR + ath11k Wi-Fi works on UniXNU.
- **I:** PAS 6 for WPSS on ruan specifically has never been tried.
- **I (risk):** we do not know how `qcscm.sys`/`qcpil.sys` order the PAS steps, and whether they use an SHM bridge. Either could fail or reset the SoC, where our own hand-ordered code works.
- Kodiak laptops run Qualcomm's hypervisor, not this Gunyah build with its SMMU/stage-2 rules.

## 6. Blockers, ranked
1. **PEP.** `qcpep7280` has Kodiak's clock, RPMh and ICB tables, and PEP0 owns QWLN power and reset (`WBRC`, `_PRR`). No SM7435 PEP exists (ecosystem.md). Options:
   - Port a PEP (pipa-style, weeks).
   - A stub PEP, with the WCN rails, XO and WL_EN powered from UEFI before ExitBootServices (I).
2. **SMMU under Gunyah.** `qcsmmu7280` programs the apps SMMU directly. Our macOS work found that Gunyah traps it (only plain LDR/STR survive), so expect SError/reset risk. Fallback: a bypass bank for SID 0x1C00 set in UEFI (sheng `SmmuBypass` trick), which makes the IOVA = PA. **I**
3. **SoC-ID / platform gates** in the Kodiak .sys files (qcpep, qcsubsys, qcscm, qcwlan). Unchecked. **I**
4. **Firmware branch** MSL.2.0 vs the driver's MSL.1.0.1 expectations. **I**
5. The rest of the stack (IPCC, GLINK, SMEM, QMP/AOSS) on Parrot: register offsets are in ACPI or registry, so it is probably portable. **I**

## 7. Minimum set for a WLAN adapter (target)
1. DSDT: `PSUB "IDP07280"` with `_SUB` aliases.
2. Devices: SCM0, PILC+RPEN, IPCC, GLNK, IPC0, MMU0 (or none plus bypass), PEP0 (stub or port), SSDD/QSM/TFTP/PDSR (subsys helpers), `WPSS` with child resources as in section 3.
3. Drivers from lisa's repo:
   - qcscm, qcpil (+ext), qcipcc7280, qcglink7280, qcipcrouter7280
   - qcsmmu7280 (if not bypassed)
   - qcsubsys7280 + ext_wpss, qcwlan7280 + ext_wpss
4. Firmware: ruan's merged `wpss.mbn` + `bdwlan.elf` + `regdb.bin`.
Pass = Device Manager shows "Qualcomm WCN6750 Wi-Fi 6E WiFiCx Network Adapter" without a code, then `netsh wlan show networks`.

## 8. Cheaper network for RDP
| Option | Depends on | Notes |
|---|---|---|
| **USB-C hub + USB Ethernet** (recommended) | USB host in Windows: dwc3 in host mode at ExitBootServices + `USB0` PNP0D10 (`uefi-usb.img`, built, untested, input.md), VBUS from a **self-powered hub** | Use an inbox-driver NIC. CDC-NCM uses UsbNcm; ASIX/Realtek dongles may need ARM64 vendor drivers (Realtek publishes them). **I** |
| USB tethering from a phone | same USB host | Android RNDIS → inbox RNDIS host driver, or NCM tethering → UsbNcm. ARM64 inbox status **I** |
| Wi-Fi via a USB dongle | same USB host | Needs an ARM64 driver for the dongle chip. Some MediaTek/Realtek chips have one. **I** |
| Tablet as a USB *device* (current dwc3 mode) | Windows USB function stack (UFX + Synopsys) plus a network function driver | Not shipped on desktop Windows 11. Not recommended. **I** |
- **Risk:** in forced host mode, with no role switch or PD driver, the tablet probably **will not charge** through the hub. Long RDP sessions drain the battery. **I**
- IoT Enterprise LTSC can act as an RDP host. Enable it offline in the hive or with unattend (fDenyTSConnections=0, firewall rule).

## 9. First 3 experiments (cheapest first)
1. **USB Ethernet → RDP.** `fastboot boot uefi-usb.img`, self-powered hub with a keyboard and a CDC-NCM or RTL8153 dongle, zima cable unplugged.
   - Pass: xHCI appears in Device Manager, the NIC gets DHCP, and `mstsc` from the PC connects.
   - This also gives keyboard and network for every later Wi-Fi test.
2. **RAM-only WPSS PAS 6 boot from RuanTest (UEFI, no Windows driver).**
   - Port the PAS order from `macOS/.../RuanWifiWpss.cpp`: segments first, then init_image, mem_setup, auth_and_reset. No SHM bridge.
   - Firmware is read from modem_a over FAT.
   - Pass: the SMP2P "ready" bit / IPCC signal from WPSS, logged to the RuanTest console.
   - This settles Gunyah + TZ + the Xiaomi signature for HLOS-loaded WPSS without touching Windows.
3. **Static check, then a Windows enumeration test.**
   - Disassemble qcpep7280, qcscm, qcsubsys7280 and qcwlan7280 for SoC-ID checks (`SOCID`, chip-info SMEM 137, "7280"/"kodiak" strings) and SHM-bridge use.
   - Then one RAM-only boot: DSDT with SCM0/PILC/IPCC/GLNK/IPC0/WPSS (PEP stub, SMMU bypass), drivers injected, `pnputil /enum-devices /problem` read by camera. Codes tell which layer stops.

## Sources
- AistopGit/windows_oem_xiaomi_lisa (INF tree, `qcwlan7280.inf`, `qcsubsys_ext_wpss7280.inf`, `wpss.mbn`), read via `gh api` 2026-12-03
- Project-Silicium/Silicium-ACPI `Platforms/Xiaomi/lisa/DSDT.aml` (decompiled with iasl)
- treexy driver listings: "WCN6750 Wi-Fi 6E WiFiCx Network Adapter" (`qcwlan7280.inf`, `WPSS\VEN_QCOM&DEV_0A28`), "Wireless Processor Subsystem" (`qcsubsys7280/6490.inf`, `ACPI\QCOM0AE2`)
- kernel.org `qcom,sc7280-wpss-pil.yaml`; Qualcomm FastConnect 6700 = WCN6750 product brief
- local: `macOS/docs/research/wifi/plan.md`, `wifi/port/README.md`, `windows/research/ecosystem.md`, `input.md`, ruan-live.dts lines 116-131, 6394-6442, 7807-7840, 26315-26360
