# GPU prior art for ruanwddm (A710 / gen7_3_0 on Windows)

Research 2026-12-05, read-only (no tablet, no LAN). Tags: V = seen in a log or source, I = inference.
Online sources were cloned to /tmp/a7xxres/ (linux @c3500c5e 2026-12-04, mesa @23b21b74 2026-12-04, KGSL graphics-kernel
gfx-kernel.lnx.15.0.r12-rel @3b1ddaec, kevinshroff/oneplus-open-windows @ab6b0c45).
`/root/unixnu-work` is not readable from this session (root 0750 + ACL, empty listing). The macOS sources cited are the repo copies in
`macOS/`. windows/research/gpu.md:95 says the `macOS/unixnu-ruan/package` copy is stale for the zap constants.

## 0. Status first: the v0.9 stall is solved, and zap is done

The task's premise (TSB/secvid or zap blocks the IB) is out of date and does not fit the logs.

- **v0.9 (05:56), V** (`windows/logs/wddm-v09-20261205-0556.txt:181`): `ring IBs 1 … fence page 0, rptr 28/32 rbbm 00800005 cp_hw_fault 0`.
  The aperture walk shows leaf PTE `…603` (`:269-272`), which is privileged-only. CB FSR held only 0x400, the format bit, so no fault was recorded.
- **v0.9b (06:04), V** (`wddm-v09b-20261205-0604.txt:126,181-283`): `RESULT: PASS`, `rptr 32/32 rbbm 1 fence page 1`. The post-mortem reads
  **`trust_cntl 00000001 | tsb_cntl 00000000`**: the GPU was still in secure mode and the user IB ran anyway.
  - The only GPU-side change: aperture PTEs went from **0x603 (AP[2:1]=00, EL1-only)** to **0x643 (AP[2:1]=01, user RW)**.
    See `windows/drivers/ruangpu/ruangpu.c` ~L1023-1027 (1.0.0.8 comment, `AP_ATTR_RW = RUAN_PT_ATTRS_USER_RW`) and `RuanGmuMmu.h:16-26`.
  - The macOS port had made the same split from the start: ring/SQE/memptrs/scratch/pwrup PRIV, user range and framebuffer USER_RW
    (`macOS/unixnu-ruan/package/RuanGpuPower.c:1384-1402`).
- **v0.10 (06:12), V** (`wddm-v10-zap-20261205-0612.txt:270-286`): the zap shader loaded through SCM PAS 13 from the KMD.
  - Every call returned status 0: `is_supported` 0 (logged only), `init_image` (resumed 18), `mem_setup 0x89e1a000+0x1000`, `auth_and_reset`.
  - `CP_SET_SECURE_MODE 0` gave `scratch[1] 05ec0ff1` and `trust_cntl 00000000`, and wddmtest still passed afterwards.

**So the answers below explain why it was the PTEs, then list what v1.0 (Turnip on WDDM) still needs.**

## 1. Answers

### (a) Why the user IB stalled while ring writes worked

**Cause: the IB pages were mapped privileged-only, and IB traffic is unprivileged (V for the fix, I for the mechanism).**

- `CP_APRIV_CNTL` marks only these as privileged: ring fetch (RBFETCH), ring-issued accesses (RBPRIVLEVEL), RPTR writeback, ICACHE, CDREAD/CDWRITE, SCRATCHWT.
  - There is **no IB bit**, so the IB fetch and everything an IB packet writes go out unprivileged.
  - Sources: Mesa `src/freedreno/registers/adreno/a6xx.xml` CP_APRIV_CNTL; upstream `A7XX_BR_APRIVMASK` = 0x6f in `drivers/gpu/drm/msm/adreno/a6xx_gpu.c` hw_init.
  - KGSL `adreno_gen7_ringbuffer.c` says "All submissions are run with protected mode off due to APRIV" and "Double check that IB_PRIV is never set" (lnx.15 submitcmd ~L530).
