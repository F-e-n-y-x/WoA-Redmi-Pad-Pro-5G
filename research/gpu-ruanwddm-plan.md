# ruanwddm v0.7+: the WDDM adapter owns the GPU (plan)

2026-12-05, after **G3 passed** (Route W go/no-go). Tags: V seen, I inference. Device facts: `../GPU-STATE.md`. Driver so far: `gpu-ruanwddm.md`.

## Where we stand (V)
- ruangpu (KMDF test driver) on Windows: power (G1), GMU boot + HFI (G2a), rail votes + GX on (G2b), hw_init, SMMU bank 2 stream 0, SQE,
  ring, ME_INIT, CP_NOP + CP_MEM_WRITE read back 0xC0FFEE01 (G3, 04:57). All in one armed device start, polled, no interrupts.
- ruanwddm (WDDM 1.3 render-only, ACPI\RUAN0016 in out/uefi-gpu-wddm.img): DDI table accepted, passes AddAdapter once the UMD-name values
  exist (v0.5); v0.6 (CreateDevice fix, INF UMD names) is on the device next. It does not touch the GPU yet.
- Open: the 04:47 boot reset into Android 26 s after boot, before G3 was armed (nothing GPU was touched; no event 41). Unexplained; keep an
  eye on it, not attributed to ruangpu/ruanwddm (I).

## Rules for every step below
- Root\RuanGpu disabled in every ruanwddm GPU boot (both would claim SMMU banks 1/2 and the GMU). The scripts check and refuse.
- Every GPU step stays behind the existing guards: Arm one-shot (cleared + flushed first), >= 2 min after boot, flushed status line before
  each access, Allowed() whitelist for every register write. A new knob `Parameters\GpuMaxStep` (default 0 = v0.6 behaviour).
- Each version is one boot test with a clear pass line; warm restart between GPU boots (G2b showed the warm reset clears GMU/GX state).
- CrashControl AutoReboot = 1 now: a bugcheck reboots to fastboot; the minidump + AddLog/Status give the offset (as for v0.5).

## v0.7: ruanwddm runs the proven bring-up at StartDevice
- **Source split (no behaviour change):** move ruangpu.c steps 1-4 (+ helpers: windows, Allowed/Rd/Wr/Poll, pool, firmware loader,
  SMMU context, HFI, hw_init, Submit) into `drivers/ruangpu/gpucore.c/.h`. Host-specific parts become callbacks: status line (Say), the
  registry handle, Delay. ruangpu.c keeps the KMDF plumbing and includes gpucore; ruanwddm.c includes the same gpucore. Rebuild ruangpu
  and check its strings/size so G0-G3 stay reproducible (I: the code moves, the logic does not).
- ruanwddm StartDevice (armed, GpuMaxStep 1..4): gpucore steps 1..N, every line into the ruanwddm Status. Register windows still mapped
  at fixed addresses (the ACPI _CRS covers only 0x3D00000+0xE0000; GCC 0x181000/0x162000, PDC 0xB270000, cmd-db 0x80860000 are not in
  _CRS: keep the fixed mapping now, add them to _CRS in a later image) (I).
- StopDevice/RemoveDevice: as ruangpu: after any SMMU write nothing is powered off and the pool is not freed (reboot to power off).
- **Pass (v07):** Status has the G3 lines (`scratch[0] = c0ffee01`, `step 4 ok`) inside the WDDM adapter, and the adapter stays started
  as far as v0.6 got.

## v0.8: the aperture segment is real (SMMU bank 2)
- Segment: one aperture segment, GPU VA 0x80000000, 256 MiB, mapped through the stream-0 page tables of bank 2 (the G3 tables).
  The stream-0 page-table pool must grow: 256 MiB = 128 L3 tables = 512 KiB (today 0x40000 = 64 pages) (V, RuanGmuMmu.h 4K tables).
- BuildPagingBuffer:
  - MAP_APERTURE_SEGMENT: CPU writes the PTEs for the MDL pages (attrs 0x603 RW / 0x683 RO), then TLBIALL + TLBSYNC on bank 2's context
    (the G3 `TlbSync`). Documented pattern for aperture segments: the driver programs its aperture page table at paging time (I).
  - UNMAP_APERTURE_SEGMENT: PTEs back to invalid (or the dummy page dxgkrnl passes), TLB invalidate.
  - FILL / TRANSFER: first as CPU fallback inside the paging path (interim, documented with a `shortcut:` comment), later as CP packets
    (CP_MEMCPY 0x75 was proven on macOS rbu S5).
- CreateAllocation: accept non-standard allocations with private data size 0; describe them in segment set {1} (the aperture);
  standard allocations (GDI/primary) stay refused (render-only).
- **Pass (v08):** dxgkrnl's own startup allocations succeed; Status shows MAP_APERTURE_SEGMENT ops with PTE counts and no SMMU fault.

## v0.9: SubmitCommand on the ring, real fences
- DMA buffers: in the aperture (DmaBufferSegmentSet = the aperture) so they have a GPU VA.
- SubmitCommand: append CP_INDIRECT_BUFFER(dma GPU VA, size) + CP_MEM_WRITE(fence page, SubmissionFenceId) to the ring, kick WPTR.
- Completion: a 1 ms timer DPC reads the fence page and reports DMA_COMPLETED through DxgkCbSynchronizeExecution/NotifyInterrupt (the
  v0 software path, now with the real fence value). Interrupts later (v1.1).
