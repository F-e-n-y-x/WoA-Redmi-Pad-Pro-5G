# GPU and display offload for Windows on ruan

2026-12-03. Answers STATE.md item 22. Tags: **V** = seen in source, a log or a note. **I** = inference. **P** = waiting for the macOS digest or the web research (see the end).

## Where we are
- Windows draws through **BasicDisplay** on the UEFI GOP framebuffer: 1600x2560 portrait, 32 bpp, at 0xB8000000 (`Display Reserved`, MemoryMapLib.c:34, V).
  - DWM composes on the CPU (WARP).
  - The MDP/DPU that XBL set up keeps scanning out that buffer. Nothing in Windows touches the display hardware.
- Adreno 710 is gen7. No Qualcomm Windows driver targets it (macos-reuse.md §4).
- The macOS/iPadOS port has powered the GPU: GPU power, GMU/HFI, zap through SCM PAS 13, gen7 hw_init, SMMU context bank 2 (V, RuanGpuPower.c, RuanAdrenoGlue.cpp, RuanA710*.h). Its findings are folded in below.

## Stage 0: resolution choice (done, not booted)
- **What it does:** SimpleFbDxe now offers 4 GOP modes: native 1600x2560, then 1200x1920, 1000x1600 and 800x1280.
  - The extra modes are **windows centred in the native scanout**. The stride stays 1600 and the base is offset, so the image is 1:1 with a black border.
  - RuanTest sets the mode from `ruan.cfg` `display=WxH` as the last step before the USB host switch.
  - Files: `uefi/display-modes.patch`, `uefi/RuanTest/*` and the `RUAN-CONTROL.md` table.
- **Why there is no software scaling:** after ExitBootServices no UEFI code runs. BasicDisplay writes the framebuffer memory itself, so the only thing we can change is the geometry Windows is told.
- **Gain:** about 44% fewer pixels per frame at 1200x1920 and about 61% fewer at 1000x1600, so less CPU work for WARP and DWM.
  - Cost: a smaller picture with a border, not a bigger UI.
  - For a bigger UI at full sharpness, use DPI scaling in Settings (no rebuild).