- With AP[2:1]=00 (EL1-only), the SMMU should deny an unprivileged access.
  - The ring, SQE and scratch pages are also 0x603. They work because RBFETCH/RBPRIVLEVEL make those accesses privileged.
  - The aperture self-test (v0.8b2) passed on 0x603 pages for the same reason: its CP_MEM_WRITE came from the ring.
- **Unknown:** why the denied access left no CB fault. FSR stayed 0x400 (format bits only). SCTLR is 0x27 (M|TRE|AFE|CFRE, no CFIE, CFCFG=0 = terminate).
  - Possibilities: the GPU swallows the terminated fetch and waits forever; RBBM_STATUS 0x00800005 = GPU_BUSY_IGN_AHB + CP_BUSY + CP_AHB_BUSY_CX_MASTER, with no UCHE/VBIF busy bit.
  - Or the fault went to a register we don't read.
  - Next time, read RBBM_STATUS3 (0x213, bit 24 SMMU_STALLED_ON_FAULT), CP_ROQ_IB1_STATUS (0x93a), CP_IB1_REM_SIZE (0x92a) and CP_SQE_STAT (0x908/0x909).
  - It is a useful signature anyway: **"IB stall, no fault, RBBM 0x800005" also matched the macOS hangs**. Those came from IB words that never reached DRAM (`GPU-METAL-PORT.md:129-146`). So a silent stall means "the CP cannot get valid IB words", whatever the reason.

**Ruled out for this stall (with evidence):**
- **TSB/secvid:** HwInit has zeroed TSB_CNTL/TRUSTED_BASE/SIZE since G3 (`ruangpu.c:788-791`, the same writes as macOS `RuanGpuPower.c:1324-1329`), and v0.9b's post-mortem read `tsb_cntl 0`.
  - The macOS notes do NOT show that TSB unblocks IBs: "rbu55: unchanged (nothing written)" (`GPU-METAL-PORT.md:65-66`).
  - The windows/STATE.md 06:00 entry, which says GPU-METAL-PORT "already found it", overstates that note.
- **Zap / secure mode:** v0.9b passed with `trust_cntl 1`.
  - macOS proved the same on 2026-11-17: the raw ABI test (CP_MEM_WRITE in an IB at a process VA) passed `V wc4 uc4 wc4` in rbu48a/49, long before zap (rbu62b) (`GPU-METAL-PORT.md:47,50`).
