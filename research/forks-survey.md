# Forks and related projects: what ruan can reuse (2026-12-04)

Research only. No device, no build, no commit. Builds on `ecosystem.md`, `wifi-prior-art.md`, `adsp-route.md`, `gpu.md`, `sleep-pep.md` and `brightness-native.md`, and does not repeat them.
Tags: **V** = read here in a file, diff or source. **C** = a project's own claim (README or status table), not re-checked. **I** = inference.
Downloads (untrusted, never executed): `/DATA/tank/ruan-win/research-src/forks-survey-20261204/`. It holds `forks.tsv` and `cmp/*.json` (each Mu-Silicium fork compared with upstream), `summary.tsv`, `rocknix/` (the SM6450 DTS plus 37 kernel patches and the Mesa A710 patch) and `oneplus-open/` (the GLINK/battery/EPSS sources).

## 0. Answer in five lines
1. **No fork of Mu-Silicium or Silicium-ACPI adds ruan, Netrani ACPI tables, a PEP, battery/PD or GPU** (V: 229 pushed Mu-Silicium forks diffed against upstream main; Silicium-ACPI: upstream tree + the 4 most recently pushed forks). Upstream garnet still says "Windows Boot ❌" (V, Status.md). We remain the only Windows-on-SM7435 effort found.
2. **Best Windows-side find: `kevinshroff/oneplus-open-windows` (SM8550).** Its MIT files include:
   - a raw-SMEM GLINK client that talks battmgr to the ADSP on `PMIC_RTR_ADSP_APPS` with no Qualcomm GLINK stack;
   - a battc battery miniclass;
   - an EPSS CPU-DVFS driver plus governor;
   - a Mesa Turnip WDDM backend.
   All four map onto open ruan items: battery via ADSP (A3/A3b), charging, DVFS without a PEP, and GPU.
3. **Best same-die find: ROCKNIX `devices/SM6450` (SM6450 is the same parrot die as SM7435).** It is a mainline Linux port with:
   - GCC, dispcc, gpucc, pinctrl, interconnect, rpmhpd, PAS (ADSP/CDSP/WPSS), pd-mapper, SMMU, DPU, UFS and an **Adreno 710 catalog**;
   - **ucsi_glink and qcom_battmgr patched for the parrot ADSP** (merged into the distro; "works" = I, the PR has no test notes);
   - a **Mesa FD710** device entry.
   It is a register and protocol fact source for the PEP, GPU and UCSI work.
4. **SM7435 mainline also exists:** `garnet-linux/linux` (Linux 7.4 + garnet DTS: UFS, USB, WLAN, A710 GMU comes up). `sitsirK/garnet-arch` documents a **display-GDSC hard reset** that applies to any Windows display/GPU driver on ruan.
5. **Negative result:** no project found runs **powered dock + charging + DR_Swap via pmic_glink/UCSI on Windows**.
   - OnePlus Open has charging but USB host ❌.
   - Fold3 docks through Samsung's MAX77705, which has no PM7250B equivalent.
   - lisa/a52s (`adsp-route.md`) are still the only Qualcomm-stack precedents.

## 1. Table (ranked by usefulness for ruan)