- **Landscape 2560x1600 cannot be a GOP mode:** a 2560-pixel row does not fit the 1600-wide portrait scanout.
  - Route 1: Windows-side rotation (Settings > Display orientation). The KMDOD sample (BasicDisplay's design) offers Identity + Rotate90 done in software at Present (V, Windows-driver-samples/video/KMDOD). Whether BasicDisplay.sys does the same is untested (I): try it on the tablet first.
  - DPU rotation is **ruled out**: SSPP only flips LR/UD (180°), and the inline rotator handles NV12 only and is not present on this DPU (macOS finding, below).
- **Images** (/DATA/tank/ruan-win/out):
  - `uefi-modes-touch.img` (sha256 d965670f…) = uefi-win-touch.img + modes, with TOUCH ACPI. **Boot this one for the installed Windows.**
  - `uefi-modes.img` (5c8bbe49…) = the same build with the PE ACPI, because the build tree's ACPI line was on AcpiTablesPE.inf.
- **Test order (regression risk: SetMode used to be a no-op, and there are now 4 modes):**
  1. **No `display=` key:** Windows must still come up at 1600x2560. If it comes up smaller, bootmgr or winload picked a mode itself: check the BCD graphics options (`graphicsresolution`, `highestmode`) and do not guess.
  2. **`display=1200x1920`:** look for the log line `display 1200x1920 = GOP mode 1: Success`. In Windows, Settings must show 1200x1920 and the picture must not be sheared. A clean picture proves BasicDisplay honours stride ≠ width and the offset base.
  3. If it shears, fall back to a 4 KiB-aligned base, or to full-width modes such as 1600x1920.

## Stage 1: first experiment, DPU hardware upscale or rotation set from UEFI
- **Idea:** register state the UEFI writes survives into Windows, because no Windows driver touches the DPU (macos-reuse.md rule of thumb, I).
  - Program the boot layer so the SSPP **source** is the smaller GOP window and the **destination** is the full 1600x2560 panel. The result is a real scaled resolution at zero CPU cost.
  - A 90° SSPP rotation, if the pipe supports it for linear RGB, would also give a landscape GOP mode (2560x1600 → 1600x2560).
- **XBL scans out through VIG0**, the pipe that has the scaler (V, macOS: VIG0 0xAE05000, QSEED3LITE at +0xA00, SRC_SIZE 0x0A000640, SRC0_ADDR 0xB8000000, YSTRIDE 0x1900, format 0x237FF, CTL0 flush 0xAE16018 bit 0). So this is the cheap case:
  - set SRC_SIZE and SRC0_ADDR to the window;
  - set the QSEED3LITE phase steps ((1 << 21) * src / dst: 0x180000 for 1200→1600, 0x140000 for 1000→1600, 0x100000 for 800→1600; corrected 2026-12-03, the first values here were wrong);
  - leave OUT_SIZE at 1600x2560, write CTL0 flush = 1, then poll until it clears.
  - The macOS QSEED3 values (OP_MODE 0x80014001, phase 0x266666 for 1920x3072→1600x2560) were **never run** (I), so step 1 dumps what XBL left in VIG0+0xA00..0xAFF before anything is written. Their OP_MODE filter field is also wrong (1 instead of DPU_SCALE_BIL = 3, see the staged section below).
- **Steps:**
  1. **Read-only** UEFI dump (log only, no writes): VIG0 0xAE05000..+0x2FF and the scaler at +0xA00..+0xAFF, CTL0 0xAE16000..+0x11F, LM0 0xAE45000..+0x3F, INTF1 0xAE36000 (+0x0C, +0x24, +0xAC, +0xB0), and MDSS HW_VERSION 0xAE00000. It confirms the macOS values on our UEFI and shows whether QSEED is bypassed.
  2. From that dump, write a `display_scale=1` path in RuanTest: SSPP source = window, destination = panel, then CTL flush. Check on the camera that the panel shows the window full-screen.
  3. Boot Windows with it. Expected: Windows sees 1200x1920 and the panel shows it full-size. No Windows code is involved.
- **Risks:**
  - DPU MMIO under Gunyah: macOS flips VIG0 (+0x14 address, +0x24 stride) and CTL0 flush from EL1 every frame (V, gopfb-zzzz-ruan-dpu.patch), so writes are allowed. The scaler registers are untested.
  - A bad write can blank the panel until the next reset. Every reset lands in fastboot, so this is recoverable.

## Stage 2: a display-only Windows driver (KMDOD) owning the DPU
- **What it adds over BasicDisplay:**
  - Mode changes at runtime (Settings > resolution, using the Stage 1 scaler).
  - Hardware rotation if the SSPP can do it, and vsync-paced flips (no tearing).
  - Brightness (SY7758 over QUP0 SE1 I2C, macos-reuse.md §5).
- **Base:** Microsoft's KMDOD sample (it is BasicDisplay's design). The driver maps the DPU MMIO from an ACPI `Memory32Fixed` resource and the framebuffer from the GOP.
- **Not GPU acceleration:** DWM still composes with WARP on the CPU. The win is in scanout and present, not in rendering.
- **Effort:** weeks. It needs the Windows VM + WDK, the same blocker as touch.
- If BasicDisplay will not rotate, the fallback is a KMDOD fork with software Rotate90 into the 1600-stride buffer (the sample already has the code). Window sizes: the sample uses the POST framebuffer's `Pitch` and physical address everywhere, so the Stage 0 offset/stride modes work there (V).
- IddCx (indirect display) does not fit a local panel. It is UMDF, built for remote, virtual and USB monitors, and its frames still come from a render adapter (WARP here) (V, MS Learn).