- **CP_THREAD_CONTROL before the IB** (the online agent's top lead): `GpuCoreSubmitIb` (`ruangpu.c:1112-1125`) still sends no thread select, and v0.9b passed.
  - Not the cause. Still needed for v1.0 (§1d).
- **Opcode and size:** 0x3f (= CP_INDIRECT_BUFFER; "_PFE" is the old name) with the size in dwords in bits 0-19 is correct (Mesa adreno_pm4.xml; KGSL `(ib->size >> 2) & 0xfffff`).

### (b) The register/PTE "sequence" that fixed it, with A710 offsets

It is a page-table fix, not a register write:

| mapping | PTE attrs | why |
|---|---|---|
| ring, SQE, memptrs/rptr shadow, scratch, pwrup list, fence page | 0x603 PRIV_RW (SQE 0x683 PRIV_RO) | reached only through APRIV paths (RBFETCH/RBPRIVLEVEL/ICACHE); keeps user IBs out of kernel state |
| every user/WDDM allocation, DMA buffers (IBs), anything an IB reads or writes | 0x643 USER_RW / 0x6c3 USER_RO | IB fetch and IB-issued accesses are unprivileged |

Attr bits (`RuanGmuMmu.h`): page descriptor | AttrIndx NC | AP | SH outer | AF.

- **Caution:** the fence page is written by a ring CP_MEM_WRITE today, so PRIV is fine. Once the fence becomes a `CP_EVENT_WRITE` from the BR epilogue (§1d), it is still a ring packet, so it stays privileged (I).
- In the target design, nothing user-visible should be PRIV, and kernel-only pages must stay PRIV. That way a user IB cannot overwrite the ring or the rptr shadow.

Registers in HwInit are already KGSL-conformant and should stay as written (dword offsets; byte = ×4):

- **RBBM_SECVID_TSB:** TSB_CNTL 0xf803 = 0, TRUSTED_BASE 0xf800/0xf801 = 0, TRUSTED_SIZE 0xf802 = 0.
  - This is upstream's "disable the trusted memory range".
  - KGSL instead sets base `KGSL_IOMMU_SECURE_BASE32` and a size (`adreno_gen7.c _set_secvid`, lnx.15 L740). Keep 0 until secure buffers exist.
- **RBBM_SECVID_TRUST_CNTL 0xf400 (byte 0x3d000):** read only. An HLOS write takes a synchronous external abort (macOS rbu57, `GPU-METAL-PORT.md:70`).
- **CP_PROTECT_CNTL 0x84f = 0xb, then CP_PROTECT(0x850+n):** 45 entries from `gen7_0_0_protected_regs` (`RuanA710HwInit.h`).
  - Upstream uses `a730_protect` with count_max 48, with the last entry at `CP_PROTECT(count_max-1)` and "CP_PROTECT_REG[45, 46] are left untouched".
  - KGSL's entry form is `start | (end-start)<<18 | BIT(31) noaccess`.
- **CP_APRIV_CNTL 0x844:**
  - ruangpu writes 0x7f, which adds SCRATCHWT. KGSL and upstream write 0x6f; this is a minor difference.
  - CP_BV_APRIV_CNTL 0xad0 = 0xf. **KGSL skips the BV writes on gen7_3_0** because it is in `adreno_is_gen7_no_cb_family` (lnx.15 adreno.h:1375, adreno_gen7.c:969, gen7_rb_start:1238). Harmless so far.

### (c) Is the zap shader required on A710 for unprivileged IBs? How did others do it on Windows?

- **Not required for the IB fetch or for CP_MEM_WRITE inside an IB** (V: v0.9b with trust_cntl 1; macOS rbu48a/49).
- **Required for any 3D/2D/SP/UCHE/CCU memory traffic.**
  - In secure mode those writes vanish without a fault (macOS rbu54/56: `D fdeadbeef…`, `RBBM_SECVID_TRUST_CNTL = 1`, `GPU-METAL-PORT.md:63,68,78`).
  - The fix was zap plus `CP_SET_SECURE_MODE 0` (rbu62b, `:90-98`). So **Turnip needs it, and v0.10 already has it.**
- **Ruan-specific zap rules (all V on macOS, kept in Step5Zap):**
  1. Write the load segments into `gpu_microcode_region` 0x89e1a000 (WC map) **before** init_image. KGSL's order (segments after mem_setup) reset the SoC (rbu59a; `GPU-METAL-PORT.md:98`).
  2. `is_supported(13)` answers 0, but PAS works: ignore the answer (rbu58, v0.10).
  3. No SHM bridge: with one, init_image returns ffcffff6 (rbu61e, `:85-86`).
  4. Metadata in its own page. The macOS HANG0 was the metadata page aliasing the USB CDC event buffer (`windows/research/gpu.md:115`), which supersedes the "cold boot clears it" note. Step5Zap uses a private MmWriteCombined page below 4 GiB, never freed (`ruangpu.c` Step5Zap).
  5. No SPMI traffic during the SCM calls (`SpmiQuiet`: ruanbatt/ruanbuttons Start=4). On macOS an SPMI poll during PAS reset the SoC.
  6. Zap loads once per boot: upstream `static bool loaded`. After a GPU reset, only `CP_SET_SECURE_MODE 0` is re-sent (sheng gpuRestart, below).
- **Others on Windows:**
  - **OnePlus Open (SM8550/A740), https://github.com/kevinshroff/oneplus-open-windows.**
    - No licence: LICENSING.md says "No new repository-wide license is granted". Use as reference only and do not copy; only `tu_knl_wddm.cc` is SPDX MIT.
    - They hit the identical symptom. `drivers/gpu/topazgpu-opt2/README.md`: "2D/3D IBs completed their fences but wrote nothing (raw CP_MEM_WRITE worked). RBBM_SECVID_TRUST_CNTL was still 1".
    - They fixed it in `a740_wddm_bridge.c` `A740ZapLoad` with direct SMCs from the KMD (`a740_smc.S`): PIL_SHUTDOWN 0x42000206 → INIT_IMAGE 0x42000201 → MEM_SETUP 0x42000202 (13, 0x9b09a000, 0x2000) → copy the .b01 segment → AUTH_RESET 0x42000205 → ring `CP_SET_SECURE_MODE 0` + `CP_EVENT_WRITE 0x88000031`.
    - This is the same approach as ours.
  - **Upstream Linux** (`adreno_gpu.c zap_shader_load_mdt`, `a6xx_gpu.c` hw_init ~L1500-1520): `qcom_mdt_load(pas 13)` → `qcom_pas_auth_and_reset` → `CP_SET_SECURE_MODE 0`. On -ENODEV it writes `RBBM_SECVID_TRUST_CNTL 0`, with the comment "if you mess this up you are about to crash horribly"; that is our SEA.
  - **KGSL gen7_rb_start** (lnx.15 L1205): `if (!zap_loaded) TRUST_CNTL=0 else CP_SET_SECURE_MODE 0`.
  - **Not found or unverified:** how Qualcomm's own qcdx Windows driver does it, Galaxy Z Fold3 Windows GPU work, and any Mu-Silicium/Renegade GPU KMD.
    WOA-Project device packs ship Qualcomm's signed reference drivers (https://github.com/WOA-Project/SurfaceDuo-Drivers/releases); no open KMD exists there.

### (d) Traps ahead for v1.0 (Turnip on WDDM)

1. **Ring framing per submission (conformance; Turnip assumes it).**
   - KGSL on ruan's own kernel frames every IB list with BOTH, then SET_MARKER, then BR (`/DATA/tank/ruan-linux/android_kernel_xiaomi_sm7435/drivers/gpu/msm/adreno_gen7_ringbuffer.c:54-84, 279-286`: `CP_THREAD_CONTROL CP_SYNC_THREADS|CP_SET_THREAD_BR` / `…BOTH`).
   - Upstream `a7xx_submit` (a6xx_gpu.c:484): BR → (pagetable) → BOTH → `SET_MARKER 0x101` → IBs → `CP_SCRATCH(2)=seqno` → BR CCU_INVALIDATE_DEPTH/COLOR → fence `CP_EVENT_WRITE CACHE_CLEAN|IRQ(31)|TS(27)` → BOTH → `SET_MARKER 0x100`.
   - A710 has no concurrent binning (`adreno_is_gen7_no_cb_family`), so use KGSL's BR-only fence epilogue, not upstream's BV fence plus `CP_WAIT_TIMESTAMP`.
   - The macOS ring (UniXNU a7xx_submit) did use BV fences, and BV worked there (`GPU-METAL-PORT.md:139,143`). Both work; BR-only is simpler.
   - Turnip's own IBs use `tu7_set_thread_br_patchpoint` (BR|CONCURRENT_BIN_DISABLE = 0x08000001) and `tu7_set_thread_both_patchpoint` (mesa `tu_cmd_buffer.cc:566-604`).
   - The OnePlus Open KMD needed `RbEmit(rb, 0x08000003) /* CONCURRENT_BIN_DISABLE | CP_SET_THREAD_BOTH */` before IBs ("g433 init left THREAD=0!", `a740_wddm_bridge.c` HwSubmit ~L811). Add it before Turnip's first draw.
2. **Fences must be end-of-pipe, not parse-time.**
   - Today the fence is a ring `CP_MEM_WRITE` (`GpuCoreSubmitIb`). That lands when the CP parses it, before 3D work retires.
   - Use `CP_EVENT_WRITE` CACHE_CLEAN with TS (0x88000031 incl. IRQ), as KGSL, upstream, macOS `RingFenceIrq` and OnePlus Open do.
3. **Interrupts.**
   - GPU IRQ: SPI 300, level, INTID 332 (live DT `kgsl_3d0_irq`; `macOS/docs/research/gpu-irq/plan.md` §1). Under Gunyah, other HLOS SPIs reach EL1 (UFS SPI 265 proven); SPI 300 itself is still unproven on any OS.
   - Mask `RUAN_A710_GEN7_INT_MASK` (bits 1,6,7,8,9,15,17,20,22,23,24,25,28; already written).
   - In DxgkDdiInterruptRoutine: read INT_0_STATUS (0x201), write it to INT_CLEAR_CMD (0x37) before returning so the level line drops, then call DxgkCbNotifyInterrupt with DMA_COMPLETED on bit 20/17. Treat bit 23 HANG_DETECT and bit 9 CP_HW_ERROR as faults.
   - Storm guard as in plan.md §6.
   - Until the ACPI GPU0 node gets an Interrupt resource, keep the 1 ms DPC poll (v0.9). OnePlus Open still polls (interrupts masked).
4. **TDR / reset.** Today a hang is permanent until a power cycle (macOS memory note; plan risk).
   - Port sheng's `gpuRestart` (`macOS/host-work/vg/UniXNU-sheng/package/GpuPowerProbe.cpp:1643-1690`): `CP_SQE_CNTL=3` → GBIF bus halt (incl. GX side) → `RBBM_SW_RESET_CMD`(0x043)=1, ≥100 µs, =0 → hw_init → ring restart → `CP_SQE_CNTL=1` → ME_INIT + idle → `CP_SET_SECURE_MODE 0` if zap was loaded. The GMU keeps running and the OOB GPU_SET vote stays.
   - Map it to DxgkDdiResetFromTimeout / DxgkDdiRestartFromTimeout. ResetEngine can return "not supported" at first, so dxgkrnl falls back to an adapter reset.
   - Upstream `a6xx_recover` (a6xx_gpu.c:1569) instead power-collapses CX via genpd. Don't copy that: our GDSC/GMU ownership differs under Gunyah.
   - Hang detection: RBBM_INTERFACE_HANG_INT_CNTL is already (1<<30)|0xcfffff. macOS added a 50 ms watcher that snapshots IB1 words before the client frees them (`GPU-METAL-PORT.md:140-145`). Do the same in the TDR path: dump IB1 base/rem, CP_ROQ_IB1_STATUS and the IB head words before dxgkrnl tears down allocations.
5. **Preemption.**
   - Report none: no mid-DMA preemption, GraphicsPreemptionGranularity = DMA_BUFFER_BOUNDARY, one ring.
   - KGSL lists ADRENO_PREEMPTION for gen7_3_0 (ruan tree `adreno-gpulist.h:2151`), but ruan's live DT has `gpu-preempt=0` (`GPU-METAL-PORT.md:10`). Real preemption needs CP_SET_PSEUDO_REG save areas (ctxt record 862K in lnx.15), CP_SET_AMBLE and CP_CONTEXT_SWITCH_YIELD. Defer.
   - v0.9b already fixed "no fake completion on preempt" (STATE.md 06:04). Keep DxgkDdiPreemptCommand completing only fences the GPU really wrote.
6. **IFPC / fenced WPTR.**
   - ruan's KGSL gen7_3_0 has `ADRENO_IFPC | ADRENO_ACD` (`adreno-gpulist.h:2150-2152`). That contradicts the `RuanA710HwInit.h:4` comment "no IFPC/ACD/preemption"; fix the comment.
   - We never enable IFPC through HFI, so GX stays up. If power management ever adds it, every CP_RB_WPTR write must be fenced (KGSL `gen7_fenced_write` checks GMU_AHB_FENCE_STATUS) or it is dropped.
7. **Per-process page tables.**
   - `CP_SMMU_TABLE_UPDATE` needs the SCM CP SMMU aperture, which serves context bank 0. Upstream hard-codes CONTEXTBANK 0 and calls `qcom_scm_set_gpu_smmu_aperture(0)`; KGSL also writes CB0 CONTEXTIDR through it.
   - ruan's GPU lives on **bank 2** (HLOS owns banks 0-5; Gunyah refuses SMR mask 0x402 and GR1 teardown writes: `GPU-METAL-PORT.md:79,143`, IPADOS-BRINGUP §19).
   - So, like macOS mode 1: the CPU switches TTBR0 between submissions after the GPU is idle (wait-all), then TLBIASID + sync. Every map/unmap of a live table needs a bank TLB invalidate by ASID (macOS `gpu-tlbiall=2`, fixed `wc4 uc1 wc1`; `:42-47,95`).
   - For WDDM: start with one GPU VA space (GpuMmu off, aperture/segment model, as now). WDDM 2.x GpuMmu/IoMmu with per-process VA is a later step, and its context switch would have to be CPU-driven at DMA-buffer boundaries.
8. **Memory coherency.**
   - A710 is IOCOHERENT in KGSL, but our PTEs are Normal-NC outer-shareable (MAIR 0x44).
   - macOS lesson: a cacheable alias of a write-combined page can write back stale lines over GPU-visible data. The result was zeroed IB words and a silent CP hang (rbu77→rbu79, fixed by one `dc civac` of each WC buffer at allocation, `GPU-METAL-PORT.md:146-151`).
   - On Windows, the kernel linear map may alias allocations we map non-cached. Allocate GPU-visible memory as WriteCombined/NonCached (MmAllocatePagesForMdlEx with MmWriteCombined), or clean+invalidate at allocation and keep Patch's `dc cvac` of the DMA buffer.
9. **UCHE/GMEM/HBB/UBWC values Turnip must be told** (Turnip reads them as KGSL properties: `tu_knl_kgsl.cc` ~L2144-2181):
   - **Highest bank bit 14, not 15.** ruan is LPDDR4X; KGSL `gen7_init` overrides 15→14 for ddrtype 7. Mesa FD710 has 15. Already decided in GPU-STATE.md.
   - **GMEM base 0, not 16 MiB.** The ruan tree has `.uche_gmem_alignment = 0` (`adreno-gpulist.h:2155`), and macOS rbu54 used gmem_base 0 with no UCHE_GMEM_RANGE writes. The online lnx.15 tree has SZ_16M; ruan's own kernel wins.
   - macOS warning: a GMEM base of 0x100000 overlapped the SQE IOVA (`GPU-METAL-PORT.md:55`). Keep the kernel IOVAs out of any GMEM window you report.
   - **UBWC off** at first. The macOS Turnip default was `TU_DEBUG=sysmem,noubwc,nolrz` (`:134`); Vauzi-17/710 recommends sysmem for A710 (`:22-24`).
   - UCHE_CLIENT_PF: KGSL writes BIT(7)|1, ruangpu writes 1. Minor.
   - Wrong UCHE offsets made every UCHE write vanish on macOS (a5xx offsets in RuanA710Regs.h before rbu49, `:48-49`). The current gen7 offsets are correct; don't regress them.
10. **UMD shape.**
    - The OnePlus Open route is Turnip/freedreno over `D3DKMTEscape` carrying msm-DRM-like ioctls (GEM_NEW, GEM_SUBMIT, WAIT_FENCE), with no WDDM sync objects. That is the quickest route and matches our v0.11 plan ("Escape msm core").
    - Upstream Mesa has no WDDM kernel backend. The only lead is gfxstrand's draft MR !29945 "Vulkan WDDM2 device support" (MIT, open), which has WDDM2 monitored-fence `vk_sync`.
    - The ICD needs a Vulkan loader registration (HKLM\SOFTWARE\Khronos\Vulkan\Drivers JSON, or the adapter's VulkanDriverName registry value) and an arm64 build (llvm-mingw decided).
    - Pipeline compiles on the device are slow (macOS ~17-19 min first boot with cold caches, `:109,123`). Ship or persist the ir3 cache.
11. **ME_INIT bit 11.** KGSL sends mask 0x94b on gen7_3_0 (bit 11 when !dms_enabled; lnx.15 gen7_cp_init_cmds L248); ruangpu sends 0x14b. This has worked so far. Align it only if a firmware feature misbehaves.
12. **GBIF_CLIENT_QOS:** gen7_3_0 uses 0x3 (KGSL gen7_start), not upstream's 0x2120212. The macOS GBIF table matches gen7_3_0 (`:64`).

## 2. Survey of our macOS/iPadOS GPU work (lessons -> Windows)

| lesson | where | status on Windows |
|---|---|---|
| CX GDSC power-up, then ms delay before SMMU reads (boot-time g3 reset was timing) | macOS/docs/research/gpu-dev/README.md:134-135 | applied G1 (5 ms + snoc_dvm gate) |
| HLOS owns SMMU banks 0-5 / SMRs 0-5; GR1 teardown write froze (SEA); never tear down | gpu-dev/README.md:244-257, IPADOS-BRINGUP.md §19 L195 | applied (bank 2 slot 1, never torn down) |
| GMU on bank 1 SID 5 mask 0x400; fsr 0x400 with HFI working is normal | IPADOS-BRINGUP §20, gpu-dev/README.md:208 | V G2a |
| Contiguous GPU pool (macOS 16 MiB reserved at 0x8B8B00000), WC Normal-NC | gpu-dev/README.md:233-239 | Windows uses MmAllocateContiguous WC pool |
| gen7 register offsets, not a5xx (UCHE, CP_AHB_CNTL, GBIF_HALT) | GPU-METAL-PORT.md:48-49 | applied |
| TLB invalidate by ASID after every map/unmap (stale `wc4 uc1 wc1`) | GPU-METAL-PORT.md:42-47,95 | applied (TLBIASID+TLBIALL+sync) |
| Tables built before the bank is live (walk cache) | Windows v0.8b→b2 (GPU-STATE) | applied |
| User vs privileged PTEs | RuanGpuPower.c:1384-1402 | applied v0.9b (the fix) |
| SECVID TSB zero | RuanGpuPower.c:1324-1329, GPU-METAL-PORT.md:65-66 | applied G3; did not change behaviour on either OS |
| TRUST_CNTL write = SEA; zap + CP_SET_SECURE_MODE 0 is the only exit | GPU-METAL-PORT.md:68-72,90-98 | applied v0.10 |
| Zap: segments before init_image, ignore is_supported, no SHM bridge, private metadata page, SPMI quiet | GPU-METAL-PORT.md:72,85-86,98; windows/research/gpu.md:111-115 | applied v0.10 |
| GMEM base 0 (KGSL gen7_3_0), not 16 MiB / 0x100000 | GPU-METAL-PORT.md:55,61-62 | to tell Turnip (v1.0) |
| WC buffer cache alias -> zeroed IB words -> silent CP hang (RBBM 0x800005) | GPU-METAL-PORT.md:146-151 | watch in v1.0 (allocation attributes) |
| GPU cannot write the GOP framebuffer at 0xB8000000 (firmware-owned low bank: hang, no fault) | GPU-METAL-PORT.md:129 | relevant for display ownership: scan out from our own memory |
| Hang = permanent until power cycle without a restart hook; port sheng gpuRestart | GPU-METAL-PORT.md:130,137; GpuPowerProbe.cpp:1643-1690 | todo (TDR) |
| SPI 300 IRQ path and storm guard | macOS/docs/research/gpu-irq/plan.md | todo (needs ACPI Interrupt resource) |
| What finally worked on macOS: rbu65 `SUBMIT n982 ibs1310`, backboardd rendering via Turnip/metal2vulkan; rbu79 no hang 10+ min | GPU-METAL-PORT.md:107,151 | the reference end state |

## 3. Online prior art

| project | URL | licence | proves | copy/check |
|---|---|---|---|---|
| Linux drm/msm | https://github.com/torvalds/linux/tree/master/drivers/gpu/drm/msm/adreno | GPL-2.0 | a7xx hw_init order, `a7xx_submit`, zap with TRUST_CNTL fallback, `a6xx_recover`, A7XX_INT_MASK. **No A710** (a7xx_catalog has A730/A722/A740/…; A702 is in a6xx_catalog with a702_zap.mbn); no sm7435/parrot DT | sequences as reference only (GPL; reimplement) |
| KGSL graphics-kernel | https://git.codelinaro.org/clo/la/platform/vendor/qcom/opensource/graphics-kernel (gfx-kernel.lnx.15.0.r12-rel) + ruan's own tree /DATA/tank/ruan-linux/android_kernel_xiaomi_sm7435/drivers/gpu/msm | GPL-2.0 | gen7_3_0 = A710 (`a710_sqe.fw`, `gmu_gen70000.bin`, `a710_zap`, gen7_0_0 protect list, no-CB family, legacy ringbuffer dispatch rather than hwsched: good for WDDM) | ring framing, fence event 0x88000031, CP_PROTECT form; **ruan tree wins over lnx.15** (gmem alignment 0) |
| Mesa freedreno/Turnip | https://gitlab.freedesktop.org/mesa/mesa | MIT | FD710 (freedreno_devices.py ~L986-1104: chip 0x07010000, a7xx_gen1, 512K, num_ccu 1, hbb 15, a710_raw_magic_regs); tu_knl_kgsl.cc property queries; thread patchpoints | the UMD; feed hbb 14 + gmem 0 |
| Mesa MR !29945 | https://gitlab.freedesktop.org/mesa/mesa/-/merge_requests/29945 | MIT (draft) | WDDM2 enumeration + monitored-fence vk_sync | later, if moving off Escape |
| OnePlus Open Windows | https://github.com/kevinshroff/oneplus-open-windows | **none (reference only)**; tu_knl_wddm.cc MIT | A740 WDDM 1.3 KMD with DWM composed, Turnip/Zink/DXVK; zap via direct SMC in the KMD; THREAD BOTH before IBs; Escape-based UMD; polled completion; no TDR/PM | design confirmation; read tu_knl_wddm.cc (MIT) for the Escape ABI shape |
| WOA-Project / Mu-Silicium / Renegade | https://github.com/WOA-Project | various | ship Qualcomm's signed reference drivers (e.g. SurfaceDuo-Drivers); no open GPU KMD found | nothing to copy |
| Dozen (dzn) | in Mesa | MIT | Vulkan on D3D12: the opposite direction | not useful |
| postmarketOS | wiki (now wiki.nura.eco) | n/a | SM7435 = parrot/netrani, Redmi Pad Pro = xiaomi-dizi; no GPU bring-up | nothing |

Not verified: Galaxy Z Fold3 Windows GPU (agcarbajo), qcdx's zap handling, and "sheng"/"amethyst" upstreams beyond our local copies.
In our notes, sheng = UniXNU's SM8550 XNU port (`macOS/host-work/vg/UniXNU-sheng`) and amethyst = its Adreno 810 XNU port, whose AmethystSmc.c is the source of RuanZap.h.

## 4. Suggested next checks (cheap, in order)

1. In the v0.11 ring path, add the BOTH → SET_MARKER → BR prologue and the BR `CP_EVENT_WRITE` 0x88000031 fence epilogue (the KGSL ruan tree is the model). Keep the polled DPC.
2. Extend GpuCorePostMortem with RBBM_STATUS3 0x213, CP_ROQ_IB1_STATUS 0x93a, CP_SQE_STAT 0x908/0x909 and the TSB readbacks 0xf800-0xf803 / 0xfc00. That way a future silent stall says whether the IB fetch completed.
3. One deliberate negative test (optional): map one IB page PRIV again and see whether any register shows the denied access. This answers the "no fault" unknown.
4. Before Turnip: a raw IB that does a UCHE-path write (e.g. CP_EVENT_WRITE CACHE_CLEAN to a user page, or a tiny blit) with trust_cntl 0. This proves the post-zap 3D path on Windows, the step macOS needed rbu62b for.