| # | Project / URL | SoC / device | What works (their claim unless V) | What ruan can reuse | Licence | Evidence |
|---|---|---|---|---|---|---|
| 1 | [kevinshroff/oneplus-open-windows](https://github.com/kevinshroff/oneplus-open-windows) | SM8550 (Kalama), OnePlus Open, Adreno 740, WCN7850 | Win 11 from UFS, touch, Wi-Fi, **GPU-accelerated DWM (A740 WDDM bridge + Turnip Vulkan 1.3/Zink/DXVK)**, **battery %**, **charging with 3 A PD input limit**, EPSS CPU governor, brightness. Not working: USB host, BT, audio, suspend (C) | See §2. **(a) `drivers/charger/OpenChargerKeeper/source/glink_core.c` + `smem-select.h` + `charger_codec.*` + `driver.c`** (MIT): a polled GLINK client over the SMEM AP↔ADSP partition (host 0/2) with an IPCC doorbell. It opens `PMIC_RTR_ADSP_APPS`, sends battmgr GET/SET (USB_PROPERTY_GET 0x32, USB_PROPERTY_SET prop 5 = input current limit, prop 24 = charge enable, FV). That is ruan's A3 without qcipcc/qcglink/qcabd/qcpmicglink. **(b) `drivers/power/OpenBattery/open_battery.c`** (MIT): a battc miniclass, a template for ruanbatt reporting ADSP values. **(c) `drivers/power/OpenCpuPerf/open_cpu_perf.c` + `open_cpu_gov.c`** (MIT): EPSS DVFS, see row 1b. **(d) `drivers/gpu/turnip-wddm/tu_knl_wddm.cc` + `topazgpu_wdm.c` + `gpu-a740-kmd-G741/source/a740_hal.c`, `a740_power.c`** (MIT): Turnip↔WDM/WDDM escape backend and A7xx HAL | Per file. MIT on the files named here, incl. `open_panel_bl.c` (V, SPDX lines read). **`ddi.c` has no notice → not licensed** (LICENSING.md: unlabelled files are not licensed for reuse) | V: README, LICENSING.md, OpenChargerKeeper README, SPDX headers, driver.c L270-300 (SMEM TOC 0x81eff000 = their SMEM base ~0x81d00000 + 0x1FF000; AP/ADSP partition 0x81e9f000/0x60000; IPCC 0x408000+0x0C, doorbell word 0x30000) |
| 1b | same repo, `drivers/power/OpenCpuPerf` | SM8550 EPSS | Idle 307/499/595 MHz, load 1228/2707/2956 MHz, live 2026-11-25 (C) | **CPU DVFS without a PEP.** ruan's DT has `qcom,cpufreq-hw-epss` with reg `0x17d91000`, `0x17d92000` (V, ruan-live.dts L6716). That is two domains where SM8550 has three. Register offsets 0x0/0x20/0xB0/0x100/0x200/0x320 equal Linux `epss_soc_data` (V, torvalds qcom-cpufreq-hw.c L415-425). Port = drop domain 2 + ruan's LUT read at runtime (I). Fills the "no DVFS" gap in sleep-pep.md §3 | MIT | V |
| 2 | [ROCKNIX/distribution `projects/ROCKNIX/devices/SM6450`](https://github.com/ROCKNIX/distribution/tree/next/projects/ROCKNIX/devices/SM6450) (PR #3476, merged 2026-10-09; author sunshineinabox) | **SM6450 = parrot/netrani, same die as SM7435** (dtsi header: "SM6450 / SM7435 / SG6150", V). TrimUI Brick Hammer Pro U (TG4070) | Mainline Linux gaming-handheld image with freedreno GPU (`GRAPHIC_DRIVERS=freedreno`), ADSP/CDSP/WPSS, UFS, USB-C via pmic_glink, audio, CPU OPP/throttling (C for "works"; V for code) | **Register and protocol facts, not code to paste** (GPL). (a) `0002/0003/0004` GCC/dispcc/gpucc tables + `0006` interconnect + `0007` rpmhpd + `0015` rpmh clocks: the data a parrot QualcommPEP port needs (sleep-pep.md §2). (b) `0012` **Adreno 710 catalog**: HWCG list, protect list, chip id 0x07010000, 512K GMEM, "the A730 crash-dump register list hangs the bus on this GPU" (V). Plus Mesa `0001-freedreno-add-a710-chip-id.patch`: FD710 raw magic regs from the blob (V). Both are needed for Turnip on A710. (c) `0016` **ucsi_glink: `qcom,sm6450-pmic-glink` uses `quirk_sm8450` (UCSI_DELAY_DEVICE_PDOS)** (V). That is the parrot ADSP UCSI behaviour for A4/UcmUcsiCx. (d) `0051/0052` battmgr USB input-current-limit set and adapter type are patched into the **sm8350 (property) variant table** (V), so the parrot ADSP speaks the property dialect (I, strong). That answers adsp-route.md's A3 dialect question for the SoC family. (e) `0009` pd-mapper: sm6450 domains adsp audio/root/**charger_pd**/sensor + cdsp root (V). (f) `0008` PAS: ADSP proxy PDs `lcx`,`lmx`, load_state "adsp", ssr "lpass" (V). (g) `0019` DPU: stop the INTF timing engine left on by the bootloader before reset (pattern for ruandisplay) | Kernel patches GPL-2.0 (I, kernel); `sm6450.dtsi` BSD-3-Clause (V SPDX); Mesa patch → Mesa MIT (I); repo NOASSERTION | V: dtsi, trimui dts L191-220, patches 0008/0009/0012/0016/0051/0052/0063, PR #3476, commit log 2026-10-02..11-22 |
| 3 | [garnet-linux/linux](https://github.com/garnet-linux/linux) (+ [garnet-linux/pmaports](https://github.com/garnet-linux/pmaports), fork of Mu-Silicium) | SM7435, Redmi Note 13 Pro 5G / POCO X6 (garnet) | Mainline 7.4 based: SM7435 dts, dwc3 USB networking, UFS, WLAN, FocalTech touch, panel WIP, **gpucc + minimal SM7435 interconnect + "adreno 710 comes up"** (2026-11-13). pmOS packages `linux-xiaomi-garnet`, `firmware-xiaomi-garnet`, `silicium-xiaomi-garnet` (C, commit titles) | SM7435-specific DT nodes for gpucc/GMU/SMMU (22 context IRQs), GPU interconnect path, "gx gdsc no-op" trick, as a cross-check for ruangpu step 2-4 (I). Less complete than ROCKNIX for PMIC/USB-C | GPL-2.0 (kernel) | V: commit log; files not read |
| 4 | [sitsirK/garnet-arch](https://github.com/sitsirK/garnet-arch) (unmaintained since 2026-07) | SM7435 garnet, LineageOS 5.10 kernel booted from Mu-Silicium | Arch + sway on efifb/simpledrm, Wi-Fi (qcacld), **Turnip on KGSL A710 + Zink GL 4.6**, Goodix SPI touch, USB host needs powered hub (C) | **Hazard fact for every Windows display/GPU driver** (V, scripts/03): the gdsc driver read-modify-writes the GDSCR of the *live* display GDSC (disp_cc/cam_cc/gpu_cc/video_cc; nodes adf4004 af09000 af0b000 3d99108 3d9905c aaf81a4 aaf5004). That collapses MDSS, the NoC hangs, the secure watchdog fires and the **PMIC cold-resets about 11 s later**. ruangpu/ruandisplay must never touch the MDSS GDSC while the GOP scans out. A gpu_cc GDSC needs care (I: same addresses on ruan, same SoC). Also extcon-fake-vbus | GPL-3.0 | V: README, script 03 |
| 5 | [agcarbajo/Port-Windows-11-Galaxy-Z-Fold3](https://github.com/agcarbajo/Port-Windows-11-Galaxy-Z-Fold3) | SM8350 (Lahaina), Adreno 660 | Own **WDDM Adreno 660 driver + Mesa D3D9-12/Vulkan/GL**, **USB-C DisplayPort Alt Mode** (extend/hot-plug), battery, charging partial, Wi-Fi/BT/5G (C) | **Reference only.** GMU/HFI/ZAP bring-up and DP AUX/PHY/link-training structure (`drivers/src/q2qa660/q2q_wddm_dp_*`), useful for gpu.md Stage 3 and A6. Battery/VBUS use Samsung MAX77705 over I2C, which does not apply to PM7250B/ADSP | **None** at repo level (only `q2q_stm_spi/` and the helper app carry LICENSE files) → read, don't copy | V: README, tree, q2qbatt.c header, q2qa660 README |
| 6 | [MakrSas/topaz-woa](https://github.com/MakrSas/topaz-woa) (already cited in brightness-native.md) | SM6225, Adreno 610 | WDDM + Mesa D3D bridge, the ancestor of the Fold3 and OnePlus GPU drivers (C) | Nothing new beyond brightness-native.md | None | V (metadata) |
| 7 | [FerrisMind/nabu-charger](https://github.com/FerrisMind/nabu-charger) | SM8150 nabu, PM8150B + LN8000 pump | QC fast charge on Windows; PD charging still ⚠️ (C) | Low. On nabu the AP reads PMIC APSD itself. On ruan the ADSP owns charging (adsp-route.md), so only its `docs/FINDINGS.md` method (measure before claiming) carries over | GPL-2.0 | V: README |
| 8 | Mu-Silicium forks touching SM7435: [JosephMontfort/Mu-Silicium](https://github.com/JosephMontfort/Mu-Silicium), [garnet-linux/Mu-Silicium](https://github.com/garnet-linux/Mu-Silicium), [thegreatbbd94-ux/Mu-Silicium](https://github.com/thegreatbbd94-ux/Mu-Silicium) | garnet (SM7435); Moto g57 power `mumba` (NetraniPkg) | garnet: extra reserved regions, Kernel region MEM_RES, boot image v4, payload_base 0xA8000000, XnuLoader; garnet-linux: "Fix Synchronous Exception when booting linux" (drop CPU Vectors); mumba: new Netrani device + a `NetraniPkg.dsc.inc` change (V, diffs) | **Nothing new.** ruanPkg MemoryMapLib already has every garnet addition (HYP, TME, XBL Log, CPUCP FW, Global Sync, TZ STATS, TAGS, QTEE, TZApps Front) and WLAN FW at ruan's own 0x82A00000/**0xC00000** (garnet: 0x300000) (V, `/DATA/tank/ruan-win/uefi-ruan/.../MemoryMapLib.c` L9-42). mumba's NetraniPkg change was not inspected | BSD-2-Clause-Patent | V |
| 9 | [ximiyad123/ubports-garnet](https://github.com/ximiyad123/ubports-garnet) | SM7435 garnet, Halium (Android kernel + blobs) | Wi-Fi, BT, battery + fast charge, telephony, camera, audio (C) | None for Windows (all through Android HALs) | none stated | V: README |
| 10 | Silicium-ACPI forks; [aliss32/woa-spacewar](https://github.com/aliss32/woa-spacewar) | various; SM7325 Nothing Phone 1 | spacewar: "hangs on Nothing logo", untested (C) | None. No Silicium-ACPI fork has Netrani/parrot tables (V, the 4 newest diffed + upstream tree) | GPL-3.0 (spacewar) | V |

## 2. How the reusable pieces map onto ruan's open items

**Battery % and charging through the ADSP (adsp-route.md A3/A3b). OnePlus Open GLINK client, MIT.**
- What it does (V, driver.c):
  - maps the SMEM TOC;
  - picks the partition with hosts 0/2 (AP/ADSP);
  - finds the GLINK FIFO descriptors;
  - polls RX and writes TX;
  - rings the IPCC doorbell.
- The ruan values to substitute come from ruan-live.dts:
  - SMEM base `0x80900000`/0x200000 (L98, V), so the TOC is at `0x80AFF000` (base + 0x1FF000, I).
    OnePlus maps `0x81eff000` (TOC) and `0x81e9f000` (their AP/ADSP *partition*; their base is about 0x81d00000).
  - **driver.c hard-codes OnePlus's layout:** it refuses to start (admission 1004/1005) unless the TOC lists exactly 2 partitions and the
    AP/ADSP one sits at offset 0x19f000, size 0x60000 (V, L276-280). ruan's SMEM also has modem/CDSP/WPSS partitions,
    so those checks must be relaxed to "find hosts 0/2 in the TOC". Only then is the offset truly read at run time.
  - IPCC `0xED18000` (L6222, V), not `0x408000`. The doorbell word stays **`0x30000`**: ruan's ADSP glink-edge has
    `mboxes = <ipcc 3 0>` = IPCC_CLIENT_LPASS / signal GLINK (V, L7649). SM6450 mainline uses the same pair (V, sm6450.dtsi L1319).
- Preconditions:
  - The ADSP must already run. OnePlus' own boot firmware brings it up (C). For ruan that is our A1/A2 UEFI ADSP boot.
  - **One owner per GLINK edge (I).** If E2b's Qualcomm qcglink also opens the ADSP edge, the raw client and qcglink would fight. So pick one: the raw client for ADSP, qcglink for WPSS only.
- **Interrupt risk (I):** the raw client polls, so the ADSP→APPS GLINK IPCC signal must stay masked. wifi-port.md §13 showed a
  pending, unhandled interrupt (SPI 229) hangs things. If the UEFI ADSP boot or the patched qcipcc leaves that signal enabled with no
  handler, expect the same failure.
- OnePlus caveat: their ADSP battery fields return placeholders **50 % / 25 °C / 4.0 V** because their gauges are I2C chips. A3b should test for exactly that signature before trusting ADSP numbers. ruan's gauge is the PM7250B QG behind the ADSP, so real values are expected (I).
- Protocol dialect: ROCKNIX's parrot battmgr patches live in the **sm8350 property table** (opcodes 0x30-0x35, V). OnePlus uses the same opcodes (0x32 GET, prop 5 and prop 24 SET; V). Expect property dialect on ruan (I, strong).

**USB-C dock / DR_Swap (A4).** Nothing on Windows to copy. Two hard facts help:
- ROCKNIX `0016`: the parrot pmic_glink needs `UCSI_DELAY_DEVICE_PDOS` (the sm8450 quirk). An own UCSI client or the in-box UcmUcsiCx path should not read partner PDOs right after connect (I from the quirk's meaning).
- Linux `ucsi_dr_swap()` (usb-dock.md §1b) is the request to send.

**CPU DVFS without a PEP.**
- Use OpenCpuPerf/OpenCpuGov (MIT) for ruan's two EPSS domains (CPU0-3 A55, CPU4-7 A78; I from the two reg entries).
- No PEP needed: it only writes `perf_state` 0x320 per domain.
- Low risk, cheap win for heat and speed (I).

**GPU (gpu.md Stage 3).**
- The stack OnePlus proved on A740 is a WDM/WDDM KMD with an escape channel (`topazgpu_wdm.c`, MIT), with Mesa Turnip on top through `tu_knl_wddm.cc` (MIT, 6 Windows fixes listed in their README).
- For A710 add:
  - ROCKNIX's Mesa FD710 entry;
  - kernel catalog facts (HWCG, protect list, skip the A730 snapshot list);
  - ruangpu's existing GMU/CP bring-up (gpu-windows-step1.md).
- A740 is gen7_2 and A710 is gen7_3 "A730-derived gen1" (ROCKNIX, V). So GMU/HFI details differ and OnePlus' A740 HAL is a structural reference, not a drop-in (I).
- Fold3 A660 sources: reference only (no licence).

**Display/GPU safety.** Never RMW the MDSS (or a live GPU) GDSC while the GOP scans out: PMIC cold reset about 11 s later (garnet-arch, V). All 7 GDSC unit addresses (adf4004 af09000 af0b000 3d99108 3d9905c aaf81a4 aaf5004) exist in ruan-live.dts too (V, grep). Stop the INTF timing engine before any DPU reset (ROCKNIX 0019).

**Native backlight.**
- OnePlus `drivers/display/OpenPanelBl/open_panel_bl.c` (MIT, V) drives the Windows brightness slider with DCS 0x51 to a command-mode OLED through MDP/DSI.
- Fold3 does brightness inside its WDDM driver (`q2q_wddm_brightness3_covbr.inc`, no licence).
- ruan's backlight is **two SY7758 over I2C** (buttons-backlight.md §2, V), not DCS. So OpenPanelBl is structure-only.
- Our KMDOD route (brightness-native.md (a), `ruandisplay` → `ruanbacklight`) stays the plan. Nothing found replaces it.

## 3. Not checked
- postmarketOS wiki page "Qualcomm Snapdragon 6 Gen 1/7s Gen 2 (SM6450/SM7435)": it lists xiaomi-dizi and xiaomi-garnet (C, search snippet). Fetch was blocked (redirect to wiki.nura.eco, Anubis). gitlab.postmarketos.org API blocked the same way.
- Not read file-by-file: garnet-linux/linux DTS and patches; the mumba `NetraniPkg.dsc.inc` diff; Mu-Silicium forks' non-default branches (only default branches were diffed, 229 forks with pushes after creation).
- WOA-Project `mu_*` and Project-Aloha forks were not enumerated. ecosystem.md found no SM7435 there, and code search for `NetraniPkg` shows only Mu-Silicium copies, iOS/macOS ports and UEFI-only forks.
- GitHub code search hit its rate limit (the queries `EPSS KMDF` and `cpufreq-hw-epss windows` did not complete).
- No LKML SM7435/SM6450 series found. A 2025-07 thread only discussed naming (sm7435 vs parrot).
- Whether ROCKNIX's battery/UCSI actually works on the TrimUI: the PR body has no test notes. "Works" there is inferred from the device-specific patches and its merge into a shipping distro.