- Preemption: none in hardware; PreemptCommand waits for the ring to drain and reports the last completed fence (granularity stays DMA
  buffer boundary).
- TDR: hang detection via RBBM_INTERFACE_HANG_INT_CNTL status + rptr stall; ResetFromTimeout can only fail (no GPU reset path yet, as on
  macOS): the adapter is lost until reboot (documented).
- **Pass (v09):** paging buffers and a test DMA buffer complete through the CP; fence page == last SubmissionFenceId.

## v1.0: user mode (Vulkan through Turnip)
- Turnip WDDM backend: OnePlus `tu_knl_wddm.cc` (MIT) + `topazgpu_wdm.c` escape channel (MIT), attribution kept; Mesa main has FD710
  (report **hbb 14** from the KMD, not Mesa's table 15). UMD = the Vulkan ICD (UserModeDriverName stays the D3D placeholder until a D3D UMD).
- **Pass (v10):** a headless Vulkan compute/clear test writes a buffer the CPU reads back.

## Later
- v1.1 interrupts: `Interrupt` SPI 332 in the GPU0 _CRS + a real ISR (RBBM INT_0 status/clear), fence completion from the ISR.
- Display ownership (VidPN on the GOP buffer, one fixed mode), then DWM on the GPU (needs a D3D UMD: Zink/D3D-on-Vulkan or Mesa d3d10umd).
- Power: GMU idle / GX collapse between submissions; zap (step 5) when secure buffers are needed.

## 2026-12-05 v0.7 built (not yet run)
- **gpucore split (minimal):** ruangpu.c is the core. Its KMDF plumbing is behind `#ifndef RUANGPU_CORE_ONLY`; the former GpuPrepare/
  GpuRelease bodies after the Arm/2-minute checks are now `GpuCoreRun(key, maxStep, step3Part, armValue, host)` and `GpuCoreRelease()`
  (`drivers/ruangpu/gpucore.h`). ruangpu's KMDF path calls them with the same checks and order (status-last copy, start line, Arm clear,
  map, steps, run ended); only the start line text changed (`ruangpu 1.0.0.4 start (ruangpu): MaxStep …`). ruangpu 1.0.0.4 rebuilt
  (rc 0 /WX, catalog + sig ok). The tablet still has 1.0.0.3 (same logic); the gpu pkg was not changed.
- **ruanwddm 0.0.0.8:** builds ruangpu.c with -DRUANGPU_CORE_ONLY + AdrenoHfi.c into the WDDM driver (core object exports only
  GpuCoreRun/GpuCoreRelease, no KMDF symbols). StartDevice (armed) runs `GpuCoreRun(pkey, GpuMaxStep (cap 4), 0, NULL, "ruanwddm")` once
  per boot (static owner flag); lines go to `RuanGpuStatus` in ruanwddm's Parameters; StopDevice calls GpuCoreRelease. INF copies the
  three firmware files to System32\drivers\ruangpu (same path as ruangpu.inf) and sets GpuMaxStep 0 (no-clobber). Catalog 6 tags.
- **Run (`67-wddm-v07.ps1`, test v07, GpuMaxStep 4):** fresh warm boot of out/uefi-gpu-wddm.img in which ruangpu was not armed; refuses if
  ruangpu Arm != 0, checks driver version, service image and firmware hashes; at 150 s disables Root\RuanGpu with devcon, sets GpuMaxStep,
  one armed start, sets GpuMaxStep back to 0, logs Status + RuanGpuStatus (`gpu:` lines) + AddLog + DxgKrnl-Admin, re-enables Root\RuanGpu.
- **Pass:** `gpu:` lines identical in substance to G3 (`step 3 ok: … GX powered`, `scratch[0] = c0ffee01`, `step 4 ok`, `run ended: all
  requested steps ok (MaxStep 4)`) and `GPU bring-up -> 00000000` in Status; the adapter itself fares as v0.6 did (whatever that shows).

