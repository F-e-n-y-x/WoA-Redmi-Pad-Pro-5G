# GPU step 1 on Windows: `ruangpu` bring-up test driver

2026-12-03. Built, signed, **not installed** (the user tests). Code: `windows/drivers/ruangpu/`. Plan context: `research/gpu.md` (Stage 3, Route B).
Source tags: **[M]** macOS live tree, ran on ruan (`/root/unixnu-work/UniXNU-ruan-macos/package`, not the stale `macOS/unixnu-ruan/package`), **[L]** Linux/KGSL source or the live DT, **[G]** guess/inference, **[W]** Windows-specific choice.

## What it is
- A KMDF driver that powers up the Adreno 710 from Windows and proves it executes commands. No rendering, no display, no interrupts (everything polled).
- Root-enumerated (`Root\RuanGpu`) with hard-coded physical addresses, so it needs no new UEFI image and no change to the shared DSDT. The INF also matches `ACPI\RUAN0006` for later (snippet below).
- A port of the macOS sequence: RuanGpuPower.c `s2a/s2b/s2c/s3_gx_on/s3_hw_init/s3_cp_start/s3_smoke_test` and RuanAdrenoGlue.cpp `zapExit`.
- These files are copied unchanged from that tree:
  - `RuanGpuPowerBoard.h` (the gated power sequence `gpb_run`)
  - `RuanGmuBoard.h`, `RuanGmuMmu.h`
  - `RuanZap.h` (SMC + mbn parser), `RuanSha256.h`
  - `RuanA710Regs.h`, `RuanA710HwInit.h` (KGSL gen7_3_0 tables), `RuanA710Pm4.h`
  - `AdrenoHfi.c/.h`

  New code is `ruangpu.c` (~1000 lines).
- Build: `drivers/ruangpu/build.sh`. Settings:
  - clang-cl `/WX` at /W3 (a /W4 pass with unused-parameter, sign-compare and missing-initializer warnings suppressed is also clean)
  - `/tsaware:no` (DllCharacteristics 0x160)
  - non-CA test cert
  - the catalog holds sys + inf + 3 firmware files, and it verifies.
- Host self-check: `drivers/ruangpu/test/fwcheck.sh` (qemu-aarch64) passes. It uses the same headers on the real firmware:
  - sha256 pins match.
  - GMU regions = 8, using 65 of 128 pool pages (as on macOS).
  - zap mbn rule 0: metadata 0xfcc bytes, 1 load segment, span 0x1000-0x2000.

**Chip:**
- Adreno 710 = KGSL **gen7_3_0**, A7xx Gen1, chip id **0x07010000** [L adreno-gpulist.h, DT `qcom,adreno-gpu-gen7-3-0`, `qcom,gpu-model "Adreno710v1"`].
- gen7 has **no chip-id register** (gen7_reg.h has none). The driver writes the id into GMU_GENERAL_10 for the GMU firmware [L][M]. Step (a) therefore cannot read it.

## Steps (`MaxStep`): what each one proves
The order is KGSL's and the proven macOS one: CP up, then zap, then `CP_SET_SECURE_MODE 0` (gen7_rb_start [L], zapExit [M]).
- So the requested (d) and (e) are swapped: **step 4 = CP + NOP + readback**, **step 5 = zap**.
- This also puts the riskiest step (SCM into TZ) last, behind its own knob.

