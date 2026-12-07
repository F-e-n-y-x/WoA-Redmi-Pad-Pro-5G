# GPU driver route for Windows on ruan (Adreno 710)

2026-12-05. Research only: no tablet, nothing executed. Builds on `gpu-plan.md` (which it does not repeat), the device results in
`../GPU-STATE.md` (G0, G1 and G2a passed) and `forks-survey.md`.
Tags: **V** = seen (file, line, URL). **I** = inference. **C** = claimed by a third party, not checked.
Scratch copies of downloaded text: `/tmp/gpuroute/` (linux a6xx/a7xx catalogs, Mesa `freedreno_devices.py`, decoded qcdx8380 INF, KMD strings).

## Answer in short
- **No official Qualcomm Windows GPU driver supports A7xx Gen1 (A710/A720/A722/A725/A730).** The only gen7 Windows driver is
  qcdx8380 (Snapdragon X: X1-85 / X1-45 = A7xx **Gen2**). Every other qcdx pack is a6xx (V, pack list + INF IDs).
- qcdx8380 gets its clocks, footswitch, rail and bus votes **through the Qualcomm PEP** (`\Device\QCOM_PEPDriver`, PoFx component
  perf states, ACPI resource names `GPU_CC` / `GPU_RPMH_CPRF`) and an ACPI "base binary" that describes the SoC. It also owns the display (V, strings + INF, below).
  So reusing it needs a parrot PEP with GPU components, a gen7_3 base binary that we would have to write, A710 firmware swapped in through registry overrides, and display ownership. That route is not realistic.
- **Route (c), our own WDDM KMD + Mesa, is the only realistic one.** It got easier this week:
  - (1) the bring-up it needs (power, GMU boot to HFI) now passes **on Windows on ruan** (G0-G2a, V);
  - (2) **upstream Mesa main now has FD710** (0x07010000, Gen1, 512 KiB GMEM, 1 CCU) (V). The ROCKNIX patch is no longer needed for Turnip or freedreno.

## 1) Official Qualcomm Windows Adreno packages
| Package | GPU | Adreno family | Where (V unless tagged) |
|---|---|---|---|
| qcdx7180 | 7c / 7c Gen2 (A618) | a6xx | WOA-Project/Qualcomm-Reference-Drivers (cab headers in `research-src/gpu/hdr/`) |
| qcdx7280 | 7c+ Gen 3 (A660-class "A643") | a6xx | same repo. The lisa (SC7280) DSDT is our ACPI reference |
| qcdx8180 | 8cx / 8cx Gen2 (A680/A690) | a6xx | same repo |
| qcdx8280 | 8cx Gen 3 (A690), Windows Dev Kit 2023 | a6xx | same repo. Microsoft's Dev Kit driver MSI also has it (C) |
| **qcdx8380** | **X Elite X1-85 (DEV_0C36), X Plus/X1-45 Purwa (DEV_0D17)** | **a7xx Gen2** | same repo (CRD 200.0.57.0, extracted to `research-src/gpu/qcdx8380-200.0.57.0/`). OEM packs: Surface Laptop 7 driver MSI (Microsoft Download Center id 106120, `SurfaceLaptop7_ARM_Win11_26100_*.msi`; V search result, MSI not downloaded); Lenovo Yoga Slim 7x and Samsung Galaxy Book4 Edge via the OEMs' support sites (C, not checked) |
- No X2 (Adreno 8xx) pack is public (gpu-plan web findings, V).
- **No pack covers gen7_0/gen7_3 (A710/A720/A730) or any mobile 7-series SoC.** Qualcomm ships those GPUs only to Android (KGSL) (I, strong: absent from every pack list and INF).

## 2) Inside qcdx8380 (31.0.133.1, 11/09/2025; INF and strings only, nothing executed)
**INF (V, `qcdx8380.inf`, UTF-16, decoded copy in /tmp/gpuroute):**
- Class Display. Hardware IDs:
  - `ACPI\VEN_QCOM&DEV_0C36&REV_00xx` = X1-85; `DEV_0D17` = X1-45;
  - `SUBSYS_233817AA` variants for Lenovo;
  - the ACPI REV selects one of 8 `AcpiBaseFile` blobs (`qcdxkmbase8380[_68|_110|_150|_pa*].bin`).
- One service, `QCDX` = `qcdxkm8380.sys`, demand start.
- UMDs:
  - D3D11 `qcdx11arm64xum.dll`, D3D12 `qcdx12arm64xum.dll`, DirectML `qcdxdml*`;
  - Vulkan `qcvkarm64xum.dll` + `qcvk_icd_arm64x.json`;
  - OpenCL `OpenCL_adreno.dll`;
  - WSL `libqcdx12arm64wslum.so`;
  - also video encoder MFTs (H.264/HEVC/AV1), HDCP and GPU statistics.