## 2026-12-05 v0.6 result and v0.7a (setup class)
**v0.6 (05:04, V):** no crash. StartDevice -> DRIVERCAPS -> QAI 1 ok -> QAI 47 C00000BB -> GetNodeMetadata -> CreateDevice (flags 1) ->
CreateContext node 0 (flags 1) -> QAI 5 (QUERYSEGMENT3) twice ok -> QAI 10 ok -> DestroyContext -> DestroyDevice -> StopDevice.
DxgKrnl-Admin 549: "The driver stack doesn't match the expected driver model", reason **StartAdapter_PostDeviceIsRenderOnly**.
So dxgkrnl built the whole adapter (system device + context + segments) and then refused it *because* it is render-only in this setup.
**Reading (I):** the only Microsoft render-only WDDM driver, inbox `basicrender.inf`, is `Class=System` {4d36e97d} (V, local copy);
ruanwddm was `Class=Display`. A Display-class devnode reporting 0 VidPN sources is the likely "driver model mismatch".
**v0.7a = ruanwddm 0.0.0.9:** only the INF class changes (System {4d36e97d}); the software-key UMD values move with it (HKR = the new
class's driver key; dxgkrnl opens it through PnP, class-agnostic). `68-wddm-v07a.ps1` = `wddm-v07.ps1 <self> 0 v07a`: same flow as v07,
**GpuMaxStep 0 (no GPU access)**, so it can run in any uefi-gpu-wddm.img boot, also after v07. (Fixed in the script: an explicit 0 was
read as "absent" and became 4.) Pass: device OK, 549 gone, Status continues past DestroyDevice (dxgkrnl keeps the adapter).
If it still fails with the same reason: next candidates are a WDDM 2.x render-only (MCDM-style caps) or giving the adapter one VidPN
source (display+render) — to be decided with that result.

## 2026-12-05 v07 result and the POST-device rule (v0.8a)
**v07 (05:12, V):** `version check 0.0.0.9`, `GpuMaxStep now 4`, `GPU bring-up -> 00000000`, gpu: step 1-4 ok, `scratch[0] = c0ffee01`,
`run ended: all requested steps ok (MaxStep 4)` = **gpucore works inside the WDDM driver**. The adapter still ended with 549
StartAdapter_PostDeviceIsRenderOnly, also in Class=System.
**Why (V, dxgkrnl.sys 10.0.26100 from our WinPE boot.wim + Microsoft public dxgkrnl.pdb from msdl, read only):**
dxgkrnl tracks an adapter flag `PostDevice` and has reasons `StartAdapter_FdoIsNotAPostDevice` / `StartAdapter_PostDeviceIsRenderOnly`.
`DpiFdoDetectPostDevice` (RVA 0x1E42D8) decides it:
1. VMBus bus type, or an internal FDO flag -> POST.
2. `DpiAcquirePostDisplayInfoFromBgfx` (boot framebuffer); IRP_MN_QUERY_RESOURCE_REQUIREMENTS of the device; a CmResourceTypeMemory(/Large)
   range covering the whole framebuffer -> POST.
3. Else, **bus type GUID_BUS_TYPE_ACPI -> POST, unless RtlQueryRegistryValues(RTL_REGISTRY_CONTROL, "GraphicsDrivers",
   "DisableAutoAcpiPostDeivce" [sic], REG_DWORD) is nonzero.**
Our GPU0 has no framebuffer in _CRS but is ACPI, so rule 3 made it the POST device, and a POST device must not be render-only. So neither
earlier candidate (MCDM, display+render) is needed for this: **`HKLM\SYSTEM\CurrentControlSet\Control\GraphicsDrivers\
DisableAutoAcpiPostDeivce = 1`** keeps GPU0 a non-POST render-only adapter (BasicDisplay stays the POST/display device).
**v0.8a:** driver unchanged (0.0.0.9); `wddm-v07.ps1` gains a 4th arg `noacpipost` (logs whether the tablet's dxgkrnl.sys contains the value
name, sets it, then the same armed start). Wrapper `6a-wddm-v08a.ps1` = `wddm-v07.ps1 <self> 4 v08a noacpipost` (fresh warm boot; use 0
otherwise). Rollback: `69-wddm-remove.ps1` now also deletes the value.
**Pass:** `this dxgkrnl.sys contains DisableAutoAcpiPostDeivce: True`, value 1, gpucore lines as v07, then **no 549**, device OK, and Status
continuing after DestroyDevice (dxgkrnl keeps the adapter) / dxdiag listing it as a second adapter.

## 2026-12-05 v0.8a PASSED (adapter accepted) and v0.8b (aperture, KMD-only)
**v0.8a (05:17, V, windows/logs/wddm-v08a-20261205-0520.txt):** DisableAutoAcpiPostDeivce = 1, 0.0.1.0, gpucore -> 0 (c0ffee01, GX on), then
QAI 1, 47 (C00000BB), GetNodeMetadata, CreateDevice, CreateContext, QAI 5 x2, 10, QAI 24 (NODEPERFDATA) / 25 (ADAPTERPERFDATA) x5 -> C00000BB
(optional per MCDM; left refused), **adapter stays started**, ACPI\RUAN0016 OK (Class System) a minute later; DWM unchanged.
**Windows now has a WDDM adapter that owns the Adreno 710.** Note: once started, GMU + GX stay on until reboot (battery/heat).
**v0.8 split (advisor):** v0.8b = aperture alone, KMD-only proof; v0.8c = the dxgkrnl allocation/Render path + a D3DKMT user tool.
**v0.8b (ruanwddm 0.0.1.1 + gpucore 1.0.0.5):**
- gpucore: `GpuCoreApertureInit/Map/Unmap`, `GpuCoreMemWrite`, `GpuCoreApertureSelfTest` (gpucore.h). Aperture = GPU VA 0x80000000 + 64 MiB
  on the stream-0 tables of bank 2; unmapped pages -> a pool dummy page (0xAB000); PTE writes via ruan_pt_remap_attr, then DSB + TLBIALL +
  TLBSYNC (TlbSync now logs a TLBSTATUS timeout instead of ignoring it). Refused unless step 4 passed in this driver load (`cpReady`).
- 64 MiB fits the existing 64-page s0Pt pool: step 4 uses L1 + 1 L2 + 1 L3; the aperture adds 1 L2 + 32 L3 (logged as `page tables used
  a -> b of 64`).
- Self-test (KMD pool pages only, no dxgkrnl MDLs): map test page 0xAC000 at 0x80000000, CP_MEM_WRITE A9E7A001 -> test page reads it;
  unmap, CP_MEM_WRITE A9E7B002 to the same GPU VA -> dummy page gets it, test page keeps A9E7A001 (proves the TLB invalidate).
- ruanwddm: QUERYSEGMENT3 + ApertureSegmentCommitLimit = 64 MiB; after gpucore ok with GpuMaxStep 4: aperture init + self-test (Status +
  RuanGpuStatus lines). INF now writes DisableAutoAcpiPostDeivce=1 (HKLM AddReg) itself; Arm gating stays: an unarmed boot-time start
  that bugchecks would loop (v0.5's CreateDevice bug would have). An `AutoStart` knob (stub at boot, never GPU steps) only on explicit OK.
- Run: `6b-wddm-v08b.ps1` (fresh warm boot). Pass: `aperture: GPU VA 80000000 + 4000000 … used 3 -> 36 of 64`, `test page[0] = a9e7a001`,
  `… dummy[0] = a9e7b002`, `aperture self-test ok`, `aperture self-test -> 00000000`, adapter stays started as v0.8a.

## 2026-12-05 v0.8b result and v0.8b2
**v0.8b (05:27, V):** adapter started, step 4 ok, aperture init `page tables used 3 -> 36 of 64`; self-test: CP_MEM_WRITE to 0x80000000
consumed (rptr 20/20, cp_hw_fault 0) but `test page[0] = 0, dummy[0] = 0`, `smmu gpu fsr 00000402 far 0000000080000000 fsynr0 00040030`
= translation fault (FSR.TF; bit 10 is the format field macOS also saw), write, at the aperture base, PLVL 0.
**Reading (I):** the stream-0 L1 table (4 entries, one cache line) was walked and cached while step 4 ran from 0x40000000, with L1[2]
invalid; the aperture's L1[2]/L2/L3 were written while the bank was live and the CB TLBIALL did not evict that walk-cache line.
(ID0 bit 26 ATOSNS = 1: no hardware ATS probe to confirm.) The SMMU saw FAR 0x0000000080000000 (no sign extension).
**v0.8b2 (ruanwddm 0.0.1.2, gpucore 1.0.0.6), two mitigations (a pass will not say which one mattered):**
1. `GpuCoreApertureReserve(bytes)` before GpuCoreRun: step 4 builds all aperture tables (-> dummy) **before SmmuContext enables the bank**;
   later map/unmap change leaf PTEs only (the unmap half of the self-test checks leaf invalidation).
2. Aperture base **0x50000000** (same L1 entry and L2 table as the proven 0x40000000 mappings; macOS mapped the GOP buffer at 0x50000000
   on this bank, IPADOS-BRINGUP §21).
Plus: TlbSync also writes CB_TLBIASID (ASID 0) before TLBIALL; FSR cleared (W1C) before the self-test and after a failure; CPU walk of
the tables + live TTBR0/TCR/SCTLR/FSR logged for the aperture base and for the working scratch VA (`walk …` lines).
**Run:** `6c-wddm-v08b2.ps1` (fresh warm boot). Pass: `aperture tables: GPU VA 50000000 + 4000000 … used 3 -> 35 of 64 (before the bank
is enabled)`, `test page[0] = a9e7a001`, then `dummy[0] = a9e7b002`, `aperture self-test ok`. If it fails, the `walk` lines tell whether the
tables are as intended and what the bank registers hold.

## 2026-12-05 v0.8b2 PASSED (aperture) and v0.8c (dxgkrnl allocation path + D3DKMT tool)
**v0.8b2 (05:35, V, windows/logs/wddm-v08b2-20261205-0537.txt):** tables built before the bank went live (used 3 -> 35 of 64); walk at
0x50000000: l1 …9003 l2 …bb003 l3 …263603; ttbr0 00000009782b8000 tcr 00800020 sctlr 27 fsr 400 (no fault); after map l3 …264603;
CP write 1 -> `test page[0] = a9e7a001, dummy[0] = 0`; after unmap CP write 2 -> `test page[0] = a9e7a001, dummy[0] = a9e7b002`;
`aperture self-test ok`; adapter stays started. **The aperture works: map, GPU write, unmap with an effective TLB invalidate.**
**v0.8c = ruanwddm 0.0.2.0 + `tools/wddmtest.exe`:**
- UMDRIVERPRIVATE dword 0 = 'RUAN' (`ruanwddm_priv.h`), so a D3DKMT client can find the adapter.
- CreateAllocation: only `RUAN_ALLOC_PRIV {magic, size}` (<= 16 MiB), size rounded to 4 KiB, aperture segment 1 for read/write, preferred
  segment 1, CpuVisible, **not Cached** (GPU sees the aperture Normal-NC); DestroyAllocation frees; OpenAllocation binds via
  DxgkCbGetHandleData(DXGK_HANDLE_ALLOCATION).
- BuildPagingBuffer: MAP_APERTURE_SEGMENT -> PFNs from the MDL (+MdlOffset) -> GpuCoreApertureMap in chunks of 32; UNMAP -> GpuCoreApertureUnmap;
  with `Parameters\MapWriteTest` 1 the CP writes `C0DE0000|page` into the first dword of each mapped range. shortcut: FILL/TRANSFER/DISCARD
  logged and skipped (no CPU/CP copy yet). If the aperture is not up (GpuMaxStep < 4) map/unmap only log.
- Render: copies the client's command bytes into the DMA buffer unchanged, advances pDmaBuffer, writes no patch entries (test-only:
  raw user command words, behind Arm). SubmitCommand still completes in software (v0.9 = the ring).
- wddmtest.exe (CRT-free, gdi32 D3DKMT, MIT): EnumAdapters2 -> magic -> CreateDevice -> CreateContext -> CreateAllocation 64 KiB -> Render
  (CP_NOP, allocation listed as written) -> Lock (waits for the submission) -> prints dword 0; exit 0 = `C0DE…` seen.
- Script: `wddm-v07.ps1 … tool` sets MapWriteTest 1, and after the armed start runs wddmtest.exe and logs the driver lines it caused (`st3:`).
  Wrapper `6d-wddm-v08c.ps1` (fresh warm boot).
- Pass: wddmtest `D3DKMTCreateAllocation -> 0`, `D3DKMTRender -> 0`, `D3DKMTLock -> 0`, `allocation dword0 = c0de00xx`, `RESULT: PASS`;
  driver lines `CreateAllocation[0]: 65536 bytes`, `OpenAllocation x1`, `paging MAP_APERTURE … x16 … -> 00000000`, `map write test … -> 0`, `Render: 8 bytes`.
**Noted for later (windows/ session):** DDR runs at the boot clock under Windows (1709 MHz = 3418 MT/s, nothing votes bus bandwidth); the
cmd-db/RPMh BCM path (MC0/SH0 addresses, HfiTables) could cast a DDR bandwidth vote to reach 4266 MT/s.

## 2026-12-05 v0.8c result and v0.9 (DMA buffers on the CP ring)
**v0.8c (05:44, V, windows/logs/wddm-v08c-20261205-0547.txt):** every D3DKMT call -> 0 (CreateDevice/Context, CreateAllocation 40000140,
Render, Lock, Unlock, Destroy*), driver lines CreateAllocation 65536 / OpenAllocation (create 1) / Render 8 bytes, allocations 1; but no
BuildPagingBuffer/MAP at all and `dword0 = 0` (MapWriteTest never fired). Two findings: (1) the "magic not seen" print was a wddmtest bug
(priv[0] evaluated before the call in the same argument list; the selection after the call worked); (2) VidMm never paged the allocation
in: with software completion and a CPU-visible aperture allocation, Lock went straight to the backing store (I).
**v0.9 = ruanwddm 0.0.3.0 + gpucore 1.0.0.7 + wddmtest (fixed):**
- gpucore: fence page (pool 0xAD000, GPU VA 0x400AD000, mapped in step 4 before the bank goes live); `GpuCoreSubmitIb(ibGva, dwords,
  fence)` (DISPATCH-safe, spinlock shared with the polled Submit): `CP_INDIRECT_BUFFER_PFE (0x3F), lo, hi, dwords` (as KGSL gen7
  adreno_gen7_ringbuffer.c) + `CP_MEM_WRITE fence -> fence page` + WPTR; `GpuCoreFenceRead`, `GpuCoreRingState`. shortcut: no ring wrap
  (~1000 submissions per boot).
- ruanwddm with Parameters\RingSubmit 1 (set by the script's `tool` mode): CreateContext DmaBufferSegmentSet = {aperture} so DMA buffers
  get GPU VAs; Render copies the patch list through; **Patch** writes `allocation.PhysicalAddress + AllocationOffset` (32-bit aperture GPU
  VA) at each PatchOffset and cleans the submitted DMA range to PoC (`dc cvac`); **SubmitCommand** sends every submission through the ring
  in order (aperture DMA buffers as an IB, others fence-only); a 1 ms timer DPC reports the fence page through
  DxgkCbSynchronizeExecution/NotifyInterrupt; QueryCurrentFence returns the fence page. Ring full -> software completion (counted).
- Summary line at DestroyAllocation (PASSIVE): patches + last allocation segment/address, ring IBs, fence-only, ring full, submitted/
  completed fence, fence page, rptr/wptr, RBBM status, CP_HW_FAULT, paging ops. Device class + driver key logged by the script.
- wddmtest: CP_MEM_WRITE (header 0x703d8003 = cp_type7_packet(0x3d,3), checked against the driver helper on the host) to a patched
  address on the allocation, value 600D600D; exit 0 only if Lock reads 600D600D.
**Run:** `6e-wddm-v09.ps1` (fresh warm boot). Pass: `submission mode: CP ring`, wddmtest `allocation dword0 = 600d600d`, `RESULT: PASS`,
summary `patches 1 (last allocation segment 1 pa 5xxxxxxx), ring IBs >= 1`, fence page == last submitted, cp_hw_fault 0.
**Risks (I):** user command words run with the ring's privileges (test only, behind Arm). A DMA buffer address that is not mapped faults
the SMMU and stalls the CP: fences stop, dxgkrnl's TDR (2 s) calls ResetEngine/ResetFromTimeout, which cannot really reset the GPU yet;
repeated TDRs can end in bugcheck 0x116 (AutoReboot 1 -> fastboot). The render-only adapter is not DWM's, so the desktop should be unaffected.

## 2026-12-05 v0.9 result and v0.9b
**v0.9 (05:54, V, windows/logs/wddm-v09-20261205-0556.txt):** class System (driver key still under {4d36e968}\0001, leftover, I);
`submission mode: CP ring`; wddmtest found the adapter (magic ok); VidMm placed the allocation in the aperture (`segment 1 pa 50010000`);
1 IB on the ring; but `fence page 0, rptr 28/32, rbbm 00800005, cp_hw_fault 0`: the CP consumed the IB packet and stalled inside the
IB; dword0 0. "completed 1" was **our fake**: dxgkrnl sent PreemptCommand and the software DoneDpc reported everything done (masked the stall).
**Reading (I, with macOS evidence):** all PTEs were 0x603 (AP 00, privileged only). The ring's own accesses are privileged (APRIV) and work;
IB contents run as unprivileged GPU work. macOS mapped its user region, the framebuffer and every BO as **0x643 (USER_RW)** and only
ring/SQE/memptrs/scratch privileged (macOS RuanGpuPower.c L1246-1264, L2239). Secure mode is the other known blocker (macOS rbu56-62:
TRUST_CNTL = 1 -> IB 3D/UCHE writes dropped, CP_MEM_WRITE from the ring lands; fixed by zap (PAS 13, segments before init_image) +
CP_SET_SECURE_MODE 0 from the ring, rbu62b; OnePlus g433_cp.c (BSD-2-Clause-Patent, facts only) also issues the post-zap SET_SECURE_MODE 0
before user submissions). KGSL _set_secvid (TSB cntl/base/size 0) is already in ruangpu HwInit.
**v0.9b = ruanwddm 0.0.3.1 + gpucore 1.0.0.8:** aperture PTEs (dummy and mapped) user-accessible (0x643 / 0x6c3), ring/SQE/fence privileged;
PreemptCommand no longer fakes completion in ring mode; post-mortem (`GpuCorePostMortem`, PASSIVE only) at the summary and in
ResetEngine/ResetFromTimeout: rptr/wptr/fence, RBBM_STATUS, INT_0_STATUS, CP_HW_FAULT, CP_INTERRUPT_STATUS, CP_PROTECT_STATUS, CP2GMU,
IB1/IB2 base + remaining, SECVID TRUST_CNTL (read only: an HLOS write aborts, macOS rbu57) + TSB_CNTL, gpu bank FSR/FAR/FSYNR0, PTE walks of
the IB address and the write target; summary also prints the DMA buffer's first 6 dwords as they were after Patch.
**Run:** `6f-wddm-v09b.ps1` (fresh warm boot). Pass = `allocation dword0 = 600d600d`. If the CP still stalls with TRUST_CNTL 1 and no SMMU
fault: next = the zap as a separate gated step (ruangpu step 5 path: ruanbatt + ruanbuttons Start 4 for SPMI quiet, PAS 13, then
CP_SET_SECURE_MODE 0 + CP_MEM_WRITE 05EC0FF1 from the ring = macOS rbu62b).

## 2026-12-05 v0.9b PASSED: the GPU executes a user DMA buffer through WDDM
**v0.9b (06:02, V, windows/logs/wddm-v09b-20261205-0604.txt):** `allocation dword0 = 600d600d`, `RESULT: PASS`; patches 1 (segment 1,
pa 50010000), ring IBs 1, fence page 1 = submitted = completed, rptr 32/32, rbbm 00000001, cp_hw_fault 0, gpu fsr 400 (no fault bits),
walks l3 …643 for IB and target. **User-accessible aperture PTEs were the fix**; secure mode did not block a CP_MEM_WRITE from an IB
(it still blocks 3D/UCHE/SP writes per macOS rbu56, so the zap is needed before Turnip draws or dispatches).

## v1.0 plan: Turnip (Vulkan) on ruanwddm, headless clear/compute readback
**How the UMD talks to the KMD (V, kevinshroff/oneplus-open-windows drivers/gpu/turnip-wddm, MIT: README, tu_knl_wddm.cc 811 lines,
topazgpu_escape.h):** Turnip's WDDM backend does NOT use WDDM allocations, DMA buffers or VidMm. It opens the adapter (D3DKMTEnumAdapters2,
D3DKMTCreateDevice) and sends one **D3DKMTEscape (DRIVERPRIVATE) per msm DRM ioctl** (struct topazgpu_escape {magic 'TGPU', nr, size, ret,
data[1024]}): GET_PARAM (CHIP_ID, GPU_ID, GMEM_SIZE, GMEM_BASE, TIMESTAMP), SUBMITQUEUE_NEW/CLOSE, GEM_NEW, GEM_INFO (iova, mmap offset),
MMAP/MUNMAP (map a BO into the caller), GEM_CLOSE, GEM_SUBMIT (IB list on BOs), WAIT_FENCE, VERSION ("msm"). So the KMD implements a small
msm/KGSL-like model behind Escape; WDDM 2.x GPU VA is not needed for this. OnePlus ran Vulkan 1.3 + Zink GL 4.6 + DXVK D3D11 this way on A740.
**KMD work (ruanwddm), each step device-testable:**
- **v0.10 = zap (next test, staged):** GpuMaxStep 5 + AllowZap 1 runs gpucore step 5 (SCM PAS 13 into 0x89E1A000, segments before
  init_image, then CP_SET_SECURE_MODE 0 + CP_MEM_WRITE 05EC0FF1 from the ring = macOS rbu62b) inside StartDevice, then aperture, ring and
  wddmtest as v0.9b. Pass: `scratch[1] = 05ec0ff1`, `trust_cntl 00000000` (also in the post-mortem), wddmtest PASS still.
- **v0.11 = escape msm core:** a BO window in stream 0 (own GPU VA range next to the VidMm aperture; tables pre-built before the bank goes
  live, so the s0Pt pool grows), GEM_NEW (pages via MmAllocatePagesForMdlEx, non-cached, mapped USER_RW 0x643), GEM_INFO (iova / offset
  token), MMAP/MUNMAP (MmMapLockedPagesSpecifyCache UserMode in the caller's process), GEM_CLOSE, SUBMITQUEUE_NEW/CLOSE, GEM_SUBMIT
  (cmds -> IBs on our ring + fence), WAIT_FENCE (fence page), GET_PARAM (CHIP_ID 0x07010000, GPU_ID 710, GMEM 512 KiB, GMEM_BASE 0,
  TIMESTAMP = CP always-on counter), VERSION. Test: wddmtest2.exe doing exactly Turnip's sequence (BO + mmap + CP_MEM_WRITE in an IB BO +
  GEM_SUBMIT + WAIT_FENCE + readback through the mmap).
- **v0.12 = Turnip build:** Mesa main (FD710 entry upstream) + tu_knl_wddm.cc and OnePlus's Windows fixes (MIT, attribution), cross-built
  for aarch64 Windows. Toolchain decision needed: there is no MSVC/vcruntime here; llvm-mingw (aarch64-w64-mingw32) is the candidate (I).
  Report **hbb 14** (LPDDR4X, KGSL gen7_init) — Mesa's table says 15: patch the FD710 entry or pass it via GET_PARAM if Turnip reads it.
- **v1.0 = headless Vulkan:** vkCreateInstance/Device, buffer, vkCmdFillBuffer + a compute dispatch, vkQueueSubmit, vkWaitForFences,
  readback = pass. Then Zink/DXVK later; DWM stays on BasicDisplay/WARP until the display path (VidPN) exists.
**Open risks:** ring wrap (needed before Turnip: hundreds of submissions), no GPU reset (a hang = reboot), no interrupts (1 ms fence poll),
zap SCM resets (SPMI quiet rule), cache maintenance for CPU-written BOs (map BOs non-cached/WC as OnePlus does, `dmb sy`).

## 2026-12-05 v0.10 PASSED (zap) and v0.11 built (msm escapes, ring wrap, KGSL framing)
- v0.10 (coordinator, logs/wddm-v10-zap-20261205-0612.txt): init_image/mem_setup/auth_and_reset 0, `scratch[1] = 05ec0ff1`, trust_cntl 0,
  wddmtest PASS. GpuMaxStep 5 is the standard bring-up from v0.11 on.
- **v0.11 = ruanwddm 0.0.5.0 + gpucore 1.0.0.9** (built, not yet run). What changed (all facts about the code; behaviour on the GPU untested):
  - gpucore: ring wrap (RingPut: free = (rptr - wptr - 1) mod 8192, tail filled with one CP_NOP, wptr 0; CP_RB_CNTL size field 12 =
    4096 qwords = 8192 dwords checked), `GpuCoreSubmitIbs` (up to 64 IBs + fence in one reservation), two fence slots on separate 64-byte
    lines of the fence page (0 = dxgkrnl SubmitCommand, 1 = msm), KGSL ring framing (BOTH, SET_MARKER 0x101, BR, IBs, fence, BOTH,
    SET_MARKER 0x100, BR; ruan KGSL adreno_gen7_ringbuffer.c:279-404), end-of-pipe fence `CP_EVENT_WRITE 0x08000031` (CACHE_CLEAN|TS,
    BR only: A710 has no concurrent binning) once the zap succeeded, else the v0.9b CP_MEM_WRITE fence. IRQ bit 31 left off (no ISR yet).
    Aperture reservation 128 MiB (stream-0 table pool 80 pages, DMA pool 0x150000), map/unmap serialized (KEVENT lock), post-mortem adds
    RBBM_STATUS3, CP_ROQ_IB1_STATUS, TSB f800-f802/fc00 and both fence slots (gpu-prior-art.md check 2). SpmiQuiet accepts a one-shot
    `SpmiPaused` = 1 from the host key.
  - ruanwddm: per-device context (DEVCTX: adapter + msm state of the creating process); DxgkDdiEscape = msm protocol (ruanmsm.h,
    wire-compatible with topazgpu_escape.h + msm_drm.h, both MIT); msm.c: GEM_NEW (MmAllocatePagesForMdlEx MmWriteCombined, size checked,
    GPU-mapped user RW/RO in the BO window = aperture offsets 64..128 MiB = GPU VA 0x54000000.., RTL_BITMAP allocator), GEM_INFO (iova,
    offset token = handle << 32), MMAP/MUNMAP (WC user mapping; MUNMAP only of addresses this device mapped), GEM_CLOSE (waits for the BO's
    last fence up to 2 s, else keeps the pages: "leaked"), SUBMITQUEUE_NEW/CLOSE (ids only), GEM_SUBMIT (bos/cmds copied from user memory
    under __try/ProbeForRead, every cmd checked: BO of this device, offset+size inside the BO, size multiple of 4, no relocs, pipe 3D0; ring
    full -> waits up to ~2 s, then -EBUSY), WAIT_FENCE (relative timeout capped at 10 s; -EBUSY on timeout, -EINVAL for never-issued
    fences), GET_PARAM (CHIP_ID 0x07010000, GPU_ID 0 as Linux a7xx (Mesa FD710 is chip-id only), GMEM 512 KiB, GMEM_BASE 0, TIMESTAMP =
    CNTVCT 19.2 MHz, ruan params 0x1000 ring wraps/full, 0x1001 fences), VERSION 1.9 "msm". Errno values = UCRT (EBUSY 16, EINVAL 22).
    User mappings are removed in the owner's context: a process-exit notify routine (PsSetCreateProcessNotifyRoutine, registered at the
    first CreateDevice, removed in DxgkDdiUnload; MMAP refused without it) and DestroyDevice (KeStackAttachProcess when called elsewhere).
  - tools/wddmtest2.exe (llvm-mingw 20261202, D3DKMT via GetProcAddress like Turnip; kmt.h layouts asserted against the SDK by kmtabi.c,
    ruanmsm.h struct sizes asserted in both builds; imports only KERNEL32 + api-ms-win-crt-*): Turnip's probe and BO sequence, one submit
    with CP_MEM_WRITE 600D0011 and an end-of-pipe CP_EVENT_WRITE EE0FF00D from the IB (gpu-prior-art.md check 4), boundary checks, 3500
    submits (~9 ring laps at 21 dwords each) with every value verified and >= 2 wraps required, then cleanup.
  - Script: wddm-v07.ps1 pauses ruanbatt/ruanbuttons for the armed start when their Start is not 4 (devcon disable, problem 22 checked,
    SpmiPaused 1), re-enables them in `finally`; their D0Exit/ReleaseHardware only stop poll timers and unmap (read in ruanbatt.c 538-575,
    ruanbuttons.c 242-266: no SPMI writes, the OTG boost is left as it is). Then wddmtest2, then wddmtest (both fence slots in one boot).