| Step | Does | Proves | Writes |
|---|---|---|---|
| 1 probe (a) | `gpb_run` mode 1: GCC GPU branches; GPUCC only if `gcc_gpu_cfg_ahb_clk` is enabled; SMMU GR0 / RBBM only if CX+GX and their clocks are on | the map, the clock state Windows inherits | none |
| 2 power (b) | `gpb_run` mode 3: cfg_ahb, CX GDSC (SW_COLLAPSE off, poll, RETAIN_FF), GPU-CC AHB + SMMU vote. s2a: GPLL0 GPU votes 0x162000 b15/16, GMU RCG 0x9318 = 200 MHz, hub RCG 0x93ec = 150 MHz, branches cx_gmu (+0xF0) / cxo / hub_cx_int / hub_aon. Then reads GMU state and the SMMU survey (banks/SMRs 0-5) | CX domain + GMU clocks run, GMU/SMMU registers readable, which banks are free | GCC 2 regs, GPUCC CX/clocks/RCGs |
| 3 gmu (c) | fw size+sha → TCM write+readback (only if CM3_SYSRESET = 1) → DDR blocks + HFI into a contiguous pool → SMMU stream 5 context (every write read back) → GMU config → SYSRESET 0 → FW_INIT 0x100 → PDC/RSC → HFI ready → cmd-db rail votes → HFI PERF_TBL / BW_TBL / CORE_FW_START / GX_BW_PERF_VOTE → OOB GPU SET → HFI START → SPTPRAC → GX on, RBBM read | GMU firmware runs and talks HFI; the GMU powered GX (we never write the GX GDSC) | GMU, RSCC, PDC, CX_MISC, SMMU bank + slot |
| 4 cp (e) | gen7 hw_init (GBIF, UCHE, NC mode hbb 14, 45 CP_PROTECT, APRIV, 49 HWCG) → stream-0 page tables → SMMU stream 0 context → SQE (minus dword 0) → ring → `CP_SQE_CNTL=1` → THREAD_CONTROL + ME_INIT → **CP_NOP + CP_MEM_WRITE 0xC0FFEE01** → CPU reads it back | **the GPU runs**: SQE microcode executes, the CP fetches through our SMMU tables, the GPU writes RAM | GPU regs, second SMMU bank + slot |
| 5 zap (d) [M on the glue ring; this raw-ring + real-PAS combination is new, G] | refuses unless ruanbatt + ruanbuttons have Start=4 → mbn sha + parse → segments into 0x89E1A000 **before** init_image → SCM is_supported (log only) / init_image / mem_setup / auth_and_reset (PAS 13) → **CP_SET_SECURE_MODE 0 + CP_MEM_WRITE 0x05EC0FF1** → readback, TRUST_CNTL read | TZ accepted the zap; the CP left secure mode (what a render driver needs) | zap carveout, SCM |

Each step needs every step before it in the same run. The run stops at the first failure.

## Registry and status
Key: `HKLM\SYSTEM\CurrentControlSet\Services\ruangpu\Parameters`.

| Value | Meaning |
|---|---|
| `MaxStep` (DWORD) | INF default 1 |
| `Arm` (DWORD) | INF default 0. **One run per Arm=1.** The driver clears Arm and flushes the hive before its first hardware access, so a SoC reset cannot repeat at the next boot (no boot loop). A start less than 2 min after boot is skipped and leaves Arm set: at boot time the hive may not be flushable yet. So: never reboot to trigger a run, use the device restart. |
| `RuanGpuStatus` (MULTI_SZ) | One line per action. Each line is written and `ZwFlushKey`ed **before** the access it names, so after a reset the last line names the access that killed the SoC. |
| `RuanGpuStatusLast` | The previous run's lines. An unarmed start (every normal boot) writes nothing, so after a reset `RuanGpuStatus` still holds the run that died. |

**Unload:**
- After steps 1-2 only (no SMMU write yet): it reverts what it turned on, as macOS `gpu off` does (branches, RCGs, GPLL0 votes, SMMU vote clock, CX).
- After any SMMU write: nothing is powered off, and the 1.25 MiB DMA pool and the metadata page are never freed (`shortcut:` comments in the code). Reboot to power off.
- Do not restart the device to re-run step 3 in the same boot: step 3 refuses with "CM3_SYSRESET … not 1" (the GMU already ran).