## Stage 3: Adreno 710 acceleration (long term, low odds)
- **The A710 generation (V):**
  - Chip ID 0x07010000 (Mesa comment only), kgsl gen7_3_0, the A7xx **Gen1** family (A730-derived). The live DT says `qcom,adreno-gpu-gen7-3-0`.
  - Upstream drm/msm has no A710 entry. Mesa has FD710, which is what macOS used with Turnip.
- **Qualcomm Windows packs (WOA-Project/Qualcomm-Reference-Drivers, V):**

  | Pack | GPU | Family |
  |---|---|---|
  | qcdx7180 | A618 | gen6 |
  | qcdx7280 | 7c+ Gen3 | gen6 gen4 |
  | qcdx8280 | A690 | gen6 gen4 |
  | qcdx8380 | X1-85 | A7xx **Gen2**, A740 family, gen7_5_0 |

  - Even the X Elite pack has different microcode and GMU firmware from the A710.
  - The SoC data lives in `qcdxkmbase<soc>.bin` (`AcpiBaseFile`), the ACPI GPU0 methods (RESI/ENGS/PMCL) and Qualcomm's PEP. Those are the real blockers.
  - There is no public Windows driver for any A7xx Gen1 part.
- **Precedents (Mu-Silicium Status.md, V):**
  - The Qualcomm driver works only where the exact GPU core has an official build: SM8150 A640, SM7125 A618.
  - Every cross-family transplant failed: SM8250, SM8350 with 8280, SM8450/8550 with the X Elite pack.
- **Route A, port a Qualcomm KMD (qcdx8380):** a time-boxed try at most, low odds.
- **Route B, our own render WDDM KMD + Mesa UMD (best evidence):**
  - MakrSas/topaz-woa (SM6225, A610) dropped the Qualcomm driver and wrote a display-only KMDOD (`TopazDisplay`) plus its own WDDM KMD (`TopazGpuW`). The UMD was Mesa `d3d10umd` + freedreno with a WDDM winsys, after the viogpu3d work.
  - Result: DWM on the Adreno, window drag at 38-54 fps against ~2 fps for blur-heavy apps under WARP (V, topaz-woa docs/P8_gpu.md).
  - Their WDDM rotation builds black-screened and were dropped.
  - For ruan, the macOS work supplies the hard, SoC-specific part a topaz-style KMD needs: GPU/GMU power, HFI votes, zap via PAS 13, CP init, SMMU bank 2 under Gunyah.
  - Mesa removed `d3d10umd` from main (MR 44717, 2026-09-30), so pin a pre-removal Mesa branch that has FD710.
  - Effort: months. It needs the WDK VM.
- **Recommendation:**
  1. Stage 0 now: boot test, then BasicDisplay rotation in Settings.
  2. Stage 1 next: cheap and visible. The read-only DPU dump goes into the next UEFI test image.
  3. Stage 2 (KMDOD) once the WDK VM exists. It is also the first half of Route B (topaz did display first).
  4. Stage 3 = Route B: first a UEFI-side GPU proof that ports the macOS sequence (GMU boot, zap, CP_MEM_WRITE readback) and logs it, then the KMD.

## macOS/iPadOS findings reused (digest of macOS/.planning, docs, handover-*, package/*; 2026-12-03)
Source tags as in the macOS notes: P = `macOS/unixnu-ruan/package/`, IB = `docs/IPADOS-BRINGUP.md`, GMP = `docs/research/GPU-METAL-PORT.md`, LGD = `.planning/research/fable-2026-12-02/logs-gpu-display.md`.
- **The repo copy is stale.** `macOS/unixnu-ruan/package` still has the zap metadata at 0x80D00000 (the bug). The live tree is `/root/unixnu-work/UniXNU-ruan-macos/package` (0x80D40000). Port constants from the live tree only.
- **Reached on ruan (V):**
  - GPU power, GMU boot, HFI, GX on at 734 MHz, zap through PAS 13, CP ring + ME_INIT, and a CP_MEM_WRITE readback.
  - iPadOS home screen rendered by the GPU (Turnip under a Metal bridge). macOS WindowServer composites on the GPU.
  - DPU zero-copy flips at 60 Hz.
