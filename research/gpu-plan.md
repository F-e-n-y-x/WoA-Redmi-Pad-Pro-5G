# GPU acceleration plan for Windows on ruan (Adreno 710)

2026-12-04. Research only: no tablet, no build, no commit. This file pulls things together; it does not restate:
- `gpu.md`: Stages 0-3, the DPU scaler recipe, and the macOS digest.
- `gpu-windows-step1.md`: the `ruangpu` steps, its registry knobs and crash risks.
- `forks-survey.md`: OnePlus Open, ROCKNIX SM6450, garnet-arch, Fold3, topaz-woa.

Tags: **V** = seen (file, line or URL). **I** = inference.

Naming: gpu.md "Route A" (port a Qualcomm qcdx driver) = this file's **Route Q**. gpu.md "Route B" = step1 "Route 1" (our own WDDM KMD + Mesa UMD) = **Route W**. step1 "Route 2" (a KGSL-like IOCTL driver + Turnip, Vulkan only) = **Route V**.

## Answer in short
- **No Qualcomm Windows GPU driver targets A7xx Gen1 (A710/A720/A725/A730).**
  - A Qualcomm qcdx driver cannot realistically be made to load on ruan. It is a combined display + render KMD that needs a Qualcomm PEP, PIL/SCM/RPMh ACPI devices and SoC-specific firmware and tables. Every cross-family transplant so far has failed.
- **The realistic path is Route W:** our own WDDM KMD, grown out of `ruangpu`, plus a Mesa freedreno/Turnip UMD. This is the topaz-woa / OnePlus Open shape.
  - It is a months-long project. The go/no-go gate is cheap and already built: `ruangpu` steps 1→4.
- **Near-term visible wins come without any GPU work.** Stage 0 GOP modes and the Stage 1 QSEED upscale are both built and not yet booted.
  - Refresh-rate control is not available with BasicDisplay.

## 1) Qualcomm qcdx packages: can one run on A710?
Known packs (gpu.md Stage 3, V):

| Pack | GPU | Family |
|---|---|---|
| qcdx7180 | A618 | gen6 |
| qcdx7280 | SC7280 A660/A643 | gen6 gen4 |
| qcdx8280 | A690 | gen6 gen4 |
| qcdx8380 | X Elite X1-85 | A7xx Gen2, gen7_5_0 |

None of them is gen7_3 (A710). The only A7xx pack is qcdx8380 (X1-85 and X1-45 only; see the web findings).

**What a qcdx driver needs from the platform.** Read from the lisa SC7280 DSDT, `/DATA/tank/ruan-win/wifi/acpi-ref/lisa-DSDT.dsl` L15915+ (V):
- **One device holds both display and render.** `GPU0`, `_HID QCOM0E36`.
  - Its RESI AINF lists:
    - display: `MDP_REGS`, `DP_PHY_REGS`, `VSYNC_INTERRUPT`, `DSI_PANEL_RESET`;
    - graphics: `GFX_REGS`, `GFX_REG_CONT`, `GFX_INTERRUPT`, `GPU_PDC_SEQ_MEM`, `GPU_PDC_REGS`, `GPU_CC`, `GPU_RSCC`, `GPU_RPMH_CPRF`;
    - video: `VIDEO_REGS`, `VIDC_INTERRUPT`.
  - `_ROM` carries panel configuration blobs: PCFG 0x2CC6, PCF2 0x2BE7, PCF1 0x2377 bytes.
  - So qcdx takes the DPU/DSI away from the GOP framebuffer and needs ruan's panel described in Qualcomm's XML/_ROM format (I, from the resource list).
- **`_DEP` has 10 entries:** `MMU0 MMU1 IMM0 IMM1 PEP0 PMIC PILC RPEN TREE SCM0` (V).
  - ruan has no parrot PEP0 (sleep-pep.md). The Wi-Fi stack runs without one; wifi-pep.md calls a missing PEP "not the reset cause".
  - qcdx's GPU/GMU power, clock and bus votes go through the PEP's component tables. Without a parrot PEP (gcc/gpucc/dispcc tables, ROCKNIX 0002-0007 data) it will not start (I, strong).
  - Mu-Silicium makes the same observation: the driver works only where the exact core has an official build (V).