## Values and their sources
| Value | Source |
|---|---|
| GCC GPU page 0x181000 (cfg_ahb +4, memnoc +0x10, snoc_dvm +0x18, ddrss_axi +0x154), vote page 0x162000 b15/b16 | [M][L gcc-parrot.c] |
| GPUCC 0x3D90000: CX GDSCR 0x9108 / HW_CTRL 0x953C, GX GDSCR 0x905C (read only), ahb 0x911C, smmu vote 0x7000, cx_gmu 0x913C, cxo 0x9144, hub 0x9148, hub_aon 0x93E8 | [M][L gpucc-parrot.c, DT] |
| GDSC sequence (clk-dis-wait 8, poll 1500 x 1 µs, RETAIN_FF) | [M][L gdsc-regulator.c, DT] |
| GMU RCG cfg (6<<8)\|2 = 200 MHz, hub (6<<8)\|3 = 150 MHz | [M][L gpucc-parrot.c, KGSL GMU_FREQ_MIN, adreno_gen7.c] |
| GPU 0x3D00000+0x40000, GMU 0x3D68000+0x37000, RSCC 0x3D50000, CX_MISC 0x3D9E000, PDC 0xB270000, SMMU 0x3DA0000 | [M][L DT] |
| GMU register list, TCM 0x1B400/0x1C400, RSC SEQ words, PDC 0x1140/0x1148, HFI ids 4/3/14/30/10, OOB bit 30/31, SPTPRAC 0x1F8C3/0x1F8D0, AHB fence 0x23B10/0x23B11 | [M][L adreno_gen7_gmu.c, gen7_reg.h] |
| GX corner 256 (NOM) at 734 MHz, GMU cx level 48 at 200 MHz | [M default since rbu124u][L DT gpu-pwrlevels] |
| cmd-db 0x80860000 (gfx.lvl, mx.lvl, cx.lvl, SH0, MC0, ACV, SH2) | [M][L DT]. If cmd-db is missing the driver **stops** instead of using macOS's constant fallback votes [W] |
| BW table words (0x40000000/0x60000001/0x60000008, CNOC 0x50000 fallback) | [M][G: copied, origin not traced] |
| SMMU: banks/SMRs 0-5 only, SID 5 (GMU) and SID 0 (GPU) mask 0x400, CBAR 0x1F300, TCR 0x00800020, TCR2 2, MAIR0 0x44, SCTLR 0x27, PTE 0x603/0x683 | [M][L DT num-*-override, iommus] |
| Bank/slot choice: first two free banks 1-5 and slots 0-5; refuse if any valid SMR already matches SID 0 or 5 | [W] (macOS: GMU = first free, GPU = fixed bank 2 slot 1; the common case gives the same) |
| hw_init tables, CP_PROTECT_CNTL 0xB, APRIV 0x7F/0xF, hang detect 0xCFFFFF, ME_INIT words, RB_CNTL (2<<8)\|12 | [M][L adreno-gpulist.h gen7_3_0, adreno_gen7.c] |
| hbb 14 (KGSL table says 15) and RBBM_NC_MODE_CNTL 0 | [M: what Android KGSL reports and what Turnip expects] |
| CP_BV_RB_RPTR_ADDR written | [M]; KGSL skips it on gen7_3_0 [L] |
| Zap PAS 13, carveout 0x89E1A000+0x2000, segments before init_image, SET_SECURE_MODE 0 from the ring, TRUST_CNTL never written | [M rbu62b; scratch 05EC0FF1 trust 0 -> ok][L DT, gen7_rb_start] |
| Zap metadata page: our own MmAllocateContiguous page < 4 GiB, non-cached | [W][L dma_alloc_coherent 32-bit mask]; **not** macOS's 0x80D40000, see risks |
| DMA pool: one contiguous MmWriteCombined block (Normal-NC, no cache maintenance needed) with macOS's offsets | [W][M layout] |
| SMC: SMCCC 0x42000200\|svc<<8\|cmd, resume on x0=1 with x6, at DISPATCH_LEVEL so it stays on one CPU | [M RuanZap.h][L qcom_scm-smc.c][W pinning] |
| Interrupts: GPU SPI 0x12C, GMU HFI 0x130, GMU 0x131 (GSIV +32 = 332/336/337) | [L DT]; unused (polled, as macOS) |

## Known crash risks
1. **Unclocked or unpowered register reads reset the SoC.** The DPU dump died this way (STATE, 2026-12-03). Guards:
   - Step 1 reads GPUCC only with cfg_ahb enabled, and the GPU block only with CX+GX on.
   - Nothing reads the SMMU before the vote clock, cx_gmu and hub run.
   - Gap: gcc snoc_dvm is only logged before the SMMU survey, because macOS s2c reads the SMMU without gating on it [M]. If step 2 resets on "reading the GPU SMMU", that gate is the first suspect.
2. **SPMI traffic during an SCM call reset the SoC** (macOS k3/k4b: last line "zap scm init_image").
   - ruanbatt and ruanbuttons poll SPMI and there is no cross-driver lock, so step 5 refuses unless both services have Start=4.
   - Set it, then **reboot**. Do not live-disable RUAN0002: restarting it froze the tablet once.
3. **Zap metadata aliasing** (the real HANG0 cause). On Windows, 0x80D00000-0x82A00000 is not in MemoryMapLib, so RamManagerDxe maps the hole as **EfiConventionalMemory**: Windows RAM.
   - macOS's fixed page 0x80D40000 would therefore overwrite live Windows memory.
   - The driver uses its own page instead.
   - The carveout 0x89E1A000 and cmd-db 0x80860000 are both Reserv in MemoryMapLib (PIL Reserved / AOP).
4. **SMMU under Gunyah:**
   - Disabling a bank faults, CBAR 0 froze macOS, and mask 0x402 faults.
   - The driver never tears a bank down and writes mask 0x400 only.
   - A refused write (read-back mismatch) stops the step and leaves the bank as it is.