- **Power order (V; P/RuanGpuPowerBoard.h, RuanGpuPower.c):**
  1. GCC cfg_ahb 0x181004 bit 0.
  2. GPLL0 GPU votes 0x162000 bits 15/16.
  3. CX GDSC GPUCC+0x9108: clear SW_COLLAPSE, poll bit 31, RETAIN_FF.
  4. GPUCC ahb / smmu-vote / cx_gmu / cxo / hub clocks.
  5. GMU RCG 200 MHz and hub RCG 150 MHz from GPLL0_DIV.
  - The GX GDSC belongs to the GMU: never write it.
- **GMU:**
  - Firmware `gmu_gen70000.bin` into ITCM/DTCM at dword offsets 0x1B400/0x1C400. DDR code goes through SMMU stream 5, bank 1, with privileged descriptors (0x603).
  - Boot: FW_INIT reaches 0x100. Then HFI messages PERF_TBL, BW_TBL, CORE_FW_START, GX_BW_PERF_VOTE.
  - Votes come from cmd-db (gfx.lvl, mx.lvl, cx.lvl …). NOM corner 256 = 734 MHz: the GMU sets PLL0 to 1468 MHz and divides by 2.
- **Zap (V, rbu62b):**
  - Firmware `a710_zap` (mdt + b00-b02), PAS 13, carveout 0x89E1A000+0x2000.
  - Write the segments **before** init_image; writing them after mem_setup resets the SoC.
  - Hold the SPMI lock around every SCM call: SPMI traffic during an SCM call caused random resets.
  - The metadata page must not alias any DMA buffer. That was the "HANG0" cause: the USB CDC event buffer sat on top of it. This supersedes the "cold boot clears it" note.
  - Exit secure mode with CP_SET_SECURE_MODE 0 from the ring. A direct write to RBBM_SECVID_TRUST_CNTL faults.
- **CP:**
  - SQE `a710_sqe.fw`, loaded without its first dword. Ring 32 KiB. gen7 hw_init list in RuanA710HwInit.h (from KGSL).
  - RBBM_NC_MODE_CNTL = 0 (macrotile).
  - Fences are polled; GPU IRQ SPI 300 was never seen firing.
  - No hang recovery exists.
- **GPU SMMU 0x3DA0000 under Gunyah:**
  - Only banks/SMRs 0-5 are ours. GPU = SID 0, mask 0x400, bank 2. GMU = SID 5, bank 1.
  - Mask 0x402 faults, and disabling a bank faults.
  - Invalidate the TLB by ASID after every map change.
  - GPU-shared memory must be write-combined, and new buffers need a `dc civac`.
- **Display:**
  - The DPU cannot rotate 90°: SSPP has FLIP_LR/UD only, and the inline rotator is NV12-only and absent here.
  - macOS gets landscape by rendering rotated on the GPU and flipping.
  - Vsync is polled from the INTF1 frame counter (+0xAC). No vblank IRQ is used.
  - 120 Hz (VFP-only change) underran: not working.
- **Open contradiction:** whether the GPU can write the splash buffer 0xB8000000. A CP_MEMCPY readback says yes (IB §21); a later hang is blamed on it (GMP:129, inferred).

**What this means for Windows:**
- The whole bring-up, power through CP, is known and could run **in UEFI** before Windows as a proof. But with no Windows KMD, a running CP is useless to DWM.
- The reusable parts for a Windows driver are the register sequences and the Gunyah limits above. That is a large head start for Route B, but it does not change its size: a WDDM KMD with memory management, scheduling and a D3D UMD.