- **Chip-ID spoofing is the wrong lever.**
  - gen7 has no chip-ID register. The KMD writes the ID into GMU_GENERAL_10 for the GMU firmware (gpu-windows-step1.md L30, V/L).
  - So a "spoof" means editing the KMD's table or the ACPI/qcdxkmbase data, not faking hardware.
  - The real mismatch is the SQE microcode, the GMU firmware and its HFI protocol, the hw_init/HWCG/protect lists and the RSC/PDC sequences (gen7_3 vs gen7_5) (I). ruan's own `a710_sqe.fw`, `gmu_gen70000.bin` and `a710_zap` exist, but qcdx would not know the gen7_3 init tables to run around them.
- **Verdict:** at most a one-day, time-boxed check (does qcdx8380 even parse a chip-ID table we can extend?), and only after a parrot PEP exists. It is not a plan.

## 2) Community WDDM work on Adreno (forks-survey.md rows 1, 5, 6; gpu.md Stage 3)
- **topaz-woa (A610, SM6225)** (V):
  - A display-only KMDOD (`TopazDisplay`) plus its own WDDM KMD (`TopazGpuW`). The UMD is Mesa `d3d10umd` + freedreno with a WDDM winsys.
  - DWM runs on the GPU: window drag at 38-54 fps, against about 2 fps on WARP for blur-heavy apps.
  - Rotation in WDDM black-screened.
- **OnePlus Open (A740, SM8550)** (V):
  - A WDM/WDDM KMD with an escape channel (`topazgpu_wdm.c`, MIT) plus Turnip with `tu_knl_wddm.cc` (MIT), giving Vulkan 1.3, Zink and DXVK.
  - It uses an A7xx HAL (`a740_hal.c`, `a740_power.c`). A740 is gen7_2 and A710 is gen7_3, so this is a structural reference (I).
- **Fold3 (A660, SM8350)** (V): its own WDDM driver plus Mesa D3D9-12/Vulkan/GL, and DP Alt Mode. It has **no licence**, so read it, don't copy it.
- **What these projects need from the platform:** none of them uses a Qualcomm PEP or qcdx (I, from their trees).
  - They bring the GPU up themselves (GMU/HFI/zap/CP).
  - Our `ruangpu` already ports exactly that sequence from the device-proven macOS work.
- **Mesa:** `d3d10umd` was removed from main (MR 44717, 2026-09-30). Pin a pre-removal branch, then add the ROCKNIX FD710 chip-ID patch (forks-survey row 2, V).
  - Upstream Mesa has no WDDM winsys (web findings).

## 3) Fallbacks
- **Basic display (built, never booted):**
  - Stage 0: 4 GOP modes, `/DATA/tank/ruan-win/out/uefi-modes-touch.img`.
  - Stage 1: QSEED hardware upscale of a smaller mode onto the full panel, `uefi-scale-touch.img`.
  - The Stage 1 read-only DPU dump reset the SoC (unclocked read). The scale image maps the same MDSS range, so test it only after a clock-checked reader works (gpu.md, V).
  - Fewer pixels means less WARP/DWM CPU time (about 44% at 1200x1920).
- **Refresh rate:** there is no control.
  - BasicDisplay keeps the GOP timing (60 Hz video mode).
  - 120 Hz (a VFP-only change) underran on macOS (V).
  - Any change needs a DPU-owning KMDOD (gpu.md Stage 2).
- **Microsoft Basic Render (WARP)** is what runs now. Tuning is limited to fewer pixels, turning off transparency and animations, and DPI scaling (I).
- **Dozen, WSLg, GLon12/CLon12:** all of these translate onto the host's D3D12 device. With no WDDM render driver, that device is WARP, so they add API coverage (OpenGL/Vulkan/OpenCL apps run) but **no acceleration** (I, by construction).
  - WSL2 also needs Hyper-V at EL2. ruan runs under Gunyah, and only laptop firmware has the slbounce path, so there is no WSL2 (web findings).
- **Route V (Vulkan-only through a KGSL-like IOCTL + Turnip):** about 1-2 months. Vulkan apps get accelerated, DWM stays on WARP, so the user sees little (gpu-windows-step1.md, V).

## 4) Staged plan for ruan
Each stage is RAM-only UEFI + the installed Windows. Every test is one `Arm=1` run whose status lines are flushed before each access (gpu-windows-step1.md).