5. **GX GDSC** belongs to the GMU and is never written. **RBBM_SECVID_TRUST_CNTL** is read only (an HLOS write took a synchronous abort [M]).
6. **Leftover state:**
   - After step 3 the GMU stays running and GX stays on until reboot (battery drain, warmth).
   - The pool is never freed, because a halted CP or GMU could otherwise DMA into pages Windows reuses.
7. **SCM resets.** Any SCM call can reset the SoC (TZ). Each call's line is flushed before the SMC.
   - A reset reboots the tablet. Under the installed Windows with the daily image it comes back to Windows; Arm is already 0.
   - Expect Event 41 afterwards.
8. **No hang recovery.** A CP that stops (RPTR ≠ WPTR) stays stopped until reboot. The step reports RBBM/CP/SMMU fault registers.

## Firmware
- **Android paths:**
  - `/vendor/firmware/gmu_gen70000.bin` (57272 B, sha256 b2d3f0e2…)
  - `/vendor/firmware/a710_sqe.fw` (36308 B, c5588585…)
  - `/vendor/firmware/a710_zap.mbn` (12088 B, 21c5a569…); the split `a710_zap.mdt` + `.b00-.b02` is the same image.
- **Copies:** stock `work/analysis-vendor/stock/vendor_a/firmware/` (hashes match the macOS pins). The axion donor `donor/axion/fs/vendor_b/firmware/` has the same GMU file.
- **Build input:** `/DATA/tank/ruan-win/gpu/fw/`. build.sh checks the sha256s and copies the files into `out/`.
- **Not in git** (Qualcomm files; `drivers/ruangpu/.gitignore`).
- **On the tablet:** INF CopyFiles puts them in `%SystemRoot%\System32\drivers\ruangpu\`. The driver checks size + sha256 again before the GMU or TZ sees a byte.

## Install and test over SSH (`ssh ruan@<tablet-ip>`, admin PowerShell)
pnputil alone cannot create a root-enumerated device, so `devcon` does `install`. Restarts can use either `devcon restart Root\RuanGpu` or `pnputil /restart-device <InstanceId>` (`pnputil /enum-devices /class System`).

**One-time setup:**
- The test cert is already in Root + TrustedPublisher (other drivers use it), and testsigning is on.
- Copy `drivers/ruangpu/out/*` (7 files) to `C:\ProgramData\ruan\gpu\`.
- Copy `devcon.exe` from `/DATA/tank/ruan-win/buildenv/x/wdk.arm64/c/tools/10.0.26100.0/ARM64/`.

```powershell
cd C:\ProgramData\ruan\gpu
.\devcon.exe install ruangpu.inf Root\RuanGpu      # creates + starts the device; Arm=0 -> touches nothing
$P = 'HKLM:\SYSTEM\CurrentControlSet\Services\ruangpu\Parameters'
function Run($n) { Set-ItemProperty $P MaxStep $n; Set-ItemProperty $P Arm 1; .\devcon.exe restart Root\RuanGpu | Out-Null; (Get-ItemProperty $P).RuanGpuStatus }
Run 1      # then Run 2; Run 3 ...
(Get-ItemProperty $P).RuanGpuStatus                # after a reset + reboot: still the run that died, last line = the access
```

**Wait 2 min after boot before any `Run`** (an earlier start is skipped, Arm stays 1).

**Progression** (stop and report at the first step that fails or resets; the camera is not needed, the status survives a reset):
1. `Run 1`. Expect:
   - `step 1 ok`
   - GPUCC either "not read (cfg_ahb disabled)" or CX off.
   - "GPU block skip"
2. `Run 2`. Expect:
   - `powered cx 1`
   - four branches without bit 31
   - `gmu sysreset 00000001`
   - six `smmu cbN` lines
   - "GMU (SID 5) -> bank 1 slot 0, GPU (SID 0) -> bank 2 slot 1" (or other free ones)
   - `step 2 ok`

   Repeat `Run 2` once. The restart's unload should log `release: reverted; cx_gdscr …` before the new run starts. If CX stays on because something else votes for it, `powered cx` reads 0, which is fine.
3. `Run 3`. Expect `fw_init 00000100`, `HFI ready`, `cmd-db ok`, five HFI lines, `GX on: gx_gdscr 8…`, `rbbm_status …`, `step 3 ok`. From here, **reboot before the next run**.
4. Reboot, then `Run 4`. Expect `ME_INIT: rptr 10/10`, `scratch[0] = C0FFEE01`, `step 4 ok`.
5. Prepare for the zap:
   ```powershell
   Set-ItemProperty HKLM:\SYSTEM\CurrentControlSet\Services\ruanbatt Start 4
   Set-ItemProperty HKLM:\SYSTEM\CurrentControlSet\Services\ruanbuttons Start 4
   ```
   Reboot, then `Run 5`. Expect:
   - every `scm … -> status 0 value 0` (is_supported may say value 0: logged only)
   - `scratch[1] = 05EC0FF1`, `trust_cntl 00000000`
   - `step 5 ok`

   Afterwards: set both services back to Start 3 and reboot.

**Remove:** `.\devcon.exe remove Root\RuanGpu`, then `pnputil /delete-driver oemNN.inf /uninstall` (find NN with `pnputil /enum-drivers | Select-String -Context 3,3 ruangpu`).

## DSDT node for later (not added: the shared DSDT files belong to the image builders)
```asl
        // GPU: ruangpu.sys (windows/drivers/ruangpu), Adreno 710 bring-up test. One range 0x3D00000-0x3DE0000 covers GPU, RSCC,
        // GMU (+GPUCC +CX_MISC inside it) and the GPU SMMU; the driver polls, the interrupts are listed for a later KMD.
        Device (GPU0)
        {
            Name (_HID, "RUAN0006")
            Name (_UID, 0)
            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x03D00000, 0x000E0000)   // GPU 0x3D00000+0x40000 .. SMMU 0x3DA0000+0x40000
                Memory32Fixed (ReadWrite, 0x00181000, 0x00001000)   // GCC GPU branches
                Memory32Fixed (ReadWrite, 0x00162000, 0x00001000)   // GCC GPLL0 GPU votes
                Memory32Fixed (ReadWrite, 0x0B270000, 0x00010000)   // GMU PDC
                Memory32Fixed (ReadOnly,  0x80860000, 0x00020000)   // AOP cmd-db (reserved memory)
                Memory32Fixed (ReadWrite, 0x89E1A000, 0x00002000)   // zap carveout (reserved memory)
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 332 }   // kgsl_3d0_irq SPI 0x12C
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 336 }   // GMU hfi SPI 0x130
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 337 }   // GMU SPI 0x131
            })
            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }
```
- ruangpu ignores the resources and maps the same fixed addresses either way.
- A real KMD would take them from `_CRS` and connect SPI 332. macOS never saw SPI 300 fire, so test the IRQ separately.

## From here to display and render
- **Display (KMDOD, `drivers/ruandisplay`):**
  - Independent of this driver. The DPU stays on the GOP buffer.
  - The next display work is the DPU dump, which first needs a clock-checked reader because the first one crashed.
  - After that: VIG0 flips and vsync (macOS: INTF1 frame counter +0xAC).
  - A DOD cannot use the GPU for DWM: DWM composes with WARP whatever we do here.
- **Route 1, WDDM full KMD + Mesa UMD (the only route that speeds up DWM/D3D):**
  - Merge display and render into one WDDM 2.x driver, the topaz-woa TopazGpuW shape.
  - Steps 1-5 of this driver become its `DxgkDdiStartDevice` / power-up.
  - Then the WDDM work proper:
    - memory segments and a GPU VA per process, i.e. SMMU bank 2 TTBR0 switches from the ring, as macOS did;
    - allocations / paging, `DxgkDdiSubmitCommand` on our ring;
    - fences through RBBM interrupts (needs `_CRS` + SPI 332 working);
    - TDR (hang detect + GPU reset, which macOS never solved);
    - preemption off.
  - The UMD is Mesa `d3d10umd` + freedreno for FD710 with a WDDM winsys. Pin a Mesa from before MR 44717 removed d3d10umd.
- **Route 2, compute/Vulkan only, no DWM:**
  - Extend this KMDF driver with a KGSL-like IOCTL interface and build Turnip's KGSL backend for Windows.
  - That gives Vulkan apps acceleration but leaves DWM on WARP. Smaller, but it is not "GPU-accelerated Windows".
- **Honest timeline (one developer, our pace):**
  - This step: 1-3 test cycles, days.
  - The DPU/KMDOD display path: 2-4 weeks.
  - A WDDM KMD that lets DWM compose on the GPU: **3-6 months**, medium-to-low odds. Interrupts, TDR and the Mesa WDDM winsys are the unknowns; topaz-woa shows it can be done on an older Adreno.
  - Route 2 (Vulkan only): 1-2 months, little user-visible gain.
- **Gate:** step 4 passing proves Windows can own the GPU (power, GMU, SMMU, CP) and is the go/no-go for Route 1. Step 5 passing removes the last secure-world blocker.