## Stage 1 staged (2026-12-03): `uefi-dpudump.img` + `uefi-scale-touch.img` (neither booted)
Code: `uefi/RuanTest/DpuScale.c/.h` (new), RuanTest.c hooks, `scale=` key in RuanCfg.h (host test `cfgtest.c` passes). Patch against the tree before this change: `uefi/dpu-scale.patch`. Pre-change tree copies: /DATA/tank/ruan-win/out/dpu-orig/.

### Register map (ruan-live.dts `qcom,mdss_mdp@ae00000` ~L17587; mdp_phys 0xAE00000, every `qcom,sde-*-off` is relative to it)
| Block | Address | DT source | Dumped |
|---|---|---|---|
| MDSS top (HW_VERSION) | 0xAE00000 | reg mdp_phys | +0x00..0x1F |
| MDP TOP | 0xAE01000 | sde-off 0x1000, sde-len 0x494 | all |
| **VIG0** (the only VIG; type "vig","dma","dma") | 0xAE05000 | sde-sspp-off 0x5000, src-size 0x328 | +0x000..0x327 |
| VIG0 QSEED3LITE | 0xAE05A00 | sde-vig-qseed-off 0xa00, size 0xe0, scalar-version 0x3001, sw-lib "qseedv3lite" | all |
| VIG0 CSC | 0xAE06A00 | sde-vig-csc-off 0x1a00 | no (RGB) |
| DMA0 / DMA1 (no scaler) | 0xAE25000 / 0xAE27000 | sde-sspp-off | +0x00..0x3F |
| CTL0 ("primary") | 0xAE16000 | sde-ctl-off, size 0x204 | all |
| LM0 ("primary") | 0xAE45000 | sde-mixer-off, size 0x400 | +0x000..0x12F (blend ops ≤ 0x110) |
| PP0 | 0xAE6A000 | sde-pp-off, size 0xd4 | all |
| INTF1 (DSI) | 0xAE36000 | sde-intf-off[1], type dsi, size 0x2c4 | all |
| DSI0 ctrl | 0xAE94000 | qcom,mdss_dsi_ctrl0@ae94000, len 0x400 | all |
Panel per cmdline: `qcom,mdss_dsi_n83_35_02_0a_wqxga_video_cphy` (video mode, so a CTL flush latches at the next vsync).

**MDSS is not in MemoryMapLib** (USB ends 0x0A800000, AOSS starts 0x0B000000): an MMIO read would abort. DpuScale.c adds 0xAE00000+1 MiB to the GCD as MMIO and sets EFI_MEMORY_UC (CpuDxe maps it as device memory). Only RuanTest does this, nothing else in the tree changes. First log line: `RuanTest: dpu: map MDSS 0x0ae00000+0x100000: Success`.

### Scale recipe (Linux msm dpu1, torvalds master, copies in /DATA/fast/research/review-1202/clones/mainline)
- Crop, not a new address: SRC0_ADDR stays 0xB8000000 and YSTRIDE stays 6400. SRC_XY = `((2560-H)/2)<<16 | (1600-W)/2`, SRC_SIZE = `H<<16|W`. OUT_SIZE/OUT_XY keep 1600x2560 @0,0. This is `dpu_hw_setup_rects_impl` (dpu_hw_sspp.h L357-377). SimpleFb needs no change, and the window's 16-byte-only alignment (1000x1600) does not matter.
- Pixel extension: SRC_OP_MODE |= BIT31 (MDSS_MDP_OP_PE_OVERRIDE, dpu_hw_sspp.c L88/L347). SW_PIX_EXT_C0/C1C2/C3 LR = TB = 0 and REQ_PIXELS = `H<<16|W` (+0x100..+0x128). Source: `setup_pe_config` L373-427 and `_dpu_plane_setup_pixel_ext` (dpu_plane.c L492-511).
- QSEED (+0xA00; offsets from dpu_hw_util.c L17-50):
  - PHASE_INIT_Y_H/Y_V/UV_H/UV_V (+0x90..0x9C) = 0. Version ≠ 0x1002, so these are separate registers (L338-354).
  - PHASE_STEP (+0x10..0x1C) = `(1<<21)*src/dst` (dpu_plane.c L37-38, L441-444).
  - PRELOAD (+0x20) = 0x02040204 (QSEED4 defaults H 4 / V 2 for version ≥ 0x3000, dpu_plane.c L53-56, L470-472).
  - SRC_SIZE_Y_RGB_A / SRC_SIZE_UV (+0x40/0x44) = `H<<16|W`. DST_SIZE (+0x48) = 0x0A000640.
  - OP_MODE (+0x04), written last, as in `dpu_hw_setup_scaler3` L289-389: BIT0 enable | `DPU_SCALE_BIL`<<16 | BIT14 (not DX) | BIT31 (blend_cfg 1).
    - Careful: `DPU_SCALE_BIL` is **3** (`enum dpu_hw_filter_yuv`, dpu_hw_sspp.h L80-84), not `DPU_SCALE_FILTER_BIL` = 1 (dpu_plane.c L484).
    - XBL's format 0x000237FF has SRCC3_EN (bit 8, alpha), so the alpha bits are added too: BIT10 | DPU_SCALE_ALPHA_BIL<<29. The code derives this from the live format.
  - No LUT (lut_flag 0), no detail enhancer.