| # | Test | Proves | Cost | Gate |
|---|---|---|---|---|
| G0 | **`ruangpu` MaxStep=1, Arm=1** (read-only probe, already built and signed) | the clock/GDSC state Windows inherits; GPU block readable | 1 boot | no reset, status lines complete |
| G1 | MaxStep=2 (CX GDSC + GPU-CC clocks) | power from Windows | 1 boot | SMMU GR0 readable |
| G2 | MaxStep=3 (GMU fw → FW_INIT 0x100 → HFI → GX at 734 MHz) | GMU under Windows | 1-2 boots | HFI ready |
| G3 | **MaxStep=4** (hw_init, SMMU bank 2, SQE, ring, CP_MEM_WRITE 0xC0FFEE01) | **Windows owns the GPU**: go/no-go for Route W | 1-3 boots | readback matches |
| G4 | MaxStep=5 (zap via PAS 13, CP_SET_SECURE_MODE 0); ruanbatt + ruanbuttons Start=4 first | the secure-world blocker is gone | 1-2 boots | no SCM reset |
| G5 | Interrupts: GPU SPI via `_CRS` on `RUAN0006` (never seen firing on macOS) | fences without polling | days | IRQ fires |
| G6 | Route W KMD skeleton modelled on OnePlus `topazgpu_opt2` (WDDM 1.3 display+render, VidPN on the GOP buffer, CPU-copy scanout, polled fences). BasicDisplay keeps scanout (or ruandisplay KMDOD); KMD = G0-G4 as StartDevice; one segment; SubmitCommand on the ring; polled fences | DWM could use it | weeks | dxdiag shows the adapter, a D3D11 clear works |
| G7 | Mesa UMD (pinned pre-MR-44717 `d3d10umd` + freedreno FD710 + WDDM winsys; or the OnePlus Turnip WDDM backend + Zink) | real apps / DWM on the GPU | months | DWM composes on Adreno |
| G8 | TDR/reset, power-off on idle, display merge (DPU flips + vsync from INTF1 +0xAC) | daily usable | months | |

**Smallest first test:** G0. It writes nothing to the hardware, it is already built, and it reads only behind clock checks.

**Risks:**
- **Display-domain hang (V, garnet-arch):** a read-modify-write of a live MDSS/disp_cc GDSC collapses MDSS, then the NoC hangs, the watchdog fires and the PMIC cold-resets about 11 s later.
  - All 7 GDSCs exist on ruan (adf4004 af09000 af0b000 3d99108 3d9905c aaf81a4 aaf5004).
  - `ruangpu` touches only GPU-CC CX (3d99108 area); it never touches GX (GMU-owned) or MDSS.
  - Any qcdx attempt (Route Q) takes MDSS by design, which is the main reason it stays parked.
- **Unclocked reads reset the SoC** (V: the DPU dump on 2026-12-03). This is the same failure class G0/G1 guard against.
- **SPMI during SCM resets the SoC** (macOS V), hence the Start=4 rule before G4.
- **Zap metadata aliasing (HANG0):** never use macOS's 0x80D40000 page on Windows, because that range is Windows RAM there (V).
- **Gunyah SMMU limits:** banks 0-5 only, mask 0x400, never disable a bank (V).
- **No hang recovery:** a stuck CP needs a reboot.
- **Leftover power:** after G2 the GMU and GX stay on until reboot (battery, heat).
- **Effort:** G6-G8 need the WDK VM and are 3-6 months for one developer, medium-to-low odds (gpu-windows-step1.md, I).

## Web findings (2026-12-04, web agent; downloads in /DATA/tank/ruan-win/research-src/gpu/, nothing executed)
**qcdx packages** (WOA-Project/Qualcomm-Reference-Drivers; cab file lists in `hdr/`, qcdx8380 200.0.57.0 extracted):
- **No separate sqe/gmu/zap files ship in any pack** (V). Each pack has `qcdxkm<soc>.sys`, `qcdxkmsuc<soc>.mbn` (a signed secure-ucode image, about 12-14 KB) and `qcdxkmbase<soc>*.bin`.
- **qcdx8380 INF hardware IDs** (V, `qcdx8380.inf` L157-192):
  - `ACPI\VEN_QCOM&DEV_0C36&REV_00xx` = X1-85;
  - `DEV_0D17` = X1-45 (Purwa);
  - the ACPI REV picks the base bin.
  - No qcdx8480 (X2, Adreno 8xx) binaries are in the repo.
- **`qcdxkm8380.sys` is one KMD for Adreno6X and Adreno7X** (V). It names suc files for 850, 7180, 7280, 8180, 8280, 8380 and Purwa.
  - CP and GMU firmware are built into the .sys. The registry overrides `CpUcodeFile` and `GmuFwFile` exist, but the INF does not use them (V).
  - 32-byte chunk match of the built-in firmware against known files: a660_sqe 84%, a740_sqe 70%, a730_sqe 64%, ruan `a710_sqe.fw` 59%, gmu_gen70000 21% (V). That is shared microcode, not an A710 image (I).