- Pass signs: RuanGpuStatus `step 5 ok`; wddmtest2 `target[0] = 600d0011 ... target[1] = ee0ff00d`, `wrap loop: ... mismatches 0, ring
  wraps 0 -> N` (N >= 2), `RESULT: PASS`; wddmtest `600d600d RESULT: PASS`; Status `msm: device of pid ... destroyed ... leaked total 0`.
- Not done yet (from gpu-prior-art.md): GPU IRQ (needs an Interrupt in GPU0 _CRS + ISR), TDR reset (sheng gpuRestart), reporting no
  preemption, SMMU fault reporting (CFCFG/HUPCF), per-process page tables.

## 2026-12-05 \Callback\RuanSpmiQuiet (zap without the script pause; spec accepted by the windows/ session)
- Object `\Callback\RuanSpmiQuiet` (ExCreateCallback, create, multiple callbacks). ruanbatt (bit 0) and ruanbuttons (bit 1) register in
  D0Entry and unregister in D0Exit (then clear their quiet state: a resume can no longer reach them).
- gpucore 1.0.0.10 Step5Zap: `ExNotifyCallback(cb, 1, &acks)` before the SCM calls, `ExNotifyCallback(cb, 0, NULL)` at the end on every path
  (also after a refusal). A poller counts as quiet if its bit is set, or its Start is 4, or it is not installed; the script's one-shot
  SpmiPaused (devnodes disabled) still counts as well and stays the fallback until the callback is device-proven.
- Quiet in ruanbatt 1.0.0.6: polling FALSE, both timers stopped (wait), then `quiet` set under the SPMI lock: every SPMI access holds that
  lock, so after the ack none can start; SpmiRead and OtgWrite refuse while quiet (a battc query or RuanUsbPower IOCTL in the window gets a
  failed read). Resume restarts the timers only if they were running. ruanbuttons 1.0.0.3: polling FALSE + timer stop (wait); BnPoll is
  its only runtime SPMI reader. Registers even when no key is usable (no polling = quiet, gpucore needs the ack).
- Known limit (I): a D0Entry inside the ~2 s zap window would read SPMI-less state (OtgSnap fails once). Not expected: the zap runs in
  ruanwddm's StartDevice, not around power transitions.