- Flush: CTL0+0x18 = BIT0 (VIG0), the same write the macOS flip does every frame. Then poll until bit 0 clears.
- Clock: upscaling needs no more MDP clock than 1:1 (Linux raises the rate only when src_h > dst_h), so underrun risk is lower than the macOS 1920x3072 downscale.

| display= | SRC_SIZE | SRC_XY | phase step X = Y |
|---|---|---|---|
| 1200x1920 | 0x078004B0 | 0x014000C8 | 0x180000 |
| 1000x1600 | 0x064003E8 | 0x01E0012C | 0x140000 |
| 800x1280 | 0x05000320 | 0x02800190 | 0x100000 |
QSEED OP_MODE = 0xA0034401 with the XBL format (0x80034001 without alpha).

**Guards (letterbox fallback, nothing is written).** The scale is skipped and the panel stays letterboxed unless all of the following hold:
- SetMode returned Success and `scale=1`.
- VIG0 reads exactly the XBL 1:1 state:
  - SRC_SIZE = OUT_SIZE = 0x0A000640, SRC_XY = OUT_XY = 0, YSTRIDE0 low half = 6400, GOP stride = 1600;
  - SRC0_ADDR + (Y*1600+X)*4 == GOP FrameBufferBase, i.e. the DPU fetches the buffer Windows draws;
  - format linear and 4 bytes per pixel.
- QSEED OP_MODE bit 0 = 0 (still bypassed), and QSEED HW_VERSION is not 0 or 0xFFFFFFFF.
- CTL0 flush bit 0 is idle.

All 25 written registers are read and saved first. If the flush does not clear within 100 ms, they are written back in reverse order (OP_MODE first, so the scaler is bypassed again) and flushed again.

While scaled, GOP SetMode is wrapped: if bootmgr switches to another mode, the saved registers are restored first.

### Test procedure (RAM-only; tablet in fastboot, serial <redacted>)
**A. Read-only dump** (`out/uefi-dpudump.img`, sha256 f1f65fe0…0778f, PE ACPI; it never boots Windows):
1. Run `windows/tools/ruan-test.sh /DATA/tank/ruan-win/out/uefi-dpudump.img`.
   - It boots the image, the RuanTest Shell runs `acpiview -l`, then the dump, then the USB log window (90 s), then the PMIC "bootloader" mark + reset back into fastboot.
   - There is no menu and no Windows. It writes nothing except the existing PMIC reboot-reason mark.