- The INF names **no GMU/SQE/zap firmware file**. CP and GMU microcode are built into the .sys; registry overrides `CpUcodeFile` / `GmuFwFile` exist (gpu-plan, V). `qcdxkmsuc8380.mbn` / `qcdxkmsucpurwa.mbn` are signed secure-ucode images (likely zap-like, I).

**Chip IDs:**
- No 0x07010000 / A710 / gen7_3 anywhere (V, earlier 4-byte scan + today's strings: no "gen7"/"a7x"; only the engine classes "Adreno6X"/"Adreno7X").
- The KMD has `FATAL:Chipfamily not supported 0x%.8x 0x%.8x` (V): it checks the family at start, so an unknown A710 ID is expected to fail there (I).

**ACPI node (V lisa SC7280 DSDT, the a6xx sibling, via gpu-plan §1; no X1 DSDT read):**
- One `GPU0` device holds display + GPU + video resources (MDP_REGS, DSI, GFX_REGS, GPU_CC, GPU_RSCC, GPU_RPMH_CPRF, …).
- `_DEP` = MMU0 MMU1 IMM0 IMM1 PEP0 PMIC PILC RPEN TREE SCM0; panel config in `_ROM`.
- The X1 HID is QCOM0C36 (INF), but its DSDT `_DEP` list was not checked.

**Power: PEP or itself? Through the PEP (V strings, inference marked):**
- Strings `\Device\QCOM_PEPDriver`, `AcpiPepComponentInfoSend`, `PoFxRegisterComponentPerfStates`, `PoFxIssueComponentPerfStateChange`, `\Callback\FootswitchState`, `FOOTSWITCH_OVERRIDE`, `ICBID_MASTER_GFX3D` (an ICB bus master ID), `GPU_RPMH_CPRF`, `GPU_CC`, `\Device\RPEN`.
- The base binary names `gpu_cc_cx_gmu_clk` and `GRAPHICS_FOOTSWITCH_OVERRIDE` (gpu-plan, V).
- Reading (I, strong): clocks, GDSC footswitches, CPR/rail and bus votes are PoFx component perf states that the Qualcomm PEP carries out from its own SoC tables.
- The KMD does the GMU firmware, the HFI ("Configuring HFI Interface Queues", V) and the CP itself.
- It also uses SCM/TrEE interfaces (`hSCMInterface`, `hTrEEIntf`, V) for the secure parts.

## 3) Linux / Mesa view of the gen7 family (V: torvalds/linux master `a7xx_catalog.c` and `a6xx_catalog.c`; Mesa main `freedreno_devices.py`; ROCKNIX 0012)
| Chip id | GPU | Family | GMEM | CCU (Mesa) | Firmware (Linux) |
|---|---|---|---|---|---|
| 0x07000200/0400 | A702 | ADRENO_6XX_GEN1 ("NOT a mistake"), no GMU | 128K | - | a702_sqe, a702_zap |
| **0x07010000** | **A710 (ruan)** | **7XX_GEN1** (KGSL gen7_3_0) | **512K** | **1** | a710_sqe, **gmu_gen70000.bin**, a710_zap. Only in ROCKNIX 0012 for Linux; **in upstream Mesa as FD710** |
| 0x43020000 / 0x43020100 | A720 / A722 | 7XX_GEN1 | 1M | - | gen71700_sqe/gmu (A722, mainline) |
| 0x07030001 / 0x07030002 | A730 / A725 | 7XX_GEN1 | 2M | - | a730_sqe, **gmu_gen70000.bin** (A730, mainline) |
| 0x43050a01 | A740 (OnePlus Open) | 7XX_GEN2 | 3M | 6 | a740_sqe, gmu_gen70200 |
| **0x43050c01** | **X1-85** | **7XX_GEN2** | 3M | 6 (shares the FD740 entry) | gen70500_sqe/gmu, gen70500_zap |
| 0x43030c00 | X1-45 | 7XX_GEN2 | 1.5M | 3 | gen71500_sqe/gmu |
| 0x43051401 | A750 | 7XX_GEN3 | 3M | - | gen70900 |

**A710 vs X1-85:**
- A710 is Gen1, X1-85 is Gen2. Different GMU firmware families (gen70000 vs gen70500) and HWCG/protect lists (a730-based vs a740-based).
- ROCKNIX 0012 (V): A710 has **no BV/LPAC pipes**, and walking the A730 crash-dump lists hangs its bus.
- GMEM is 512K vs 3M and the CCU count is 1 vs 6. Mesa gives no SP count for either, so the "~1/6 the size" estimate is mine (I).
- **A710 shares its GMU firmware (gmu_gen70000.bin) with A730**, which mainline Linux drives. That is the closest upstream reference for our GMU code.
- Mesa FD710 says `highest_bank_bit = 15`. ruangpu (from macOS/Android KGSL) uses 14 (V both). This must be settled before G3/UMD work; the UBWC/tiling layout depends on it.

## 4) Verdict: routes ranked
**(c) Own WDDM KMD + Mesa UMD (recommended, the only realistic one).**
- Scope as in gpu-plan G3-G8: months for one developer, medium-low odds for DWM on the GPU. Now with fewer unknowns: power and GMU are device-proven on Windows (G1, G2a), and Mesa supports FD710 upstream.
- Template: OnePlus Open A740.
  - Reusable MIT files: `topazgpu_wdm.c` (escape channel), `tu_knl_wddm.cc` (Turnip WDDM backend), `a740_hal.c` / `a740_power.c` (structure only, since A740 is Gen2).
  - Their `ddi.c` has **no licence**, so the WDDM DDI layer must be our own (forks-survey row 1, V).
- **Concrete first build step:**
  1. Finish G2b (GX on) and G3 (`MaxStep=4`: hw_init + SQE + ring + CP_MEM_WRITE readback). That is the go/no-go and needs no new code.
  2. Then build `ruanwddm` v0: a WDDM 1.3 display+render KMD skeleton shaped like OnePlus `topazgpu_opt2`. VidPN is a single fixed mode on the GOP framebuffer with CPU-copy present; one aperture segment; no UMD yet. `DxgkDdiStartDevice` calls the ruangpu steps 1-4 behind the same Arm / flushed-status guards, and a crash guard falls back to BasicDisplay.
  3. Pass = dxdiag lists the adapter with BasicDisplay replaced and the desktop still showing. Then a D3D11 clear through a Mesa UMD (G6/G7).

**(a) Qualcomm qcdx8380 + our ACPI GPU node + our power sequence or a minimal PEP shim: no.** Each item below is a separate blocker (I, from §2):
- The family check (`Chipfamily not supported`) rejects an unknown A710 ID.
- An A710 (gen7_3) `qcdxkmbase` SoC blob would have to be authored in an undocumented tagged format (hw_init/HWCG/protect lists, SMMU IDs, GMEM, clock names).
- The PEP interface is private: `\Device\QCOM_PEPDriver` plus `AcpiPepComponentInfoSend` and per-component perf-state tables. A "shim" means re-implementing Qualcomm PEP's internal protocol, and nobody has done this publicly (gpu-plan V).
- The GMU/SQE overrides could load gmu_gen70000/a710_sqe, but the KMD's HFI and hw_init would still be written for gen7_5 (X1).
- The KMD also takes MDSS/DSI, which needs ruan's panel in Qualcomm's `_ROM` format, and **touching the live display domain resets the PMIC** (garnet hazard).
- The secure ucode `qcdxkmsuc*` is signed per SoC, and no parrot image exists.
- At most worth a one-day, time-boxed check after a parrot PEP exists, which is not planned.

**(b) lisa qcdx7280 (a6xx): no.** Wrong family: gen6 GMU/HFI and a6xx hw_init. Same PEP dependency as (a), and the same display ownership.

## Sources
- Local: `research-src/gpu/qcdx8380-200.0.57.0/{qcdx8380.inf,qcdxkm8380.sys}` (strings only), `research-src/gpu/hdr/*.head`, `research-src/forks-survey-20261204/rocknix/patches/0012-drm-msm-adreno-add-a710-catalog.patch`, `research/forks-survey.md`, `research/gpu-plan.md`.
- [torvalds/linux a7xx_catalog.c](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/msm/adreno/a7xx_catalog.c), [a6xx_catalog.c](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/msm/adreno/a6xx_catalog.c) (fetched 2026-12-05).
- [Mesa freedreno_devices.py (main)](https://gitlab.freedesktop.org/mesa/mesa/-/blob/main/src/freedreno/common/freedreno_devices.py) (FD710 at L1088, fetched 2026-12-05).
- [Surface Laptop drivers and firmware](https://support.microsoft.com/en-us/surface/drivers-firmware/download-drivers-and-firmware-for-surface-laptop), [Microsoft Download Center id 106120](https://www.microsoft.com/download/details.aspx?id=106120).
- [kevinshroff/oneplus-open-windows](https://github.com/kevinshroff/oneplus-open-windows) (via forks-survey).
- Not checked: an X1 laptop DSDT for QCOM0C36's `_DEP`; Lenovo/Samsung driver pages; the X1-85 vs A710 SP/ALU counts.
