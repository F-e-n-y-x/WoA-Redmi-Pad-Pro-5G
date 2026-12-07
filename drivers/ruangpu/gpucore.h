/* gpucore.h - the Adreno 710 bring-up in ruangpu.c (steps 1-5) as a library. ruangpu (KMDF) uses it from GpuPrepare/GpuRelease;
 * ruanwddm compiles ruangpu.c with -DRUANGPU_CORE_ONLY and calls it from DxgkDdiStartDevice/StopDevice (research/gpu-ruanwddm-plan.md v0.7).
 * PASSIVE_LEVEL only. One user per boot: the state is file-static, and the GMU/SMMU stay programmed until a reset. */
#pragma once
#include <ntddk.h>
/* Steps 1..maxStep (5 = zap). k: registry key for RuanGpuStatus/RuanGpuStatusLast. armValue: DWORD in k to clear before the first
 * hardware access (NULL = the host already cleared its own). host: name in the first status line. STATUS_SUCCESS = all steps ok. */
NTSTATUS GpuCoreRun(HANDLE k, ULONG maxStep, ULONG step3Part, PCWSTR armValue, const char *host);
/* Revert what steps 1-2 turned on (only if no SMMU register was written), unmap the register windows. */
VOID GpuCoreRelease(VOID);

/* Aperture on SMMU bank 2 (1.0.0.5): needs step 4 done in this load. Offsets/bytes are page multiples within the aperture. */
#define GPU_APERTURE_GVA 0x50000000u   /* 1.0.0.6: was 0x80000000 (translation fault in v0.8b); macOS mapped the GOP buffer at 0x50000000 on this bank */
#define GPU_APERTURE_MAX (768u * 1024u * 1024u)   /* 768 MiB GPU VA 0x50000000..0x80000000 (400-page stream-0 table pool).
                                                  * ruanwddm: first 64 MiB = VidMm aperture segment, next 704 MiB = msm BO window */
#define GPU_VRAM_BASE    0xC0000000ull /* Physical PA of dedicated 512 MiB contiguous <4 GiB VRAM ("GPU VRAM") */
#define GPU_VRAM_GVA     0x10000000u   /* GPU logical VA (<2 GiB bit31=0 required by bank 2 SMMU) mapped 1:1 offset to PA */
#define GPU_VRAM_BYTES   (512u * 1024u * 1024u)
/* Call before GpuCoreRun: step 4 then builds the aperture tables before the bank is enabled (1.0.0.6). */
VOID GpuCoreApertureReserve(ULONG bytes);
NTSTATUS GpuCoreApertureInit(ULONG bytes);
NTSTATUS GpuCoreApertureMap(ULONG offset, const ULONG64 *pa, ULONG pages, BOOLEAN readOnly);
NTSTATUS GpuCoreApertureUnmap(ULONG offset, ULONG pages);
NTSTATUS GpuCoreMemWrite(ULONG gva, ULONG value);
NTSTATUS GpuCoreApertureSelfTest(VOID);

/* Ring submission for WDDM (1.0.0.7), DISPATCH_LEVEL safe: IB (if dwords) + fence write, WPTR kick; GpuCoreFenceRead = last fence the CP wrote. */
NTSTATUS GpuCoreSubmitIb(ULONG ibGva, ULONG dwords, ULONG fence);   /* = GpuCoreSubmitIbs(1 or 0 IBs, slot 0) */
ULONG GpuCoreFenceRead(VOID);   /* slot 0 */
/* 1.0.0.9: up to GPU_SUBMIT_MAX_IBS IBs + the fence for `slot` in one ring reservation (KGSL framing, ring wrap). STATUS_DEVICE_BUSY =
 * the CP has not consumed enough of the ring yet (retry after a fence advanced). Slot 0 = dxgkrnl fences, slot 1 = msm escapes. */
#define GPU_SUBMIT_MAX_IBS 64u
#define GPU_FENCE_SLOTS 2u
NTSTATUS GpuCoreSubmitIbs(const ULONG64 *ibGva, const ULONG *dwords, ULONG count, ULONG slot, ULONG fence);
ULONG GpuCoreFenceSlot(ULONG slot);
VOID GpuCoreRingStats(ULONG *wraps, ULONG *full);
VOID GpuCoreRingState(ULONG *rptr, ULONG *wptr, ULONG *rbbm, ULONG *cpHwFault);
VOID GpuCorePostMortem(ULONG ibGva, ULONG targetGva);   /* 1.0.0.8: CP/RBBM/IB/SMMU state + PTE walks; PASSIVE only (no-op otherwise) */
/* TDR reset + GPU IRQ support (0.0.7.0) */
NTSTATUS GpuCoreRestart(VOID);
VOID GpuCoreIrqEnable(BOOLEAN enable);
BOOLEAN GpuCoreHandleIrq(ULONG *rbbmIntStatus, BOOLEAN *errorSeen);
#define GVA_FENCE_BASE 0x400AD000u