2. In `windows/logs/<time>/log.txt` check:
   - `dpu: map MDSS …: Success`. If it is not Success, no register was read.
   - The `dpu VIG0/DMA0/DMA1:` summary lines. The active pipe is the one with addr B8000000 and src 1600x2560. Expected: VIG0, fmt 000237FF, ystride 00001900.
   - `dpu: CTL0 layer(LM0) …`: the frame counter must advance (about 3 frames in 50 ms), and `QSEED ver` must be non-zero.
   - The raw `dpu <blk> <base> +off:` rows, all-zero rows omitted. QSEED OP_MODE bit 0 should be 0 (bypass). Note SRC_OP_MODE bit 31 and the PE REQ_PIXELS values.
3. If the tablet hangs on the logo or in RuanTest with no USB log, the MDSS mapping or a read aborted. Hold Power + Vol-down to reach fastboot, then run `fastboot reboot bootloader` once. Report it: the scale image uses the same mapping.
   - **Result 2026-12-03 (A run):** the SoC reset before the log disk came up and the tablet rebooted into Android; no log. Unsafe as
     built: it reads an unclocked block. Next version needs a per-block clock/GDSC check before each read, or on-screen progress per
     block so the photo shows the last one. Not fixed yet.

**B. Scale** (`out/uefi-scale-touch.img`, sha256 f5588000…3de2, TOUCH ACPI = uefi-modes-touch + scale; boots the installed Windows):
   - Not only + scale: the tree also had changes made after 08:04 by other agents. These are the Wi-Fi agent's `Binaries/ruan/RawFiles/uefipil.cfg` (09:06) and Mu_Basecore files (ArmGenericTimer*CounterLib, BootManagerMenu, AuthVariableLib, mtime 09:11, touched during the build). If Windows fails to boot, try uefi-modes-touch.img with the same ruan.cfg before blaming the scaler.
1. On the ESP, `\ruan\ruan.cfg` gets `display=1200x1920` and `scale=1`.
2. `fastboot boot /DATA/tank/ruan-win/out/uefi-scale-touch.img`, then pick a Windows entry (or let the default run).
3. On the camera, just before Windows:
   - `RuanTest: display 1200x1920 = GOP mode 1: Success`, then `dpu: VIG0 before …`, `dpu: QSEED ver …`, `dpu VIG0 after: src 1200x1920 @200,320 …`, `dpu: scaled 1200x1920 -> 1600x2560 …`, and `RuanTest: display scale 1200x1920 -> panel: Success`.
   - These lines stay on the panel for 3 s, the console text is stretched 4:3 too.
   - The panel must be filled edge to edge, with no black border.
   - `Unsupported (letterbox)` means a guard refused: the lines just above show which value differed.
4. In Windows: Settings > Display shows 1200x1920, the picture is full-screen and not sheared or offset, and the text is slightly soft (bilinear).
5. Repeat with `1000x1600` and `800x1280`.
6. Regression: `scale=0` or no key gives exactly the Stage 0 behaviour.

**Risks:**
- A bad scaler write can blank or garble the panel until the next reset. This is RAM-only, every reset lands in fastboot (PMIC mark), and nothing is flashed or written to UFS.
  - If the panel is black after the scale line: wait for Windows (it may be running), then hold Power to reset into fastboot.
  - A wrong filter or preload can show smeared or shifted lines without a crash.
- QSEED3LITE without a LUT is assumed fine for bilinear, because mainline does the same (lut_flag 0). This is untested on v3.1 hardware.
- Only the VIG0 flush bit is written; Linux also flushes LM/CTL bits when planes change. If the scaler state does not latch (`VIG0 after` shows the old values, or the picture is unchanged), add the LM0 bit 6 next.
- If bootmgr or winload calls GOP SetMode to a different mode, the wrapper restores the 1:1 scanout (letterbox). If BasicDisplay later re-reads a different mode, no UEFI code runs any more, and the crop stays.

Tree state after the builds:
- The ACPI line is back to AcpiTablesPE.inf.
- `RUAN_DPU_DUMP` is back to 0. The dump build sets it to 1, then builds.
- The new code is in the shared RuanTest. It is off unless `scale=1`.