- **No chip-ID table** (V):
  - X1-85, A740, A730 and A750 IDs are absent as 4-byte values.
  - 0x07010000 hits are unaligned microcode bytes or a register list.
  - GPU identity = ACPI _HID/REV → INF-selected base bin → engine class (I).
- **`qcdxkmbase8380.bin`** is a tagged container (ENGS, G1MD-G6MD, GNMD, GPMD, PMCL, REGR, TMDT) (V). It holds:
  - the `Adreno7X` engine class, ArmSmmuV2 ids, GMU/secure page tables and GMEM;
  - clock/footswitch names (`gpu_cc_cx_gmu_clk`, `GRAPHICS_FOOTSWITCH_OVERRIDE`);
  - MDPBLT/VIDEO/AV1E engines.
  - So it is the SoC description that the Qualcomm PEP must back (I).
- **Spoofing:** no public chip-ID spoof or patched qcdxkm has run on a non-matching Adreno (V, nothing found).
  - oneplus-open-windows analysed qcdx8380 offline (`experiments/G109-display-handoff-and-GPU/inspect-gpu-container.py` L62-86: "SM8550 suitability unqualified"), then wrote its own KMD (V).
  - A spoof for ruan would need a faked 0C36/REV, a gen7_3 base bin we would have to author, the X1 firmware built into the .sys swapped for a710 through `CpUcodeFile`/`GmuFwFile`, a parrot suc image that does not exist (signed TZ), plus a parrot PEP and ruan's panel _ROM. **Route Q stays parked** (I).

**Community drivers** (V, READMEs):
- **oneplus-open-windows A740** (pushed 2026-11-27; README L26, L113, L230-239):
  - `topazgpu_opt2.sys` is a **WDDM 1.3 display + render KMD**: VidPN on the GOP framebuffer, 60 Hz vsync, zap/secure exit, SMMU CB0. Its UMD is `ogpu_d3d10.dll` (Mesa d3d10umd + freedreno).
  - DWM, Explorer, Edge and Settings render on the GPU.
  - Scanout is still a CPU copy into the GOP buffer.
  - Missing: D3D12, interrupts (fences polled), TDR, GMU idle/DCVS.
  - A crash guard falls back to BasicDisplay.
  - `topazgpu_v12.sys` is a "WDDM 1.3 bridge" carrying Turnip Vulkan 1.3, Zink GL 4.6 and DXVK D3D11.
  - **This is the closest template for G6/G7:** same family (gen7), polled fences, GOP scanout, so no DPU ownership is needed at first (I).
- **Fold3 A660** (pushed 2026-12-04): built from topaz-woa, firmware compiled into the driver, D3D9-12/Vulkan/GL claimed. No licence.
- **topaz-woa A610:** needs its own GPU0 UEFI image + `TopazRpm` (RPM votes for GPU CX and DDR). D3D10/11 only, portrait only.
  - On ruan the equivalent votes go through the GMU HFI and cmd-db, which `ruangpu` step 3 already does (I).
- **Upstream Mesa has no WDDM winsys** for freedreno or Turnip (V). The only related MR is RFC !33190 "Magma" (open). All WDDM code lives in forks.
- **Check before G7:** Mesa FD710/Turnip A710 support on the pinned branch (ROCKNIX patch, V; upstream status not checked).

**Fallbacks** (V unless tagged):
- **BasicDisplay** "inherits the linear frame buffer set during boot … no mode or resolution changes" (learn.microsoft.com, microsoft-basic-display-driver). Resolution, refresh and rotation are therefore fixed at GOP set-up. Stage 0/1 is the only lever.
- **WSL2 needs Hyper-V at EL2.** slbounce (TravMurav/slbounce) takes EL2 from QHEE/Gunyah through tcblaunch Secure Launch, but only on WoA laptop firmware, and Microsoft has since removed the error handling it relies on. No phone/tablet port has WSL2.
  - ruan: no WSL2 (I). WSL1 works without a hypervisor.
- **Dozen and GLon12/CLon12 on WARP:** software only. They give compatibility, not speed (I).
- **D3D12:** no community KMD has a D3D12 UMD yet, so Dozen-on-hardware is far off (I).
