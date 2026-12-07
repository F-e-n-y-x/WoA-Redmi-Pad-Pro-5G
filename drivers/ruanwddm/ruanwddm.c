/*
 * ruanwddm.c - ruan (SM7435, Adreno 710) WDDM kernel-mode driver, v0: RENDER-ONLY skeleton, no GPU access.
 * SPDX-License-Identifier: MIT. Own code: the DDI plumbing follows the WDK headers (dispmprt.h / d3dkmddi.h) and the
 * learn.microsoft.com WDDM docs. No OnePlus ddi.c (unlicensed) and no sample code is copied.
 *
 * Why render-only (windows/research/gpu-ruanwddm.md): BasicDisplay keeps the screen. A failing DDI or StartDevice only gives a
 * Code 10/43 on a second adapter, and WDDM 1.2+ does not allow a render-only adapter as the client's primary graphics device.
 * The display-specific DDIs are NULL (learn.microsoft.com "WDDM Driver and Feature Caps": render-only = render DDIs, display DDIs NULL).
 * v0 proves dxgkrnl accepts the adapter (AddDevice, StartDevice, the QueryAdapterInfo calls it makes, CreateDevice). Work it is
 * given completes immediately in software; nothing reaches the GPU. The GPU bring-up (ruangpu steps 1-4) comes in v0.1, after G3.
 *
 * Boot-loop guard: StartDevice runs only when Parameters\Arm = 1 and the device starts >= 2 min after boot. Arm is cleared and
 * flushed first. Every other start (each boot) fails with STATUS_UNSUCCESSFUL = Code 10, and dxgkrnl never schedules on it.
 * Status: HKLM\SYSTEM\CurrentControlSet\Services\ruanwddm\Parameters\Status = the last armed run, LastBoot = this boot's
 * unarmed lines (REG_MULTI_SZ, flushed per line, PASSIVE_LEVEL only).
 */
#include <ntddk.h>
#include <dispmprt.h>
#include <ntstrsafe.h>
#include <stdarg.h>
#include "../ruangpu/gpucore.h"
#include "../ruangpu/RuanA710Pm4.h"
#include "ruanwddm_priv.h"   /* v0.7: the proven Adreno 710 bring-up (ruangpu.c built with -DRUANGPU_CORE_ONLY) */
#include "ruanmsm.h"         /* v0.11: msm ioctls over DxgkDdiEscape (msm.c) */
#include "disp.h"
typedef struct MSMDEV MSMDEV;
VOID MsmInit(VOID);
VOID MsmUnload(VOID);
VOID MsmSignalFence(VOID);
MSMDEV *MsmDeviceCreate(VOID);
VOID MsmDeviceDestroy(MSMDEV *d);
NTSTATUS MsmEscape(MSMDEV *d, BOOLEAN gpu, struct ruanmsm_escape *e);

#define DRV_VERSION "0.0.8.7"
#define SEG_GPU_BASE GPU_APERTURE_GVA       /* aperture segment GPU base = gpucore aperture */
#define SEG_BYTES (64u * 1024u * 1024u)   /* segment 1 (aperture): first 64 MiB of the gpucore aperture on SMMU bank 2 */
#define VRAM_GPU_BASE GPU_VRAM_GVA          /* segment 2 GPU logical VA (0x10000000..0x30000000, <2 GiB bit31=0) */
#define VRAM_PA_BASE  GPU_VRAM_BASE         /* segment 2 CPU/DPU physical PA (0xC0000000..0xE0000000) */
#define VRAM_BYTES    ((SIZE_T)GPU_VRAM_BYTES)
#define AP_BYTES GPU_APERTURE_MAX            /* v0.11: + 64 MiB msm BO window (msm.c), tables pre-built at step 4 too */
#define DMA_BYTES (64u * 1024u)

/* ---------------- status lines (PASSIVE_LEVEL) ---------------- */
static HANDLE pkey;
static BOOLEAN armedRun;   /* lines of an armed run go to Status; unarmed boots only to LastBoot, so Status keeps the last real run */
static WCHAR st[24000];
static ULONG stLen;
VOID Say(const char *fmt, ...)   /* also used by msm.c */
{
    char a[240]; va_list ap; ULONG i; UNICODE_STRING n;
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) return;
    va_start(ap, fmt); RtlStringCchVPrintfA(a, sizeof a, fmt, ap); va_end(ap);
    DbgPrintEx(DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL, "ruanwddm: %s\n", a);
    if (!pkey || stLen + sizeof a + 2 >= ARRAYSIZE(st)) return;
    for (i = 0; a[i]; i++) st[stLen++] = (WCHAR)(UCHAR)a[i];
    st[stLen++] = 0; st[stLen] = 0;
    RtlInitUnicodeString(&n, armedRun ? L"Status" : L"LastBoot");
    ZwSetValueKey(pkey, &n, 0, REG_MULTI_SZ, st, (stLen + 1) * sizeof(WCHAR));
    ZwFlushKey(pkey);
}
/* AddLog: appended across driver loads and never reset (v0.2's child failed AddDevice with no visible line). Lines carry the
 * interrupt time in ms. PASSIVE_LEVEL only. */
static WCHAR al[12000];
static ULONG alLen;
static VOID AddLog(const char *fmt, ...)
{
    char a[200]; va_list ap; ULONG i, n; UNICODE_STRING v;
    if (KeGetCurrentIrql() != PASSIVE_LEVEL || !pkey) return;
    n = (ULONG)(KeQueryInterruptTime() / 10000);
    RtlStringCchPrintfA(a, 16, "%lu ms ", n); i = (ULONG)strlen(a);
    va_start(ap, fmt); RtlStringCchVPrintfA(a + i, sizeof a - i, fmt, ap); va_end(ap);
    DbgPrintEx(DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL, "ruanwddm: %s\n", a);
    if (alLen + sizeof a + 2 >= ARRAYSIZE(al)) alLen = 0;   /* shortcut: wraps by restarting the log; 12k chars is many loads */
    for (i = 0; a[i]; i++) al[alLen++] = (WCHAR)(UCHAR)a[i];
    al[alLen++] = 0; al[alLen] = 0;
    RtlInitUnicodeString(&v, L"AddLog");
    ZwSetValueKey(pkey, &v, 0, REG_MULTI_SZ, al, (alLen + 1) * sizeof(WCHAR));
    ZwFlushKey(pkey);
}
static VOID AddLogLoad(VOID)   /* keep the previous loads' lines */
{
    UCHAR *b; ULONG got = 0, cb = sizeof al + 64; UNICODE_STRING n; PKEY_VALUE_PARTIAL_INFORMATION p;
    if (!pkey || !(b = (UCHAR *)ExAllocatePool2(POOL_FLAG_PAGED, cb, 'DWUR'))) return;
    RtlInitUnicodeString(&n, L"AddLog");
    p = (PKEY_VALUE_PARTIAL_INFORMATION)b;
    if (NT_SUCCESS(ZwQueryValueKey(pkey, &n, KeyValuePartialInformation, p, cb, &got)) && p->Type == REG_MULTI_SZ &&
        p->DataLength >= 2 * sizeof(WCHAR) && p->DataLength < sizeof al) {
        RtlCopyMemory(al, p->Data, p->DataLength);
        alLen = p->DataLength / sizeof(WCHAR) - 1;   /* drop the final terminator */
    }
    ExFreePool(b);
}
static ULONG GetDword(PCWSTR name)
{
    UCHAR b[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + 8]; PKEY_VALUE_PARTIAL_INFORMATION p = (PKEY_VALUE_PARTIAL_INFORMATION)b;
    UNICODE_STRING n; ULONG got;
    RtlInitUnicodeString(&n, name);
    if (!pkey || !NT_SUCCESS(ZwQueryValueKey(pkey, &n, KeyValuePartialInformation, p, sizeof b, &got)) || p->Type != REG_DWORD) return 0;
    return *(ULONG *)p->Data;
}
static VOID SetDword(PCWSTR name, ULONG v)
{
    UNICODE_STRING n; RtlInitUnicodeString(&n, name);
    if (pkey) { ZwSetValueKey(pkey, &n, 0, REG_DWORD, &v, sizeof v); ZwFlushKey(pkey); }
}

/* ---------------- adapter state (one adapter) ---------------- */
typedef struct {
    PDEVICE_OBJECT pdo;
    DXGKRNL_INTERFACE dx;
    BOOLEAN started;
    KDPC doneDpc;
    volatile LONG lastSubmitted, lastCompleted, preemptFence;
    volatile LONG submits, pagingOps;
    BOOLEAN apOn;     /* gpucore aperture ready: BuildPagingBuffer maps for real */
    BOOLEAN ring;     /* v0.9: submissions go to the CP ring (Parameters\RingSubmit 1 and apOn) */
    BOOLEAN irqOn;    /* GPU IRQ (SPI 300 / INTID 332) present in TranslatedResourceList */
    KTIMER fenceTimer; KDPC fenceDpc;   /* 1 ms poll (20 ms safety backup when irqOn) */
    volatile LONG reportFence;          /* fence id NotifySync reports */
    volatile LONG lastMsmFence, irqCount, irqErrs;
    volatile LONG patches, patchSeg, patchPa, ibSubmits, fenceOnly, ringBusy;   /* diagnostics, printed at PASSIVE */
    volatile LONG lastPatchStart, lastPatchLen, lastPatchDmaOff, patchLogs;
    volatile LONG lastIbGva, lastIbDw, preempts; ULONG dmaHead[6];             /* v0.9b: last IB + its first dwords after Patch */
    BOOLEAN gpuRan;   /* this adapter ran gpucore (StopDevice unmaps; after SMMU writes nothing is powered off: reboot) */
    PHYSICAL_ADDRESS vramPa, mdssPa;
    ULONG vramLen, mdssLen;
    PUCHAR vramVa;    /* CPU WC mapping of 512 MiB Dedicated VRAM (Segment 2) */
    BOOLEAN dispOn;   /* Parameters\EnableDisplay != 0: Full Display+Render WDDM adapter */
    RUAN_DISP disp;
} ADAPTER;
static LONG gpuOwner;
static ULONG mapWriteTest;   /* Parameters\MapWriteTest, read at the armed start (v0.8c) */   /* gpucore state is file-static: one adapter per boot runs it */
static LONG adapters;   /* live adapter contexts (one per devnode) */
static ULONG qaiLines;   /* QueryAdapterInfo calls logged so far (capped) */
/* Parameters\Caps (read at the armed start; v0 rejection = dxgkrnl stopped the adapter right after DRIVERCAPS). Bits [W]:
 *  0 GDI hw acceleration: PresentationCaps.SupportKernelModeCommandBuffer (+ texture shifts; RenderKm DDI is always present)
 *    = "GDI Hardware Acceleration: M" for render-only in learn.microsoft.com WDDM 1.2 caps table
 *  1 SchedulingCaps.CancelCommandAware (we provide DxgkDdiCancelCommand)
 *  2 WDDMVersion 1.2 instead of 1.3
 *  3 PresentationCaps.DriverSupportsCddDwmInterop ("no hardware GDI acceleration, but Cdd-Dwm interop")
 *  4 no preemption: PreemptionAware 0, granularity NONE
 *  5 FlipCaps.FlipOnVSyncMmIo 0
 * Absent = 0x3. AlignmentShift = 2 always (d3dkmddi.h: "Must be >= 2"; v0 left it 0). */
static ULONG caps = 0x3;

/* Software completion: report DMA_COMPLETED for the last submitted fence (and a preemption if asked), from a DPC, inside
 * DxgkCbSynchronizeExecution as dxgkrnl requires for DxgkCbNotifyInterrupt [I: the pattern for interrupt-less adapters]. */
static BOOLEAN ReportWddmFenceDirql(ADAPTER *a, LONG fence)
{
    DXGKARGCB_NOTIFY_INTERRUPT_DATA d;
    LONG pre = InterlockedExchange(&a->preemptFence, 0);
    RtlZeroMemory(&d, sizeof d);
    d.InterruptType = DXGK_INTERRUPT_DMA_COMPLETED;
    d.DmaCompleted.SubmissionFenceId = (UINT)fence;
    a->lastCompleted = fence;
    a->dx.DxgkCbNotifyInterrupt(a->dx.DeviceHandle, &d);
    if (pre) {
        RtlZeroMemory(&d, sizeof d);
        d.InterruptType = DXGK_INTERRUPT_DMA_PREEMPTED;
        d.DmaPreempted.PreemptionFenceId = (UINT)pre;
        d.DmaPreempted.LastCompletedFenceId = (UINT)a->lastCompleted;
        a->dx.DxgkCbNotifyInterrupt(a->dx.DeviceHandle, &d);
    }
    return TRUE;
}
static BOOLEAN NotifySync(PVOID ctx)
{
    ADAPTER *a = (ADAPTER *)ctx;
    return ReportWddmFenceDirql(a, a->reportFence);
}
static VOID DoneDpc(PKDPC dpc, PVOID ctx, PVOID s1, PVOID s2)
{
    ADAPTER *a = (ADAPTER *)ctx; BOOLEAN r;
    UNREFERENCED_PARAMETER(dpc); UNREFERENCED_PARAMETER(s1); UNREFERENCED_PARAMETER(s2);
    if (!a->started) return;
    a->reportFence = a->lastSubmitted;   /* software completion: everything submitted is done */
    a->dx.DxgkCbSynchronizeExecution(a->dx.DeviceHandle, NotifySync, a, 0, &r);
    a->dx.DxgkCbQueueDpc(a->dx.DeviceHandle);
}

/* v0.2 diagnostics: v0.1 failed in dxgkrnl AddAdapter with STATUS_OBJECT_NAME_NOT_FOUND (DxgKrnl-Admin event 549). A root-enumerated
 * PDO has no bus address/number/type; those queries return exactly that status (I). Log what dxgkrnl and PnP can see. */
static VOID DevProps(ADAPTER *a)
{
    static const struct {DEVICE_REGISTRY_PROPERTY p; const char *n;} q[] = {
        {DevicePropertyEnumeratorName, "enumerator"}, {DevicePropertyHardwareID, "hwid"}, {DevicePropertyLocationInformation, "location"},
        {DevicePropertyBusTypeGuid, "bustype"}, {DevicePropertyLegacyBusType, "legacybus"}, {DevicePropertyBusNumber, "busnumber"},
        {DevicePropertyAddress, "address"}, {DevicePropertyUINumber, "uinumber"}};
    UCHAR b[160]; ULONG i, got; NTSTATUS s; DXGK_DEVICE_INFO di;
    for (i = 0; i < ARRAYSIZE(q); i++) {
        RtlZeroMemory(b, sizeof b); got = 0;
        s = IoGetDeviceProperty(a->pdo, q[i].p, sizeof b - 2, b, &got);
        if (q[i].p == DevicePropertyEnumeratorName || q[i].p == DevicePropertyHardwareID || q[i].p == DevicePropertyLocationInformation)
            Say("  prop %s -> %08lX '%ws'", q[i].n, s, NT_SUCCESS(s) ? (PCWSTR)b : L"");
        else Say("  prop %s -> %08lX %08lx %08lx (len %lu)", q[i].n, s, ((ULONG *)b)[0], ((ULONG *)b)[1], got);
    }
    RtlZeroMemory(&di, sizeof di);
    s = a->dx.DxgkCbGetDeviceInformation(a->dx.DeviceHandle, &di);
    Say("  DxgkCbGetDeviceInformation -> %08lX regpath '%wZ' resources %u mem %I64x highest %I64x", s, &di.DeviceRegistryPath,
        di.TranslatedResourceList ? di.TranslatedResourceList->Count : 0, di.SystemMemorySize.QuadPart, di.HighestPhysicalAddress.QuadPart);
    if (NT_SUCCESS(s) && di.TranslatedResourceList) {
        ULONG f, r; PCM_FULL_RESOURCE_DESCRIPTOR fl = di.TranslatedResourceList->List;
        for (f = 0; f < di.TranslatedResourceList->Count; f++) {
            for (r = 0; r < fl->PartialResourceList.Count; r++) {
                const CM_PARTIAL_RESOURCE_DESCRIPTOR *d = &fl->PartialResourceList.PartialDescriptors[r];
                if (d->Type == CmResourceTypeInterrupt) {
                    a->irqOn = TRUE;
                    Say("  resource[%lu.%lu] IRQ vec 0x%lx lvl %lu aff %Ix flags %x", f, r, d->u.Interrupt.Vector,
                        d->u.Interrupt.Level, d->u.Interrupt.Affinity, d->Flags);
                } else if (d->Type == CmResourceTypeMemory) {
                    if (d->u.Memory.Start.QuadPart == GPU_VRAM_BASE && d->u.Memory.Length >= VRAM_BYTES) {
                        a->vramPa = d->u.Memory.Start; a->vramLen = d->u.Memory.Length;
                    } else if (d->u.Memory.Start.QuadPart == 0x0AE00000ll) {
                        a->mdssPa = d->u.Memory.Start; a->mdssLen = d->u.Memory.Length;
                    }
                    Say("  resource[%lu.%lu] MEM %I64x+%lx", f, r, d->u.Memory.Start.QuadPart, d->u.Memory.Length);
                }
            }
            fl = (PCM_FULL_RESOURCE_DESCRIPTOR)(&fl->PartialResourceList.PartialDescriptors[fl->PartialResourceList.Count]);
        }
    }
}

/* v0.9 ring mode: the CP writes each submission's fence id to the fence page; report it when it moves. */
static VOID FenceDpc(PKDPC dpc, PVOID ctx, PVOID s1, PVOID s2)
{
    ADAPTER *a = (ADAPTER *)ctx; LONG f = (LONG)GpuCoreFenceRead(), mf; BOOLEAN r;
    UNREFERENCED_PARAMETER(dpc); UNREFERENCED_PARAMETER(s1); UNREFERENCED_PARAMETER(s2);
    if (!a->started) return;
    mf = (LONG)GpuCoreFenceSlot(1);
    if (mf != a->lastMsmFence) { a->lastMsmFence = mf; MsmSignalFence(); }
    if (f == a->lastCompleted || f == 0) return;
    a->reportFence = f;
    a->dx.DxgkCbSynchronizeExecution(a->dx.DeviceHandle, NotifySync, a, 0, &r);
    a->dx.DxgkCbQueueDpc(a->dx.DeviceHandle);
}
static VOID DcacheClean(const VOID *p, SIZE_T n)   /* clean to PoC: DMA buffers are written through a CPU mapping, the CP reads RAM */
{
    ULONG_PTR x = (ULONG_PTR)p & ~63ull, e = (ULONG_PTR)p + n;
    for (; x < e; x += 64) __asm__ volatile("dc cvac, %0" :: "r"(x) : "memory");
    __dsb(_ARM64_BARRIER_SY);
}

/* ======================= general DDIs ======================= */
static NTSTATUS APIENTRY AddDevice(IN_CONST_PDEVICE_OBJECT pdo, OUT_PPVOID ctx)
{
    ADAPTER *a; WCHAR en[32]; ULONG got = 0;
    RtlZeroMemory(en, sizeof en);
    (void)IoGetDeviceProperty(pdo, DevicePropertyEnumeratorName, sizeof en - sizeof(WCHAR), en, &got);
    AddLog("AddDevice enter: pdo %p enumerator '%ws', live adapters %ld", pdo, en, adapters);
    a = (ADAPTER *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof *a, 'DWUR');   /* per devnode: no single slot any more */
    if (!a) { AddLog("AddDevice exit: STATUS_NO_MEMORY"); return STATUS_NO_MEMORY; }
    a->pdo = pdo;
    KeInitializeDpc(&a->doneDpc, DoneDpc, a);
    KeInitializeDpc(&a->fenceDpc, FenceDpc, a);
    KeInitializeTimerEx(&a->fenceTimer, NotificationTimer);
    *ctx = a;
    InterlockedIncrement(&adapters);
    AddLog("AddDevice exit: ok, context %p", a);
    Say("AddDevice ok (pdo %p, enumerator '%ws')", pdo, en);
    return STATUS_SUCCESS;
}
static NTSTATUS APIENTRY StartDevice(IN_CONST_PVOID ctx, IN_PDXGK_START_INFO si, IN_PDXGKRNL_INTERFACE dx,
                                     OUT_PULONG sources, OUT_PULONG children)
{
    ADAPTER *a = (ADAPTER *)ctx; ULONG arm = GetDword(L"Arm");
    UNREFERENCED_PARAMETER(si);
    AddLog("StartDevice: context %p Arm %lu", a, arm);
    if (!arm || KeQueryInterruptTime() < 120ull * 10000000ull) {   /* every boot: not started, nothing scheduled */
        Say("StartDevice: %s -> STATUS_UNSUCCESSFUL (Code 10, by design)", arm ? "armed but < 2 min after boot" : "not armed");
        return STATUS_UNSUCCESSFUL;
    }
    SetDword(L"Arm", 0);   /* one shot: a bugcheck from here on cannot repeat at the next boot */
    stLen = 0; armedRun = TRUE; qaiLines = 0;
    caps = GetDword(L"Caps"); if (!caps) caps = 0x3;
    mapWriteTest = GetDword(L"MapWriteTest");
    a->dispOn = GetDword(L"EnableDisplay") != 0;
    Say("ruanwddm " DRV_VERSION " StartDevice (%s; GPU access only via GpuMaxStep) Caps %lx; Arm cleared and flushed",
        a->dispOn ? "Display+Render" : "render-only", caps);
    a->dx = *dx;
    *sources = a->dispOn ? 1 : 0; *children = a->dispOn ? 1 : 0;
    a->started = TRUE;
    DevProps(a);
    if (!a->vramLen) { a->vramPa.QuadPart = (LONGLONG)GPU_VRAM_BASE; a->vramLen = (ULONG)VRAM_BYTES; }
    a->vramVa = (PUCHAR)MmMapIoSpaceEx(a->vramPa, a->vramLen, PAGE_READWRITE | PAGE_WRITECOMBINE);
    Say("VRAM map %I64x+%lx -> va %p (WC)", a->vramPa.QuadPart, a->vramLen, a->vramVa);
    if (a->dispOn) {
        DispInit(&a->disp, a->pdo, dx, a->mdssPa, a->mdssLen, a->vramVa, a->vramPa, a->vramLen, VRAM_GPU_BASE);
    }
    {   /* v0.7: Parameters\GpuMaxStep 1..4 = gpucore steps (probe, power, GMU + GX, CP + readback); 0 = no GPU access (default) */
        ULONG gms = GetDword(L"GpuMaxStep"); NTSTATUS gs;
        /* step 5 (zap: SCM PAS 13 + CP_SET_SECURE_MODE 0, macOS rbu62b) only with Parameters\AllowZap 1 too (v0.10); else cap at 4 */
        if (gms > 5 || (gms == 5 && GetDword(L"AllowZap") != 1)) gms = 4;
        if (gms && InterlockedCompareExchange(&gpuOwner, 1, 0) == 0) {
            Say("GPU bring-up: gpucore steps 1..%lu (lines in RuanGpuStatus)", gms);
            AddLog("gpucore run MaxStep %lu", gms);
            a->gpuRan = TRUE;
            if (gms >= 4) GpuCoreApertureReserve(AP_BYTES);   /* step 4 builds the aperture + BO window tables before the bank goes live */
            gs = GpuCoreRun(pkey, gms, 0, NULL, "ruanwddm");
            Say("GPU bring-up -> %08lX", gs);
            AddLog("gpucore -> %08lX", gs);
            if (gms == 5 && !NT_SUCCESS(gs)) Say("zap/step 5 failed: the GPU stays in secure mode; steps 1-4 state is kept");
            if (gms == 5) gs = STATUS_SUCCESS;   /* the aperture and ring work without the zap (v0.9b); keep the adapter usable */
            if (NT_SUCCESS(gs) && gms >= 4) {   /* v0.8b: the aperture segment on SMMU bank 2 + its KMD-only self-test */
                gs = GpuCoreApertureInit(AP_BYTES);
                Say("aperture init -> %08lX", gs);
                if (NT_SUCCESS(gs)) {
                    gs = GpuCoreApertureSelfTest();
                    Say("aperture self-test -> %08lX", gs);
                    if (NT_SUCCESS(gs) && a->vramVa) {
                        volatile ULONG *vp = (volatile ULONG *)a->vramVa;
                        *vp = 0x11223344u; __dsb(_ARM64_BARRIER_SY);
                        NTSTATUS vw = GpuCoreMemWrite(VRAM_GPU_BASE, 0xBEEF5120u);
                        __dsb(_ARM64_BARRIER_SY);
                        Say("VRAM self-test (gva %08lx -> pa %I64x): write %08lX readback %08lx",
                            VRAM_GPU_BASE, a->vramPa.QuadPart, vw, *vp);
                    }
                }
                a->apOn = NT_SUCCESS(gs);
                a->ring = a->apOn && GetDword(L"RingSubmit") == 1;
                if (a->ring && a->irqOn) GpuCoreIrqEnable(TRUE);
                Say("submission mode: %s (%s)", a->ring ? "CP ring (IB + fence page)" : "software completion",
                    (a->ring && a->irqOn) ? "IRQ-driven + 20 ms backup" : "1 ms fence poll");
                AddLog("aperture -> %08lX", gs);
            }
        } else if (gms) Say("GPU bring-up skipped: gpucore already ran in this boot");
    }
    Say("StartDevice ok: %lu sources, %lu children, dxgkrnl interface size %u version %x", *sources, *children, dx->Size, dx->Version);
    if (a->ring) { LARGE_INTEGER due; ULONG period = a->irqOn ? 20 : 1; due.QuadPart = -10000ll * period; KeSetTimerEx(&a->fenceTimer, due, period, &a->fenceDpc); }
    return STATUS_SUCCESS;
}
static NTSTATUS APIENTRY StopDevice(IN_CONST_PVOID ctx)
{
    ADAPTER *a = (ADAPTER *)ctx;
    AddLog("StopDevice: context %p", a);
    Say("StopDevice (submits %ld, paging ops %ld, last fence %ld, irqs %ld/%ld)", a->submits, a->pagingOps, a->lastCompleted, a->irqCount, a->irqErrs);
    a->started = FALSE;
    if (a->dispOn) DispStop(&a->disp);
    GpuCoreIrqEnable(FALSE);
    KeCancelTimer(&a->fenceTimer);
    KeRemoveQueueDpc(&a->fenceDpc);
    KeRemoveQueueDpc(&a->doneDpc);
    KeFlushQueuedDpcs();
    if (a->vramVa) { MmUnmapIoSpace(a->vramVa, a->vramLen); a->vramVa = NULL; }
    if (a->gpuRan) { GpuCoreRelease(); a->gpuRan = FALSE; }
    return STATUS_SUCCESS;
}
static NTSTATUS APIENTRY RemoveDevice(IN_CONST_PVOID ctx)
{
    Say("RemoveDevice");
    AddLog("RemoveDevice: context %p", ctx);
    if (ctx) { ExFreePool(ctx); InterlockedDecrement(&adapters); }
    return STATUS_SUCCESS;
}
static NTSTATUS APIENTRY DispatchIoRequest(IN_CONST_PVOID ctx, IN_ULONG src, IN_PVIDEO_REQUEST_PACKET vrp)
{
    UNREFERENCED_PARAMETER(ctx); UNREFERENCED_PARAMETER(src); UNREFERENCED_PARAMETER(vrp);
    return STATUS_NOT_SUPPORTED;
}
static BOOLEAN APIENTRY InterruptRoutine(IN_CONST_PVOID ctx, IN_ULONG msg)
{
    ADAPTER *a = (ADAPTER *)ctx; ULONG ist = 0; BOOLEAN errSeen = FALSE, needDpc = FALSE;
    UNREFERENCED_PARAMETER(msg);
    if (!a->started || !a->irqOn) return FALSE;
    if (!GpuCoreHandleIrq(&ist, &errSeen)) return FALSE;
    InterlockedIncrement(&a->irqCount);
    if (errSeen) { InterlockedIncrement(&a->irqErrs); needDpc = TRUE; }
    if (a->ring) {
        LONG wf = (LONG)GpuCoreFenceRead();
        LONG mf = (LONG)GpuCoreFenceSlot(1);
        if (wf && (wf - a->lastCompleted) > 0) {
            ReportWddmFenceDirql(a, wf);
            needDpc = TRUE;
        }
        if (mf != a->lastMsmFence) {
            a->lastMsmFence = mf;
            needDpc = TRUE;
        }
    }
    if (needDpc) a->dx.DxgkCbQueueDpc(a->dx.DeviceHandle);
    return TRUE;
}
static VOID APIENTRY DpcRoutine(IN_CONST_PVOID ctx)
{
    ADAPTER *a = (ADAPTER *)ctx;
    a->dx.DxgkCbNotifyDpc(a->dx.DeviceHandle);
    MsmSignalFence();
}
static NTSTATUS APIENTRY QueryChildRelations(IN_CONST_PVOID ctx, PDXGK_CHILD_DESCRIPTOR rel, IN_ULONG size)
{
    ADAPTER *a = (ADAPTER *)ctx;
    if (a->dispOn) return DispQueryChildRelations(&a->disp, rel, size);
    return STATUS_SUCCESS;   /* 0 children: the zeroed terminator array is left as dxgkrnl gave it */
}
static NTSTATUS APIENTRY QueryChildStatus(IN_CONST_PVOID ctx, INOUT_PDXGK_CHILD_STATUS cs, IN_BOOLEAN nonDestructive)
{
    ADAPTER *a = (ADAPTER *)ctx;
    UNREFERENCED_PARAMETER(nonDestructive);
    if (a->dispOn) return DispQueryChildStatus(&a->disp, cs);
    return STATUS_INVALID_PARAMETER;
}
static NTSTATUS APIENTRY QueryDeviceDescriptor(IN_CONST_PVOID ctx, IN_ULONG uid, INOUT_PDXGK_DEVICE_DESCRIPTOR dd)
{
    ADAPTER *a = (ADAPTER *)ctx;
    if (a->dispOn) return DispQueryDeviceDescriptor(&a->disp, uid, dd);
    return STATUS_MONITOR_NO_MORE_DESCRIPTOR_DATA;
}
static NTSTATUS APIENTRY SetPowerState(IN_CONST_PVOID ctx, IN_ULONG uid, IN_DEVICE_POWER_STATE ds, IN_POWER_ACTION pa)
{
    UNREFERENCED_PARAMETER(ctx); UNREFERENCED_PARAMETER(pa);
    Say("SetPowerState uid %lx D%d", uid, (int)ds - 1);
    return STATUS_SUCCESS;
}
static NTSTATUS APIENTRY NotifyAcpiEvent(IN_CONST_PVOID ctx, IN_DXGK_EVENT_TYPE t, IN_ULONG ev, IN_PVOID arg, OUT_PULONG req)
{
    UNREFERENCED_PARAMETER(ctx); UNREFERENCED_PARAMETER(t); UNREFERENCED_PARAMETER(ev); UNREFERENCED_PARAMETER(arg);
    *req = 0;
    return STATUS_SUCCESS;
}
static VOID APIENTRY ResetDevice(IN_CONST_PVOID ctx) { UNREFERENCED_PARAMETER(ctx); }
static VOID APIENTRY Unload(VOID)
{
    Say("Unload");
    AddLog("Unload (live adapters %ld)", adapters);
    MsmUnload();   /* removes the process notify routine before the image goes away */
    if (pkey) { ZwClose(pkey); pkey = NULL; }
}
static NTSTATUS APIENTRY QueryInterface(IN_CONST_PVOID ctx, IN_PQUERY_INTERFACE qi)
{
    ADAPTER *a = (ADAPTER *)ctx;
    if (a->dispOn) return DispQueryInterface(&a->disp, qi);
    return STATUS_NOT_SUPPORTED;
}
static VOID APIENTRY ControlEtwLogging(IN_BOOLEAN enable, IN_ULONG flags, IN_UCHAR level)
{
    UNREFERENCED_PARAMETER(enable); UNREFERENCED_PARAMETER(flags); UNREFERENCED_PARAMETER(level);
}

/* ======================= render DDIs ======================= */
static NTSTATUS QaiInner(ADAPTER *a, IN_CONST_PDXGKARG_QUERYADAPTERINFO q);
static NTSTATUS APIENTRY QueryAdapterInfo(IN_CONST_HANDLE h, IN_CONST_PDXGKARG_QUERYADAPTERINFO q)
{
    NTSTATUS r = QaiInner((ADAPTER *)h, q);
    if (qaiLines < 200) { qaiLines++; Say("QueryAdapterInfo type %d in %u out %u -> %08lX", q->Type, q->InputDataSize, q->OutputDataSize, r); }
    return r;
}
static NTSTATUS QaiInner(ADAPTER *a, IN_CONST_PDXGKARG_QUERYADAPTERINFO q)
{
    switch (q->Type) {
    case DXGKQAITYPE_DRIVERCAPS: {
        DXGK_DRIVERCAPS *c = (DXGK_DRIVERCAPS *)q->pOutputData;
        if (q->OutputDataSize < sizeof *c) return STATUS_BUFFER_TOO_SMALL;
        RtlZeroMemory(c, sizeof *c);
        c->HighestAcceptableAddress.QuadPart = (1ll << 40) - 1;   /* GPU SMMU PA size 40 bits */
        c->MaxAllocationListSlotId = 16;
        c->ApertureSegmentCommitLimit = SEG_BYTES;
        c->FlipCaps.FlipOnVSyncMmIo = 1;                          /* mandatory for WDDM 2.0+ render drivers */
        c->PresentationCaps.AlignmentShift = 2;
        if (caps & 0x1) {
            if (!a || !a->dispOn) c->PresentationCaps.SupportKernelModeCommandBuffer = 1;
            c->PresentationCaps.MaxTextureWidthShift = 2;
            c->PresentationCaps.MaxTextureHeightShift = 2;
        }
        if (caps & 0x8) c->PresentationCaps.DriverSupportsCddDwmInterop = 1;
        c->SchedulingCaps.MultiEngineAware = 1;
        c->SchedulingCaps.PreemptionAware = (caps & 0x10) ? 0 : 1;
        c->SchedulingCaps.CancelCommandAware = (caps & 0x2) ? 1 : 0;
        c->GpuEngineTopology.NbAsymetricProcessingNodes = 1;
        c->WDDMVersion = DXGKDDI_WDDMv2;                          /* WDDM 2.0 physical mode (dxgmms2 + Task Manager) */
        c->PreemptionCaps.GraphicsPreemptionGranularity = (caps & 0x10) ? D3DKMDT_GRAPHICS_PREEMPTION_NONE : D3DKMDT_GRAPHICS_PREEMPTION_DMA_BUFFER_BOUNDARY;
        c->PreemptionCaps.ComputePreemptionGranularity = (caps & 0x10) ? D3DKMDT_COMPUTE_PREEMPTION_NONE : D3DKMDT_COMPUTE_PREEMPTION_DMA_BUFFER_BOUNDARY;
        c->SupportPerEngineTDR = 1;                                /* mandatory for render drivers */
        if (a && a->dispOn) {
            c->SupportNonVGA = TRUE;
            c->SupportDirectFlip = 1;
            c->MaxQueuedFlipOnVSync = 2;
            c->FlipCaps.FlipOnVSyncWithNoWait = 1;
            c->MemoryManagementCaps.SectionBackedPrimary = 1;
            c->PresentationCaps.NoScreenToScreenBlt = 1;
            c->PresentationCaps.NoOverlapScreenBlt = 1;
        }
        Say("  DRIVERCAPS (Caps %lx): wddm %x pres %08x flip %08x sched %08x mm %08x nodes %u preempt %d/%d tdr %d hiaddr %I64x disp %u",
            caps, c->WDDMVersion, c->PresentationCaps.Value, c->FlipCaps.Value, c->SchedulingCaps.Value, c->MemoryManagementCaps.Value,
            c->GpuEngineTopology.NbAsymetricProcessingNodes, c->PreemptionCaps.GraphicsPreemptionGranularity,
            c->PreemptionCaps.ComputePreemptionGranularity, c->SupportPerEngineTDR, c->HighestAcceptableAddress.QuadPart,
            a && a->dispOn ? 1u : 0u);
        return STATUS_SUCCESS;
    }
    case DXGKQAITYPE_DISPLAY_DRIVERCAPS_EXTENSION:
        if (q->OutputDataSize < sizeof(DXGK_DISPLAY_DRIVERCAPS_EXTENSION)) return STATUS_BUFFER_TOO_SMALL;
        RtlZeroMemory(q->pOutputData, q->OutputDataSize);
        return STATUS_SUCCESS;
    case DXGKQAITYPE_QUERYSEGMENT3: {
        DXGK_QUERYSEGMENTOUT3 *s = (DXGK_QUERYSEGMENTOUT3 *)q->pOutputData;
        if (q->OutputDataSize < sizeof *s) return STATUS_BUFFER_TOO_SMALL;
        if (s->pSegmentDescriptor) {   /* seg 1 = aperture (shared), seg 2 = dedicated 512M VRAM */
            DXGK_SEGMENTDESCRIPTOR3 *d = s->pSegmentDescriptor;
            RtlZeroMemory(d, 2 * sizeof *d);
            d[0].Flags.Aperture = 1;
            d[0].BaseAddress.QuadPart = SEG_GPU_BASE;
            d[0].Size = SEG_BYTES;
            d[0].CommitLimit = SEG_BYTES;
            d[1].Flags.CpuVisible = 1;
            d[1].Flags.DirectFlip = 1;
            d[1].BaseAddress.QuadPart = VRAM_GPU_BASE;
            d[1].CpuTranslatedAddress.QuadPart = a && a->vramLen ? a->vramPa.QuadPart : (LONGLONG)VRAM_PA_BASE;
            d[1].Size = a && a->vramLen ? a->vramLen : VRAM_BYTES;
        }
        s->NbSegment = 2;
        s->PagingBufferSegmentId = 0;   /* paging buffers in system memory */
        s->PagingBufferSize = DMA_BYTES;
        s->PagingBufferPrivateDataSize = 0;
        return STATUS_SUCCESS;
    }
    case DXGKQAITYPE_QUERYSEGMENT4: {
        const DXGK_QUERYSEGMENTIN4 *in = (const DXGK_QUERYSEGMENTIN4 *)q->pInputData;
        DXGK_QUERYSEGMENTOUT4 *s = (DXGK_QUERYSEGMENTOUT4 *)q->pOutputData;
        if (q->pInputData && q->InputDataSize >= sizeof *in && in->PhysicalAdapterIndex != 0) return STATUS_INVALID_PARAMETER;
        if (q->OutputDataSize < sizeof *s) return STATUS_BUFFER_TOO_SMALL;
        if (s->pSegmentDescriptor) {
            SIZE_T stride = s->SegmentDescriptorStride ? s->SegmentDescriptorStride : sizeof(DXGK_SEGMENTDESCRIPTOR4);
            DXGK_SEGMENTDESCRIPTOR4 *d0, *d1;
            if (stride < sizeof *d0) return STATUS_BUFFER_TOO_SMALL;
            d0 = (DXGK_SEGMENTDESCRIPTOR4 *)s->pSegmentDescriptor;
            d1 = (DXGK_SEGMENTDESCRIPTOR4 *)((PUCHAR)s->pSegmentDescriptor + stride);
            RtlZeroMemory(d0, stride);
            d0->Flags.Aperture = 1;
            d0->Flags.NonLocalBudgetGroup = 1;
            d0->BaseAddress.QuadPart = SEG_GPU_BASE;
            d0->Size = SEG_BYTES;
            d0->CommitLimit = SEG_BYTES;
            RtlZeroMemory(d1, stride);
            d1->Flags.CpuVisible = 1;
            d1->Flags.DirectFlip = 1;
            d1->Flags.LocalBudgetGroup = 1;
            d1->BaseAddress.QuadPart = VRAM_GPU_BASE;
            d1->CpuTranslatedAddress.QuadPart = a && a->vramLen ? a->vramPa.QuadPart : (LONGLONG)VRAM_PA_BASE;
            d1->Size = a && a->vramLen ? a->vramLen : VRAM_BYTES;
        }
        s->NbSegment = 2;
        s->PagingBufferSegmentId = 0;
        s->PagingBufferSize = DMA_BYTES;
        s->PagingBufferPrivateDataSize = 0;
        s->SegmentDescriptorStride = sizeof(DXGK_SEGMENTDESCRIPTOR4);
        return STATUS_SUCCESS;
    }
    case DXGKQAITYPE_PHYSICALADAPTERCAPS: {
        const DXGK_QUERYPHYSICALADAPTERCAPSIN *in = (const DXGK_QUERYPHYSICALADAPTERCAPSIN *)q->pInputData;
        DXGK_PHYSICALADAPTERCAPS p;
        const ULONG minSz = RTL_SIZEOF_THROUGH_FIELD(DXGK_PHYSICALADAPTERCAPS, Flags);   /* WDDM 2.0 passes 20 bytes (no tail pad) */
        if (q->pInputData && q->InputDataSize >= sizeof *in && in->PhysicalAdapterIndex != 0) return STATUS_INVALID_PARAMETER;
        if (q->OutputDataSize < minSz) return STATUS_BUFFER_TOO_SMALL;
        RtlZeroMemory(&p, sizeof p);
        p.NumExecutionNodes = 1;
        p.PagingNodeIndex = 0;
        p.DxgkPhysicalAdapterHandle = a ? a->dx.DeviceHandle : NULL;
        p.Flags.Value = 0;
        RtlCopyMemory(q->pOutputData, &p, q->OutputDataSize < sizeof p ? q->OutputDataSize : sizeof p);
        return STATUS_SUCCESS;
    }
    case DXGKQAITYPE_HISTORYBUFFERPRECISION:   /* asked of every adapter; refusing it reset OnePlus' adapter (ddi.c note, facts only) */
        if (q->OutputDataSize < sizeof(DXGKARG_HISTORYBUFFERPRECISION)) return STATUS_BUFFER_TOO_SMALL;
        ((DXGKARG_HISTORYBUFFERPRECISION *)q->pOutputData)->PrecisionBits = 64;
        return STATUS_SUCCESS;
    case DXGKQAITYPE_UMDRIVERPRIVATE:   /* v0.8c: dword 0 = RUAN_UMD_MAGIC so wddmtest.exe finds this adapter */
        RtlZeroMemory(q->pOutputData, q->OutputDataSize);
        if (q->OutputDataSize >= sizeof(ULONG)) *(ULONG *)q->pOutputData = RUAN_UMD_MAGIC;
        return STATUS_SUCCESS;
    case DXGKQAITYPE_NUMPOWERCOMPONENTS:
        if (q->OutputDataSize < sizeof(UINT)) return STATUS_BUFFER_TOO_SMALL;
        *(UINT *)q->pOutputData = 0;
        return STATUS_SUCCESS;
    default:
        return STATUS_NOT_SUPPORTED;
    }
}
/* v0.11: a real device context: the adapter + the msm state (BOs) of the creating process */
typedef struct { ADAPTER *a; MSMDEV *m; } DEVCTX;
static NTSTATUS APIENTRY CreateDevice(IN_CONST_HANDLE h, INOUT_PDXGKARG_CREATEDEVICE cd)
{
    /* v0.5 bugcheck 0x7E at ruanwddm+0x231c: pInfo is a UNION with the input Flags ("obsolete: backward compatibility only",
     * d3dkmddi.h); writing through it wrote through the flag bits. WDDM 1.x reports DMA/list sizes in CreateContext's ContextInfo. */
    DEVCTX *dc = (DEVCTX *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof *dc, 'DWUR');
    if (!dc) return STATUS_NO_MEMORY;
    dc->a = (ADAPTER *)h;
    dc->m = MsmDeviceCreate();
    if (!dc->m) { ExFreePool(dc); return STATUS_NO_MEMORY; }
    Say("CreateDevice (flags %x) pid %p -> %p", cd->Flags.Value, PsGetCurrentProcessId(), dc);
    cd->hDevice = dc;
    return STATUS_SUCCESS;
}
static NTSTATUS APIENTRY DestroyDevice(IN_CONST_HANDLE hd)
{
    DEVCTX *dc = (DEVCTX *)hd;
    Say("DestroyDevice %p in pid %p", dc, PsGetCurrentProcessId());
    MsmDeviceDestroy(dc->m);
    ExFreePool(dc);
    return STATUS_SUCCESS;
}
/* Display / render / standard allocations (Segment 1 aperture or Segment 2 512 MiB Dedicated VRAM). */
typedef struct { ULONG Magic, Size, Width, Height, Pitch, Format, Kind, Flags; } RALLOC;
#define RUAN_PRESENT_MAGIC     0x4E535250u   /* 'PRSN' */
#define RUAN_PRESENT_NOP       0u
#define RUAN_PRESENT_BLT       1u
#define RUAN_PRESENT_FILL      2u
#define RUAN_PRESENT_MAX_RECTS 16u
typedef struct {
    ULONG Magic, Op, Color, NumRects;
    RALLOC *Src, *Dst;
    RECT SrcRect, DstRect;
    RECT Rects[RUAN_PRESENT_MAX_RECTS];
} RUAN_PRESENT_PRIV;

static const RUAN_ALLOC_DISP *FindDispDesc(const VOID *p, UINT sz)
{
    const RUAN_ALLOC_DISP *d = (const RUAN_ALLOC_DISP *)p;
    return (d && sz >= sizeof *d && d->Magic == RUAN_ALLOC_DISP_MAGIC) ? d : NULL;
}
static NTSTATUS APIENTRY CreateAllocation(IN_CONST_HANDLE h, INOUT_PDXGKARG_CREATEALLOCATION ca)
{
    UINT i;
    UNREFERENCED_PARAMETER(h);
    for (i = 0; i < ca->NumAllocations; i++) {
        DXGK_ALLOCATIONINFO *ai = &ca->pAllocationInfo[i];
        const RUAN_ALLOC_PRIV *pv = (const RUAN_ALLOC_PRIV *)ai->pPrivateDriverData;
        const RUAN_ALLOC_DISP *dv = FindDispDesc(ai->pPrivateDriverData, ai->PrivateDriverDataSize);
        RALLOC *ra;
        BOOLEAN wantVram;
        if (!dv) dv = FindDispDesc(ca->pPrivateDriverData, ca->PrivateDriverDataSize);
        if (dv) {
            if (!dv->Size || dv->Size > VRAM_BYTES / 2) {
                Say("CreateAllocation[%u] refused: disp size %u", i, dv->Size);
                while (i--) { ExFreePool(ca->pAllocationInfo[i].hAllocation); ca->pAllocationInfo[i].hAllocation = NULL; }
                return STATUS_INVALID_PARAMETER;
            }
            ra = (RALLOC *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof *ra, 'DWUR');
            if (!ra) { while (i--) { ExFreePool(ca->pAllocationInfo[i].hAllocation); ca->pAllocationInfo[i].hAllocation = NULL; } return STATUS_NO_MEMORY; }
            ra->Magic = RUAN_ALLOC_DISP_MAGIC;
            ra->Size = (dv->Size + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
            ra->Width = dv->Width; ra->Height = dv->Height; ra->Pitch = dv->Pitch;
            ra->Format = dv->Format; ra->Kind = dv->Kind; ra->Flags = dv->Flags;
            wantVram = TRUE;
        } else if (ai->PrivateDriverDataSize == sizeof *pv && pv &&
                   (pv->Magic == RUAN_ALLOC_MAGIC || pv->Magic == RUAN_ALLOC_VRAM_MAGIC) &&
                   pv->Size && pv->Size <= VRAM_BYTES / 2) {
            wantVram = (pv->Magic == RUAN_ALLOC_VRAM_MAGIC);
            if (!wantVram && pv->Size > SEG_BYTES / 4) {
                Say("CreateAllocation[%u] refused: aperture size %u too large", i, pv->Size);
                while (i--) { ExFreePool(ca->pAllocationInfo[i].hAllocation); ca->pAllocationInfo[i].hAllocation = NULL; }
                return STATUS_INVALID_PARAMETER;
            }
            ra = (RALLOC *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof *ra, 'DWUR');
            if (!ra) { while (i--) { ExFreePool(ca->pAllocationInfo[i].hAllocation); ca->pAllocationInfo[i].hAllocation = NULL; } return STATUS_NO_MEMORY; }
            RtlZeroMemory(ra, sizeof *ra);
            ra->Magic = pv->Magic;
            ra->Size = (pv->Size + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
        } else {
            Say("CreateAllocation[%u] refused: private data size %u", i, ai->PrivateDriverDataSize);
            while (i--) { ExFreePool(ca->pAllocationInfo[i].hAllocation); ca->pAllocationInfo[i].hAllocation = NULL; }
            return STATUS_INVALID_PARAMETER;
        }
        ai->hAllocation = ra;
        ai->Alignment = PAGE_SIZE;
        ai->Size = ra->Size;
        ai->PitchAlignedSize = 0;
        ai->HintedBank.Value = 0;
        ai->PreferredSegment.Value = 0;
        if (wantVram) {
            ai->PreferredSegment.SegmentId0 = 2;
            ai->PreferredSegment.Direction0 = 0;
            ai->SupportedReadSegmentSet = 0x2;    /* bit 1 = segment 2 (dedicated VRAM) */
            ai->SupportedWriteSegmentSet = 0x2;
            ai->EvictionSegmentSet = 0;
        } else {
            ai->PreferredSegment.SegmentId0 = 1;
            ai->SupportedReadSegmentSet = 0x3;    /* segment 1 (aperture) or 2 (VRAM) */
            ai->SupportedWriteSegmentSet = 0x3;
            ai->EvictionSegmentSet = 0;
        }
        ai->PhysicalAdapterIndex = 0;
        ai->FlagsWddm2.Value = 0;
        ai->FlagsWddm2.CpuVisible = 1;
        ai->pAllocationUsageHint = NULL;
        ai->AllocationPriority = (ra->Flags & RUAN_ALLOC_F_PRIMARY) ? D3DDDI_ALLOCATIONPRIORITY_MAXIMUM : D3DDDI_ALLOCATIONPRIORITY_NORMAL;
        if (!dv) Say("CreateAllocation[%u]: %lu bytes -> %p (seg %s)", i, ra->Size, ra, wantVram ? "VRAM" : "aperture");
        else Say("CreateAllocation[%u]: DISP %lux%lu fmt %lu (%lu bytes) -> %p", i, ra->Width, ra->Height, ra->Format, ra->Size, ra);
    }
    return STATUS_SUCCESS;
}
static NTSTATUS APIENTRY DestroyAllocation(IN_CONST_HANDLE h, IN_CONST_PDXGKARG_DESTROYALLOCATION da)
{
    UINT i;
    for (i = 0; i < da->NumAllocations; i++) if (da->pAllocationList[i]) ExFreePool((PVOID)da->pAllocationList[i]);
    Say("DestroyAllocation x%u", da->NumAllocations);
    {   /* v0.9 diagnostics collected at DISPATCH, printed here at PASSIVE */
        ADAPTER *a = (ADAPTER *)h; ULONG rp = 0, wp = 0, rs = 0, hf = 0;
        if (a->apOn) GpuCoreRingState(&rp, &wp, &rs, &hf);
        Say("  so far: patches %ld (last allocation segment %ld pa %08lx), ring IBs %ld, fence-only %ld, ring full %ld, submits %ld,"
            " last submitted %ld, completed %ld, fence page %lu, rptr %lu/%lu rbbm %08lx cp_hw_fault %08lx, paging ops %ld, preempts %ld", a->patches,
            a->patchSeg, (ULONG)a->patchPa, a->ibSubmits, a->fenceOnly, a->ringBusy, a->submits, a->lastSubmitted, a->lastCompleted,
            GpuCoreFenceRead(), rp, wp, rs, hf, a->pagingOps, a->preempts);
        Say("  last IB %08lx x%ld dwords, DMA head after Patch: %08lx %08lx %08lx %08lx %08lx %08lx", (ULONG)a->lastIbGva, a->lastIbDw,
            a->dmaHead[0], a->dmaHead[1], a->dmaHead[2], a->dmaHead[3], a->dmaHead[4], a->dmaHead[5]);
        if (a->apOn) GpuCorePostMortem((ULONG)a->lastIbGva, (ULONG)a->patchPa);
    }
    return STATUS_SUCCESS;
}
static NTSTATUS APIENTRY DescribeAllocation(IN_CONST_HANDLE h, INOUT_PDXGKARG_DESCRIBEALLOCATION da)
{
    const RALLOC *ra = (const RALLOC *)da->hAllocation;
    UNREFERENCED_PARAMETER(h);
    if (!ra || ra->Magic != RUAN_ALLOC_DISP_MAGIC) return STATUS_NOT_SUPPORTED;
    da->Width = ra->Width;
    da->Height = ra->Height;
    da->Format = ra->Format ? (D3DDDIFORMAT)ra->Format : D3DDDIFMT_A8R8G8B8;
    da->MultisampleMethod.NumSamples = 0;
    da->MultisampleMethod.NumQualityLevels = 0;
    da->RefreshRate.Numerator = RUAN_FB_HZ;
    da->RefreshRate.Denominator = 1;
    da->PrivateDriverFormatAttribute = 0;
    da->Rotation = D3DDDI_ROTATION_IDENTITY;
    return STATUS_SUCCESS;
}
static NTSTATUS APIENTRY GetStandardAllocationDriverData(IN_CONST_HANDLE h, INOUT_PDXGKARG_GETSTANDARDALLOCATIONDRIVERDATA sd)
{
    ADAPTER *a = (ADAPTER *)h;
    RUAN_ALLOC_DISP d;
    if (!a || !a->dispOn) return STATUS_NOT_SUPPORTED;
    RtlZeroMemory(&d, sizeof d);
    d.Magic = RUAN_ALLOC_DISP_MAGIC;
    d.Kind = (ULONG)sd->StandardAllocationType;
    switch (sd->StandardAllocationType) {
    case D3DKMDT_STANDARDALLOCATION_SHAREDPRIMARYSURFACE:
        d.Width = sd->pCreateSharedPrimarySurfaceData->Width;
        d.Height = sd->pCreateSharedPrimarySurfaceData->Height;
        d.Format = (ULONG)sd->pCreateSharedPrimarySurfaceData->Format;
        d.Flags = RUAN_ALLOC_F_PRIMARY;
        break;
    case D3DKMDT_STANDARDALLOCATION_SHADOWSURFACE:
        d.Width = sd->pCreateShadowSurfaceData->Width;
        d.Height = sd->pCreateShadowSurfaceData->Height;
        d.Format = (ULONG)sd->pCreateShadowSurfaceData->Format;
        sd->pCreateShadowSurfaceData->Pitch = d.Width * 4u;
        break;
    case D3DKMDT_STANDARDALLOCATION_STAGINGSURFACE:
        d.Width = sd->pCreateStagingSurfaceData->Width;
        d.Height = sd->pCreateStagingSurfaceData->Height;
        d.Format = (ULONG)D3DDDIFMT_X8R8G8B8;
        sd->pCreateStagingSurfaceData->Pitch = d.Width * 4u;
        break;
    case D3DKMDT_STANDARDALLOCATION_GDISURFACE:
        d.Width = sd->pCreateGdiSurfaceData->Width;
        d.Height = sd->pCreateGdiSurfaceData->Height;
        d.Format = (ULONG)sd->pCreateGdiSurfaceData->Format;
        sd->pCreateGdiSurfaceData->Pitch = d.Width * 4u;
        break;
    default:
        Say("GetStandardAllocationDriverData type %d refused", sd->StandardAllocationType);
        return STATUS_NOT_SUPPORTED;
    }
    d.Pitch = d.Width * 4u;
    d.Size = (d.Pitch * d.Height + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
    if (sd->pAllocationPrivateDriverData && sd->AllocationPrivateDriverDataSize >= sizeof d) {
        RtlCopyMemory(sd->pAllocationPrivateDriverData, &d, sizeof d);
    }
    sd->AllocationPrivateDriverDataSize = sizeof d;
    sd->ResourcePrivateDriverDataSize = 0;
    return STATUS_SUCCESS;
}
static NTSTATUS APIENTRY AcquireSwizzlingRange(IN_CONST_HANDLE h, INOUT_PDXGKARG_ACQUIRESWIZZLINGRANGE r)
{
    UNREFERENCED_PARAMETER(h); UNREFERENCED_PARAMETER(r);
    return STATUS_NOT_SUPPORTED;
}
static NTSTATUS APIENTRY ReleaseSwizzlingRange(IN_CONST_HANDLE h, IN_CONST_PDXGKARG_RELEASESWIZZLINGRANGE r)
{
    UNREFERENCED_PARAMETER(h); UNREFERENCED_PARAMETER(r);
    return STATUS_SUCCESS;
}
static PUCHAR VramSlice(ADAPTER *a, const DXGK_ALLOCATIONLIST *al, const RALLOC *ra)
{
    ULONGLONG addr, off;
    if (!a->vramVa || !al || !ra || al->SegmentId != 2) return NULL;
    addr = (ULONGLONG)al->PhysicalAddress.QuadPart;
    off = addr >= VRAM_GPU_BASE ? addr - VRAM_GPU_BASE : addr;
    if (off + ra->Size > a->vramLen) return NULL;
    return a->vramVa + off;
}
static BOOLEAN ExecPresentList(ADAPTER *a, const DXGK_ALLOCATIONLIST *al, UINT alSize, const RUAN_PRESENT_PRIV *pr)
{
    PUCHAR srcBase = NULL, dstBase;
    ULONG i, cnt;
    const RECT *rects;
    RECT fallback;
    if (!a || !al || !pr->Dst || pr->Dst->Width == 0 || pr->Dst->Height == 0 || pr->Dst->Pitch == 0 ||
        alSize <= DXGK_PRESENT_DESTINATION_INDEX) return FALSE;
    dstBase = VramSlice(a, &al[DXGK_PRESENT_DESTINATION_INDEX], pr->Dst);
    if (!dstBase) return FALSE;
    if (pr->Op == RUAN_PRESENT_BLT) {
        if (!pr->Src || pr->Src->Width == 0 || pr->Src->Height == 0 || pr->Src->Pitch == 0) return FALSE;
        srcBase = VramSlice(a, &al[DXGK_PRESENT_SOURCE_INDEX], pr->Src);
        if (!srcBase) return FALSE;
    }
    if (pr->NumRects) { cnt = pr->NumRects; rects = pr->Rects; }
    else { cnt = 1; fallback = pr->DstRect; rects = &fallback; }
    for (i = 0; i < cnt; i++) {
        LONG dl = rects[i].left < 0 ? 0 : rects[i].left;
        LONG dt = rects[i].top < 0 ? 0 : rects[i].top;
        LONG dr = rects[i].right > (LONG)pr->Dst->Width ? (LONG)pr->Dst->Width : rects[i].right;
        LONG db = rects[i].bottom > (LONG)pr->Dst->Height ? (LONG)pr->Dst->Height : rects[i].bottom;
        LONG sx = pr->SrcRect.left + (dl - pr->DstRect.left);
        LONG sy = pr->SrcRect.top + (dt - pr->DstRect.top);
        LONG y;
        if (dl >= dr || dt >= db) continue;
        if (pr->Op == RUAN_PRESENT_BLT) {
            LONG w, rows;
            if (sx < 0) { dl -= sx; sx = 0; }
            if (sy < 0) { dt -= sy; sy = 0; }
            if (dl >= dr || dt >= db || sx >= (LONG)pr->Src->Width || sy >= (LONG)pr->Src->Height) continue;
            w = dr - dl;
            if (sx + w > (LONG)pr->Src->Width) w = (LONG)pr->Src->Width - sx;
            rows = db - dt;
            if (sy + rows > (LONG)pr->Src->Height) rows = (LONG)pr->Src->Height - sy;
            for (y = 0; y < rows; y++) {
                RtlCopyMemory(dstBase + (SIZE_T)(dt + y) * pr->Dst->Pitch + (SIZE_T)dl * 4u,
                              srcBase + (SIZE_T)(sy + y) * pr->Src->Pitch + (SIZE_T)sx * 4u, (SIZE_T)w * 4u);
            }
        } else if (pr->Op == RUAN_PRESENT_FILL) {
            LONG x, w = dr - dl;
            for (y = dt; y < db; y++) {
                volatile ULONG *row = (volatile ULONG *)(dstBase + (SIZE_T)y * pr->Dst->Pitch + (SIZE_T)dl * 4u);
                for (x = 0; x < w; x++) row[x] = pr->Color;
            }
        }
    }
    __dsb(_ARM64_BARRIER_SY);
    return TRUE;
}
/* v0.9: write each patched allocation's segment address (+AllocationOffset) as a 32-bit GPU VA into the DMA buffer (the aperture is below
 * 4 GiB; the client writes the high dword 0), then clean the submitted range so the CP reads it from RAM. Runs at any IRQL: no Say. */
static NTSTATUS APIENTRY Patch(IN_CONST_HANDLE h, IN_CONST_PDXGKARG_PATCH p)
{
    ADAPTER *a = (ADAPTER *)h; UINT i;
    ULONG subLen = p->DmaBufferSubmissionEndOffset > p->DmaBufferSubmissionStartOffset
                 ? p->DmaBufferSubmissionEndOffset - p->DmaBufferSubmissionStartOffset : 0;
    a->lastPatchDmaOff = (LONG)p->DmaBufferSubmissionStartOffset;
    a->lastPatchStart = (LONG)p->PatchLocationListSubmissionStart;
    a->lastPatchLen = (LONG)p->PatchLocationListSubmissionLength;
    if (p->AllocationListSize > 0) {
        a->patchSeg = p->pAllocationList[0].SegmentId;
        a->patchPa = (LONG)p->pAllocationList[0].PhysicalAddress.LowPart;
    }
    for (i = p->PatchLocationListSubmissionStart; i < p->PatchLocationListSubmissionStart + p->PatchLocationListSubmissionLength; i++) {
        const D3DDDI_PATCHLOCATIONLIST *pl = &p->pPatchLocationList[i]; const DXGK_ALLOCATIONLIST *al;
        if (pl->AllocationIndex >= p->AllocationListSize || pl->PatchOffset + 4 > p->DmaBufferSubmissionEndOffset) return STATUS_INVALID_PARAMETER;
        al = &p->pAllocationList[pl->AllocationIndex];
        *(ULONG *)((PUCHAR)p->pDmaBuffer + pl->PatchOffset) = (ULONG)(al->PhysicalAddress.QuadPart + pl->AllocationOffset);
        InterlockedIncrement(&a->patches); a->patchSeg = al->SegmentId; a->patchPa = (LONG)al->PhysicalAddress.LowPart;
    }
    if (p->pDmaBufferPrivateData) {
        ULONG off;
        for (off = p->DmaBufferPrivateDataSubmissionStartOffset;
             off + sizeof(RUAN_PRESENT_PRIV) <= p->DmaBufferPrivateDataSubmissionEndOffset;
             off += sizeof(RUAN_PRESENT_PRIV)) {
            const RUAN_PRESENT_PRIV *pr = (const RUAN_PRESENT_PRIV *)((const UCHAR *)p->pDmaBufferPrivateData + off);
            if (pr->Magic == RUAN_PRESENT_MAGIC && pr->Op != RUAN_PRESENT_NOP) ExecPresentList(a, p->pAllocationList, p->AllocationListSize, pr);
        }
    }
    RtlZeroMemory(a->dmaHead, sizeof a->dmaHead);
    if (subLen) {
        ULONG cpy = subLen < sizeof a->dmaHead ? subLen : sizeof a->dmaHead;
        RtlCopyMemory(a->dmaHead, (PUCHAR)p->pDmaBuffer + p->DmaBufferSubmissionStartOffset, cpy);
        DcacheClean((PUCHAR)p->pDmaBuffer + p->DmaBufferSubmissionStartOffset, subLen);
    }
    if (KeGetCurrentIrql() == PASSIVE_LEVEL && InterlockedIncrement(&a->patchLogs) <= 10)
        Say("Patch[%ld]: seg %u dpa %I64x off %u..%u sub %u+%u allocs %u al0(seg %u pa %I64x) dw %08x %08x %08x %08x",
            a->patchLogs, p->DmaBufferSegmentId, p->DmaBufferPhysicalAddress.QuadPart, p->DmaBufferSubmissionStartOffset,
            p->DmaBufferSubmissionEndOffset, p->PatchLocationListSubmissionStart, p->PatchLocationListSubmissionLength,
            p->AllocationListSize, p->AllocationListSize ? p->pAllocationList[0].SegmentId : 0,
            p->AllocationListSize ? p->pAllocationList[0].PhysicalAddress.QuadPart : 0ull,
            a->dmaHead[0], a->dmaHead[1], a->dmaHead[2], a->dmaHead[3]);
    return STATUS_SUCCESS;
}
static NTSTATUS APIENTRY SubmitCommand(IN_CONST_HANDLE h, IN_CONST_PDXGKARG_SUBMITCOMMAND sc)
{
    ADAPTER *a = (ADAPTER *)h;
    InterlockedIncrement(&a->submits);
    a->lastSubmitted = (LONG)sc->SubmissionFenceId;
    if (a->ring) {   /* v0.9: everything goes through the ring in order; aperture DMA buffers run as an IB, the rest is fence-only */
        ULONG dw = (sc->DmaBufferSubmissionEndOffset - sc->DmaBufferSubmissionStartOffset) / 4; NTSTATUS st;
        BOOLEAN ib = sc->DmaBufferSegmentId == 1 && dw;
        if (ib) { a->lastIbGva = (LONG)(sc->DmaBufferPhysicalAddress.QuadPart + sc->DmaBufferSubmissionStartOffset); a->lastIbDw = (LONG)dw; }
        st = GpuCoreSubmitIb(ib ? (ULONG)(sc->DmaBufferPhysicalAddress.QuadPart + sc->DmaBufferSubmissionStartOffset) : 0, ib ? dw : 0,
                             sc->SubmissionFenceId);
        if (NT_SUCCESS(st)) { InterlockedIncrement(ib ? &a->ibSubmits : &a->fenceOnly); return STATUS_SUCCESS; }
        InterlockedIncrement(&a->ringBusy);   /* ring full: fall back to software completion (logged in the summary) */
    }
    KeInsertQueueDpc(&a->doneDpc, NULL, NULL);   /* "executes" instantly: completion reported from the DPC */
    return STATUS_SUCCESS;
}
static NTSTATUS APIENTRY PreemptCommand(IN_CONST_HANDLE h, IN_CONST_PDXGKARG_PREEMPTCOMMAND pc)
{
    ADAPTER *a = (ADAPTER *)h;
    InterlockedIncrement(&a->preempts);
    /* v0.9b: in ring mode the software DPC must not run: it reported "everything submitted is done" and hid v0.9's stall from dxgkrnl.
     * No hardware preemption: the request completes when the fence page reaches it (FenceDpc), else dxgkrnl's TDR handles it. */
    if (a->ring) return STATUS_SUCCESS;
    InterlockedExchange(&a->preemptFence, (LONG)pc->PreemptionFenceId);
    KeInsertQueueDpc(&a->doneDpc, NULL, NULL);
    return STATUS_SUCCESS;
}
/* v0.8c: MAP/UNMAP_APERTURE_SEGMENT program the gpucore aperture (leaf PTEs + TLB invalidate) at build time; no commands are emitted.
 * With Parameters\MapWriteTest = 1 the CP writes C0DE0000|page into the first dword of each newly mapped range (wddmtest reads it).
 * shortcut: FILL/TRANSFER/DISCARD are logged and skipped (no CPU or CP copy yet); fine while allocations live only in the aperture. */
static NTSTATUS APIENTRY BuildPagingBuffer(IN_CONST_HANDLE h, IN_PDXGKARG_BUILDPAGINGBUFFER pb)
{
    ADAPTER *a = (ADAPTER *)h; LONG n = InterlockedIncrement(&a->pagingOps); NTSTATUS st = STATUS_SUCCESS;
    if (pb->Operation == DXGK_OPERATION_MAP_APERTURE_SEGMENT) {
        SIZE_T i, pages = pb->MapApertureSegment.NumberOfPages, first = pb->MapApertureSegment.OffsetInPages;
        PPFN_NUMBER pfn = MmGetMdlPfnArray(pb->MapApertureSegment.pMdl) + pb->MapApertureSegment.MdlOffset; ULONG64 pa[32]; SIZE_T done = 0;
        if (pb->MapApertureSegment.SegmentId != 1) return STATUS_INVALID_PARAMETER;
        while (a->apOn && done < pages && NT_SUCCESS(st)) {
            SIZE_T c = pages - done > ARRAYSIZE(pa) ? ARRAYSIZE(pa) : pages - done;
            for (i = 0; i < c; i++) pa[i] = (ULONG64)pfn[done + i] << PAGE_SHIFT;
            st = GpuCoreApertureMap((ULONG)((first + done) * PAGE_SIZE), pa, (ULONG)c, FALSE);
            done += c;
        }
        if (n <= 40) Say("paging MAP_APERTURE alloc %p seg %u page %Iu x%Iu pfn0 %Ix -> %08lX%s", pb->MapApertureSegment.hAllocation,
                         pb->MapApertureSegment.SegmentId, first, pages, pages ? pfn[0] : 0, st, a->apOn ? "" : " (aperture off: log only)");
        if (a->apOn && NT_SUCCESS(st) && mapWriteTest) {
            NTSTATUS w = GpuCoreMemWrite((ULONG)(GPU_APERTURE_GVA + first * PAGE_SIZE), 0xC0DE0000u | (ULONG)(first & 0xFFFF));
            if (n <= 40) Say("  map write test: CP_MEM_WRITE C0DE%04x to %08x -> %08lX", (ULONG)(first & 0xFFFF), (ULONG)(GPU_APERTURE_GVA + first * PAGE_SIZE), w);
        }
        return st;
    }
    if (pb->Operation == DXGK_OPERATION_UNMAP_APERTURE_SEGMENT) {
        if (pb->UnmapApertureSegment.SegmentId != 1) return STATUS_INVALID_PARAMETER;
        if (a->apOn) st = GpuCoreApertureUnmap((ULONG)(pb->UnmapApertureSegment.OffsetInPages * PAGE_SIZE), (ULONG)pb->UnmapApertureSegment.NumberOfPages);
        if (n <= 40) Say("paging UNMAP_APERTURE seg %u page %Iu x%Iu -> %08lX", pb->UnmapApertureSegment.SegmentId,
                         pb->UnmapApertureSegment.OffsetInPages, pb->UnmapApertureSegment.NumberOfPages, st);
        return st;
    }
    if (pb->Operation == DXGK_OPERATION_FILL) {
        ULONGLONG addr = (ULONGLONG)pb->Fill.Destination.SegmentAddress.QuadPart;
        ULONGLONG off = addr >= VRAM_GPU_BASE ? addr - VRAM_GPU_BASE : addr;
        if (pb->Fill.Destination.SegmentId == 2 && a->vramVa && off + pb->Fill.FillSize <= VRAM_BYTES) {
            volatile ULONG *dst = (volatile ULONG *)(a->vramVa + off);
            SIZE_T cnt = pb->Fill.FillSize / 4, k;
            for (k = 0; k < cnt; k++) dst[k] = pb->Fill.FillPattern;
            __dsb(_ARM64_BARRIER_SY);
        }
        if (n <= 40) Say("paging FILL seg %u addr %I64x (off %I64x) len %Iu pat %08x", pb->Fill.Destination.SegmentId,
                         addr, off, pb->Fill.FillSize, pb->Fill.FillPattern);
        return STATUS_SUCCESS;
    }
    if (pb->Operation == DXGK_OPERATION_TRANSFER) {
        SIZE_T sz = pb->Transfer.TransferSize;
        PUCHAR srcPtr = NULL, dstPtr = NULL;
        if (pb->Transfer.Source.SegmentId == 0 && pb->Transfer.Source.pMdl) {
            PUCHAR b = (PUCHAR)MmGetSystemAddressForMdlSafe(pb->Transfer.Source.pMdl, NormalPagePriority);
            if (b) srcPtr = b + (SIZE_T)pb->Transfer.MdlOffset * PAGE_SIZE;
        } else if (pb->Transfer.Source.SegmentId == 2 && a->vramVa) {
            ULONGLONG addr = (ULONGLONG)pb->Transfer.Source.SegmentAddress.QuadPart;
            ULONGLONG off = addr >= VRAM_GPU_BASE ? addr - VRAM_GPU_BASE : addr;
            if (off + sz <= VRAM_BYTES) srcPtr = a->vramVa + off;
        }
        if (pb->Transfer.Destination.SegmentId == 0 && pb->Transfer.Destination.pMdl) {
            PUCHAR b = (PUCHAR)MmGetSystemAddressForMdlSafe(pb->Transfer.Destination.pMdl, NormalPagePriority);
            if (b) dstPtr = b + (SIZE_T)pb->Transfer.MdlOffset * PAGE_SIZE;
        } else if (pb->Transfer.Destination.SegmentId == 2 && a->vramVa) {
            ULONGLONG addr = (ULONGLONG)pb->Transfer.Destination.SegmentAddress.QuadPart;
            ULONGLONG off = addr >= VRAM_GPU_BASE ? addr - VRAM_GPU_BASE : addr;
            if (off + sz <= VRAM_BYTES) dstPtr = a->vramVa + off;
        }
        if (srcPtr && dstPtr && sz) {
            RtlCopyMemory(dstPtr, srcPtr, sz);
            __dsb(_ARM64_BARRIER_SY);
        } else if (sz && (!srcPtr || !dstPtr)) {
            Say("paging TRANSFER unmapped srcSeg=%u dstSeg=%u sz=%Iu", pb->Transfer.Source.SegmentId, pb->Transfer.Destination.SegmentId, sz);
        }
        if (n <= 40) Say("paging TRANSFER seg %u->%u sz %Iu", pb->Transfer.Source.SegmentId, pb->Transfer.Destination.SegmentId, sz);
        return STATUS_SUCCESS;
    }
    if (n <= 40) Say("paging op %d skipped", pb->Operation);
    return STATUS_SUCCESS;
}
static VOID RecoverGpu(ADAPTER *a, const char *why)
{
    NTSTATUS rst; ULONG rp = 0, wp = 0, rs = 0, hf = 0;
    if (a->apOn) GpuCoreRingState(&rp, &wp, &rs, &hf);
    Say("%s: sub %ld cmp %ld fpg %lu irqs %ld/%ld | rptr %lu/%lu rbbm %08lx fault %08lx | p %ld (%lu+%lu off %ld) seg %ld pa %08lx dw %08x %08x %08x %08x",
        why, a->lastSubmitted, a->lastCompleted, GpuCoreFenceRead(), a->irqCount, a->irqErrs, rp, wp, rs, hf,
        a->patches, (ULONG)a->lastPatchStart, (ULONG)a->lastPatchLen, a->lastPatchDmaOff, a->patchSeg, (ULONG)a->patchPa,
        a->dmaHead[0], a->dmaHead[1], a->dmaHead[2], a->dmaHead[3]);
    if (a->apOn) GpuCorePostMortem((ULONG)a->lastIbGva, (ULONG)a->patchPa);
    if (a->ring) {
        rst = GpuCoreRestart();
        Say("  GpuCoreRestart -> %08lX", rst);
        if (NT_SUCCESS(rst) && (LONG)(a->lastSubmitted - (LONG)GpuCoreFenceRead()) > 0)
            (void)GpuCoreMemWrite(GVA_FENCE_BASE, (ULONG)a->lastSubmitted);
    }
    a->lastCompleted = a->lastSubmitted;
}
static NTSTATUS APIENTRY ResetFromTimeout(IN_CONST_HANDLE h)
{
    RecoverGpu((ADAPTER *)h, "ResetFromTimeout (TDR)");
    return STATUS_SUCCESS;
}
static NTSTATUS APIENTRY RestartFromTimeout(IN_CONST_HANDLE h) { UNREFERENCED_PARAMETER(h); return STATUS_SUCCESS; }
/* v0.11: the msm ioctl channel (ruanmsm.h, msm.c). dxgkrnl hands over a kernel copy of the private data and copies it back. */
static NTSTATUS APIENTRY Escape(IN_CONST_HANDLE h, IN_CONST_PDXGKARG_ESCAPE e)
{
    ADAPTER *a = (ADAPTER *)h; struct ruanmsm_escape *m = (struct ruanmsm_escape *)e->pPrivateDriverData;
    if (!m || e->PrivateDriverDataSize < sizeof *m || m->magic != RUANMSM_ESC_MAGIC) return STATUS_INVALID_PARAMETER;
    return MsmEscape(e->hDevice ? ((DEVCTX *)e->hDevice)->m : NULL, a->started && a->apOn && a->ring, m);
}
static NTSTATUS APIENTRY CollectDbgInfo(IN_CONST_HANDLE h, IN_CONST_PDXGKARG_COLLECTDBGINFO ci)
{
    UNREFERENCED_PARAMETER(h);
    if (ci->BufferSize) ((char *)ci->pBuffer)[0] = 0;
    return STATUS_SUCCESS;
}
static NTSTATUS APIENTRY QueryCurrentFence(IN_CONST_HANDLE h, INOUT_PDXGKARG_QUERYCURRENTFENCE cf)
{
    ADAPTER *a = (ADAPTER *)h;
    cf->CurrentFence = a->ring ? GpuCoreFenceRead() : (UINT)a->lastCompleted;
    return STATUS_SUCCESS;
}
static NTSTATUS APIENTRY ControlInterrupt(IN_CONST_HANDLE h, IN_CONST_DXGK_INTERRUPT_TYPE t, IN_BOOLEAN en)
{
    ADAPTER *a = (ADAPTER *)h;
    if (a && a->dispOn && (t == DXGK_INTERRUPT_CRTC_VSYNC || t == DXGK_INTERRUPT_CRTC_VSYNC_WITH_MULTIPLANE_OVERLAY)) {
        DispControlVsync(&a->disp, en);
    }
    return STATUS_SUCCESS;
}
/* Binds the allocations CreateAllocation made to the device: hDeviceSpecificAllocation = our RALLOC (DxgkCbAcquireHandleData for WDDM 2.0+). */
static NTSTATUS APIENTRY OpenAllocation(IN_CONST_HANDLE hd, IN_CONST_PDXGKARG_OPENALLOCATION oa)
{
    ADAPTER *a = ((DEVCTX *)hd)->a; UINT i;
    for (i = 0; i < oa->NumAllocations; i++) {
        DXGKARGCB_GETHANDLEDATA gh; DXGKARG_RELEASE_HANDLE rh = NULL; RALLOC *ra;
        gh.hObject = oa->pOpenAllocation[i].hAllocation; gh.Type = DXGK_HANDLE_ALLOCATION; gh.Flags.Value = 0;
        ra = (RALLOC *)a->dx.DxgkCbAcquireHandleData(&gh, &rh);
        if (!ra || (ra->Magic != RUAN_ALLOC_MAGIC && ra->Magic != RUAN_ALLOC_VRAM_MAGIC && ra->Magic != RUAN_ALLOC_DISP_MAGIC)) {
            if (ra && rh) { DXGKARGCB_RELEASEHANDLEDATA rel = { rh, DXGK_HANDLE_ALLOCATION }; a->dx.DxgkCbReleaseHandleData(rel); }
            Say("OpenAllocation[%u]: handle %x has no RALLOC (magic %lx)", i, gh.hObject, ra ? ra->Magic : 0);
            return STATUS_INVALID_HANDLE;
        }
        oa->pOpenAllocation[i].hDeviceSpecificAllocation = ra;
        if (rh) { DXGKARGCB_RELEASEHANDLEDATA rel = { rh, DXGK_HANDLE_ALLOCATION }; a->dx.DxgkCbReleaseHandleData(rel); }
    }
    Say("OpenAllocation x%u (create %u)", oa->NumAllocations, oa->Flags.Create);
    return STATUS_SUCCESS;
}
static NTSTATUS APIENTRY CloseAllocation(IN_CONST_HANDLE hd, IN_CONST_PDXGKARG_CLOSEALLOCATION ca)
{
    UNREFERENCED_PARAMETER(hd); UNREFERENCED_PARAMETER(ca);
    return STATUS_SUCCESS;
}
/* WDDM 2.0+ calls VidMmReferenceDmaBuffer before Render(), so resident allocations already have SegmentId != 0 and
 * PhysicalAddress populated and dxgmms2 marks the DMA buffer pre-patched (skipping DdiPatch unless allocations move).
 * Pre-patch directly into pDmaBuffer here whenever SegmentId != 0, and always D-cache clean before SubmitCommand. */
static NTSTATUS APIENTRY Render(IN_CONST_HANDLE hc, INOUT_PDXGKARG_RENDER r)
{
    static LONG renders;
    ADAPTER *a = ((DEVCTX *)hc)->a;
    UINT i;
    if (r->CommandLength > r->DmaSize) return STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER;
    RtlCopyMemory(r->pDmaBuffer, r->pCommand, r->CommandLength);
    if (r->PatchLocationListInSize > r->PatchLocationListOutSize) return STATUS_INVALID_PARAMETER;
    RtlCopyMemory(r->pPatchLocationListOut, r->pPatchLocationListIn, r->PatchLocationListInSize * sizeof(D3DDDI_PATCHLOCATIONLIST));
    for (i = 0; i < r->PatchLocationListInSize; i++) {
        const D3DDDI_PATCHLOCATIONLIST *pl = &r->pPatchLocationListIn[i]; const DXGK_ALLOCATIONLIST *al;
        if (pl->AllocationIndex >= r->AllocationListSize || pl->PatchOffset + 4 > r->CommandLength) return STATUS_INVALID_PARAMETER;
        al = &r->pAllocationList[pl->AllocationIndex];
        if (al->SegmentId != 0) {
            *(ULONG *)((PUCHAR)r->pDmaBuffer + pl->PatchOffset) = (ULONG)(al->PhysicalAddress.QuadPart + pl->AllocationOffset);
            InterlockedIncrement(&a->patches);
            a->patchSeg = al->SegmentId;
            a->patchPa = (LONG)al->PhysicalAddress.LowPart;
        }
    }
    if (r->CommandLength) {
        ULONG cpy = r->CommandLength < sizeof a->dmaHead ? r->CommandLength : sizeof a->dmaHead;
        RtlZeroMemory(a->dmaHead, sizeof a->dmaHead);
        RtlCopyMemory(a->dmaHead, r->pDmaBuffer, cpy);
        DcacheClean(r->pDmaBuffer, r->CommandLength);
    }
    if (InterlockedIncrement(&renders) <= 20)
        Say("Render: %u bytes (first %08x), allocations %u, patch in %u, dma segment %u (al0 seg %u pa %I64x)", r->CommandLength,
            r->CommandLength >= 4 ? *(const ULONG *)r->pCommand : 0, r->AllocationListSize, r->PatchLocationListInSize, r->DmaBufferSegmentId,
            r->AllocationListSize ? r->pAllocationList[0].SegmentId : 0,
            r->AllocationListSize ? r->pAllocationList[0].PhysicalAddress.QuadPart : 0ull);
    r->pDmaBuffer = (PUCHAR)r->pDmaBuffer + r->CommandLength;
    r->pPatchLocationListOut += r->PatchLocationListInSize;
    return STATUS_SUCCESS;
}
static NTSTATUS APIENTRY Present(IN_CONST_HANDLE hc, INOUT_PDXGKARG_PRESENT p)
{
    static LONG presents;
    ADAPTER *a = ((DEVCTX *)hc)->a;
    RUAN_PRESENT_PRIV *pr;
    const DXGK_ALLOCATIONLIST *src = &p->pAllocationList[DXGK_PRESENT_SOURCE_INDEX];
    const DXGK_ALLOCATIONLIST *dst = &p->pAllocationList[DXGK_PRESENT_DESTINATION_INDEX];
    BOOLEAN directDone = FALSE;
    ULONG *cmd, i;
    if (p->Flags.Flip) {
        if (InterlockedIncrement(&presents) <= 20)
            Say("Present: Flip src %p", src->hDeviceSpecificAllocation);
        return STATUS_SUCCESS;
    }
    if (p->DmaSize < 12 || p->DmaBufferPrivateDataSize < sizeof *pr) return STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER;
    pr = (RUAN_PRESENT_PRIV *)p->pDmaBufferPrivateData;
    RtlZeroMemory(pr, sizeof *pr);
    pr->Magic = RUAN_PRESENT_MAGIC;
    pr->Op = RUAN_PRESENT_NOP;
    if ((p->Flags.Blt || p->Flags.ColorFill) && dst->hDeviceSpecificAllocation) {
        pr->Op = p->Flags.Blt ? RUAN_PRESENT_BLT : RUAN_PRESENT_FILL;
        pr->Src = (RALLOC *)src->hDeviceSpecificAllocation;
        pr->Dst = (RALLOC *)dst->hDeviceSpecificAllocation;
        pr->SrcRect = p->SrcRect;
        pr->DstRect = p->DstRect;
        pr->Color = p->Color;
        if (p->SubRectCnt > 0 && p->SubRectCnt <= RUAN_PRESENT_MAX_RECTS) {
            pr->NumRects = p->SubRectCnt;
            for (i = 0; i < p->SubRectCnt; i++) pr->Rects[i] = p->pDstSubRects[i];
        } else if (p->SubRectCnt > RUAN_PRESENT_MAX_RECTS) {
            RECT b = p->pDstSubRects[0];
            for (i = 1; i < p->SubRectCnt; i++) {
                if (p->pDstSubRects[i].left < b.left) b.left = p->pDstSubRects[i].left;
                if (p->pDstSubRects[i].top < b.top) b.top = p->pDstSubRects[i].top;
                if (p->pDstSubRects[i].right > b.right) b.right = p->pDstSubRects[i].right;
                if (p->pDstSubRects[i].bottom > b.bottom) b.bottom = p->pDstSubRects[i].bottom;
            }
            pr->NumRects = 1;
            pr->Rects[0] = b;
        }
        if (pr->Op == RUAN_PRESENT_BLT && !pr->Src) pr->Op = RUAN_PRESENT_NOP;
    }
    if (pr->Op != RUAN_PRESENT_NOP && dst->SegmentId == 2 && (pr->Op == RUAN_PRESENT_FILL || src->SegmentId == 2)) {
        directDone = ExecPresentList(a, p->pAllocationList, DXGK_PRESENT_MAX_INDEX + 1, pr);
        if (directDone) pr->Op = RUAN_PRESENT_NOP;
    }
    if (InterlockedIncrement(&presents) <= 20)
        Say("Present[%ld]: flags %x src %p(s%u:%I64x) dst %p(s%u:%I64x) rects %u direct=%d", presents, p->Flags.Value,
            src->hDeviceSpecificAllocation, src->SegmentId, src->PhysicalAddress.QuadPart,
            dst->hDeviceSpecificAllocation, dst->SegmentId, dst->PhysicalAddress.QuadPart,
            p->SubRectCnt, directDone);
    if (pr->Op != RUAN_PRESENT_NOP && p->pPatchLocationListOut) {
        D3DDDI_PATCHLOCATIONLIST *pl = p->pPatchLocationListOut;
        if (pr->Op == RUAN_PRESENT_BLT && p->PatchLocationListOutSize >= 2) {
            RtlZeroMemory(pl, 2 * sizeof *pl);
            pl[0].AllocationIndex = DXGK_PRESENT_SOURCE_INDEX;
            pl[0].SlotId = 1; pl[0].DriverId = 1; pl[0].PatchOffset = 4;
            pl[1].AllocationIndex = DXGK_PRESENT_DESTINATION_INDEX;
            pl[1].SlotId = 2; pl[1].DriverId = 2; pl[1].PatchOffset = 8;
            p->pPatchLocationListOut = pl + 2;
        } else if (pr->Op == RUAN_PRESENT_FILL && p->PatchLocationListOutSize >= 1) {
            RtlZeroMemory(pl, sizeof *pl);
            pl[0].AllocationIndex = DXGK_PRESENT_DESTINATION_INDEX;
            pl[0].SlotId = 2; pl[0].DriverId = 2; pl[0].PatchOffset = 4;
            p->pPatchLocationListOut = pl + 1;
        }
    }
    cmd = (ULONG *)p->pDmaBuffer;
    cmd[0] = cp_type7_packet(CP_NOP, 2);
    cmd[1] = 0x50524553u;
    cmd[2] = pr->Op;
    p->pDmaBuffer = (PUCHAR)p->pDmaBuffer + 12;
    p->pDmaBufferPrivateData = pr + 1;
    return STATUS_SUCCESS;
}
static NTSTATUS APIENTRY CreateContext(IN_CONST_HANDLE hd, INOUT_PDXGKARG_CREATECONTEXT cc)
{
    ULONG inCaps = cc->ContextInfo.Caps.Value;
    cc->hContext = hd;   /* = the device context (DEVCTX) */
    RtlZeroMemory(&cc->ContextInfo, sizeof cc->ContextInfo);
    cc->ContextInfo.DmaBufferSize = DMA_BYTES;
    cc->ContextInfo.DmaBufferPrivateDataSize = 4 * sizeof(RUAN_PRESENT_PRIV);
    cc->ContextInfo.DmaBufferSegmentSet = ((DEVCTX *)hd)->a->ring ? 1 : 0;   /* v0.9: DMA buffers in the aperture so the CP can fetch them */
    cc->ContextInfo.AllocationListSize = 16;
    cc->ContextInfo.PatchLocationListSize = 16;
    Say("CreateContext node %u (flags %x, inCaps %lx)", cc->NodeOrdinal, cc->Flags.Value, inCaps);
    return STATUS_SUCCESS;
}
static NTSTATUS APIENTRY DestroyContext(IN_CONST_HANDLE hc) { UNREFERENCED_PARAMETER(hc); Say("DestroyContext"); return STATUS_SUCCESS; }
static NTSTATUS APIENTRY QueryDependentEngineGroup(IN_CONST_HANDLE h, INOUT_DXGKARG_QUERYDEPENDENTENGINEGROUP g)
{
    UNREFERENCED_PARAMETER(h);
    g->DependentNodeOrdinalMask = 0;
    return STATUS_SUCCESS;
}
static NTSTATUS APIENTRY QueryEngineStatus(IN_CONST_HANDLE h, INOUT_PDXGKARG_QUERYENGINESTATUS es)
{
    UNREFERENCED_PARAMETER(h);
    es->EngineStatus.Responsive = 1;
    return STATUS_SUCCESS;
}
static NTSTATUS APIENTRY ResetEngine(IN_CONST_HANDLE h, INOUT_PDXGKARG_RESETENGINE re)
{
    ADAPTER *a = (ADAPTER *)h;
    RecoverGpu(a, "ResetEngine (TDR)");
    re->LastAbortedFenceId = (UINT)a->lastSubmitted;
    return STATUS_SUCCESS;
}
static NTSTATUS APIENTRY CancelCommand(IN_CONST_HANDLE h, IN_CONST_PDXGKARG_CANCELCOMMAND cc)
{
    UNREFERENCED_PARAMETER(h); UNREFERENCED_PARAMETER(cc);
    return STATUS_SUCCESS;
}
static NTSTATUS APIENTRY GetNodeMetadata(IN_CONST_HANDLE h, UINT node, OUT_PDXGKARG_GETNODEMETADATA md)
{
    UNREFERENCED_PARAMETER(h);
    Say("GetNodeMetadata node %u", node);
    RtlZeroMemory(md, sizeof *md);
    md->EngineType = DXGK_ENGINE_TYPE_3D;
    RtlStringCchCopyW(md->FriendlyName, ARRAYSIZE(md->FriendlyName), L"Adreno 710 3D");
    return STATUS_SUCCESS;
}
static NTSTATUS APIENTRY ControlInterrupt2(IN_CONST_HANDLE h, IN_CONST_DXGKARG_CONTROLINTERRUPT2 ci)
{
    ADAPTER *a = (ADAPTER *)h;
    if (a && a->dispOn && (ci.InterruptType == DXGK_INTERRUPT_CRTC_VSYNC ||
                           ci.InterruptType == DXGK_INTERRUPT_CRTC_VSYNC_WITH_MULTIPLANE_OVERLAY)) {
        DispControlVsync(&a->disp, ci.CrtcVsyncState == DXGK_VSYNC_ENABLE);
    }
    return STATUS_SUCCESS;
}
static NTSTATUS APIENTRY StopCapture(IN_CONST_HANDLE h, IN_CONST_PDXGKARG_STOPCAPTURE p)
{ UNREFERENCED_PARAMETER(h); UNREFERENCED_PARAMETER(p); return STATUS_SUCCESS; }
static NTSTATUS APIENTRY SetPalette(IN_CONST_HANDLE h, IN_CONST_PDXGKARG_SETPALETTE p)
{ UNREFERENCED_PARAMETER(h); UNREFERENCED_PARAMETER(p); return STATUS_NOT_SUPPORTED; }
static NTSTATUS APIENTRY SetPointerPosition(IN_CONST_HANDLE h, IN_CONST_PDXGKARG_SETPOINTERPOSITION p)
{ UNREFERENCED_PARAMETER(h); UNREFERENCED_PARAMETER(p); Say("SetPointerPosition"); return STATUS_NOT_SUPPORTED; }
static NTSTATUS APIENTRY SetPointerShape(IN_CONST_HANDLE h, IN_CONST_PDXGKARG_SETPOINTERSHAPE p)
{ UNREFERENCED_PARAMETER(h); UNREFERENCED_PARAMETER(p); Say("SetPointerShape"); return STATUS_NOT_SUPPORTED; }
static NTSTATUS APIENTRY StopDeviceAndReleasePostDisplayOwnership(PVOID h, D3DDDI_VIDEO_PRESENT_TARGET_ID tid, PDXGK_DISPLAY_INFORMATION di)
{
    NTSTATUS s = DispReleaseOwnership(&((ADAPTER *)h)->disp, tid, di);
    StopDevice(h);
    return s;
}
static NTSTATUS APIENTRY SystemDisplayEnable(PVOID h, D3DDDI_VIDEO_PRESENT_TARGET_ID tid, PDXGKARG_SYSTEM_DISPLAY_ENABLE_FLAGS fl, UINT *w, UINT *ht, D3DDDIFORMAT *fmt)
{ return DispSystemDisplayEnable(&((ADAPTER *)h)->disp, tid, fl, w, ht, fmt); }
static VOID APIENTRY SystemDisplayWrite(PVOID h, PVOID src, UINT w, UINT ht, UINT stride, UINT x, UINT y)
{ DispSystemDisplayWrite(&((ADAPTER *)h)->disp, src, w, ht, stride, x, y); }
static NTSTATUS APIENTRY IsSupportedVidPn(IN_CONST_HANDLE h, INOUT_PDXGKARG_ISSUPPORTEDVIDPN p)
{ return DispIsSupportedVidPn(&((ADAPTER *)h)->disp, p); }
static NTSTATUS APIENTRY RecommendFunctionalVidPn(IN_CONST_HANDLE h, IN_CONST_PDXGKARG_RECOMMENDFUNCTIONALVIDPN_CONST p)
{ return DispRecommendFunctionalVidPn(&((ADAPTER *)h)->disp, p); }
static NTSTATUS APIENTRY RecommendVidPnTopology(IN_CONST_HANDLE h, IN_CONST_PDXGKARG_RECOMMENDVIDPNTOPOLOGY_CONST p)
{ return DispRecommendVidPnTopology(&((ADAPTER *)h)->disp, p); }
static NTSTATUS APIENTRY RecommendMonitorModes(IN_CONST_HANDLE h, IN_CONST_PDXGKARG_RECOMMENDMONITORMODES_CONST p)
{ return DispRecommendMonitorModes(&((ADAPTER *)h)->disp, p); }
static NTSTATUS APIENTRY EnumVidPnCofuncModality(IN_CONST_HANDLE h, IN_CONST_PDXGKARG_ENUMVIDPNCOFUNCMODALITY_CONST p)
{ return DispEnumVidPnCofuncModality(&((ADAPTER *)h)->disp, p); }
static NTSTATUS APIENTRY SetVidPnSourceVisibility(IN_CONST_HANDLE h, IN_CONST_PDXGKARG_SETVIDPNSOURCEVISIBILITY p)
{ return DispSetVidPnSourceVisibility(&((ADAPTER *)h)->disp, p); }
static NTSTATUS APIENTRY CommitVidPn(IN_CONST_HANDLE h, IN_CONST_PDXGKARG_COMMITVIDPN_CONST p)
{ return DispCommitVidPn(&((ADAPTER *)h)->disp, p); }
static NTSTATUS APIENTRY UpdateActiveVidPnPresentPath(IN_CONST_HANDLE h, IN_CONST_PDXGKARG_UPDATEACTIVEVIDPNPRESENTPATH_CONST p)
{ return DispUpdateActiveVidPnPresentPath(&((ADAPTER *)h)->disp, p); }
static NTSTATUS APIENTRY QueryVidPnHWCapability(IN_CONST_HANDLE h, INOUT_PDXGKARG_QUERYVIDPNHWCAPABILITY p)
{ return DispQueryVidPnHWCapability(&((ADAPTER *)h)->disp, p); }
static NTSTATUS APIENTRY SetVidPnSourceAddress(IN_CONST_HANDLE h, IN_CONST_PDXGKARG_SETVIDPNSOURCEADDRESS p)
{ return DispSetVidPnSourceAddress(&((ADAPTER *)h)->disp, p); }
static NTSTATUS APIENTRY GetScanLine(IN_CONST_HANDLE h, INOUT_PDXGKARG_GETSCANLINE p)
{ return DispGetScanLine(&((ADAPTER *)h)->disp, p); }
static NTSTATUS APIENTRY CalibrateGpuClock(IN_CONST_HANDLE h, IN UINT32 node, IN UINT32 engine, OUT_PDXGKARG_CALIBRATEGPUCLOCK cal)
{
    UNREFERENCED_PARAMETER(h); UNREFERENCED_PARAMETER(node); UNREFERENCED_PARAMETER(engine);
    Say("CalibrateGpuClock");
    cal->GpuFrequency = 19200000;   /* the always-on 19.2 MHz counter the GPU timestamps use [I] */
    cal->GpuClockCounter = 0;
    cal->CpuClockCounter = (UINT64)KeQueryPerformanceCounter(NULL).QuadPart;
    return STATUS_SUCCESS;
}
static VOID APIENTRY SetStablePowerState(IN_CONST_HANDLE h, IN_CONST_PDXGKARG_SETSTABLEPOWERSTATE p)
{
    UNREFERENCED_PARAMETER(h);
    Say("SetStablePowerState enabled %u", p ? p->Enabled : 0);
}

/* ======================= entry ======================= */
DRIVER_INITIALIZE DriverEntry;
NTSTATUS DriverEntry(PDRIVER_OBJECT drv, PUNICODE_STRING path)
{
    DRIVER_INITIALIZATION_DATA d; OBJECT_ATTRIBUTES oa; UNICODE_STRING pn; WCHAR buf[300]; NTSTATUS s;
    RtlInitEmptyUnicodeString(&pn, buf, sizeof buf);
    if (NT_SUCCESS(RtlUnicodeStringCopy(&pn, path)) && NT_SUCCESS(RtlUnicodeStringCatString(&pn, L"\\Parameters"))) {
        InitializeObjectAttributes(&oa, &pn, OBJ_KERNEL_HANDLE | OBJ_CASE_INSENSITIVE, NULL, NULL);
        if (!NT_SUCCESS(ZwCreateKey(&pkey, KEY_READ | KEY_WRITE, &oa, 0, NULL, REG_OPTION_NON_VOLATILE, NULL))) pkey = NULL;
    }
    AddLogLoad();
    AddLog("DriverEntry " DRV_VERSION);
    RtlZeroMemory(&d, sizeof d);
    d.Version = DXGKDDI_INTERFACE_VERSION;
    d.DxgkDdiAddDevice = AddDevice;
    d.DxgkDdiStartDevice = StartDevice;
    d.DxgkDdiStopDevice = StopDevice;
    d.DxgkDdiRemoveDevice = RemoveDevice;
    d.DxgkDdiDispatchIoRequest = DispatchIoRequest;
    d.DxgkDdiInterruptRoutine = InterruptRoutine;
    d.DxgkDdiDpcRoutine = DpcRoutine;
    d.DxgkDdiQueryChildRelations = QueryChildRelations;
    d.DxgkDdiQueryChildStatus = QueryChildStatus;
    d.DxgkDdiQueryDeviceDescriptor = QueryDeviceDescriptor;
    d.DxgkDdiSetPowerState = SetPowerState;
    d.DxgkDdiNotifyAcpiEvent = NotifyAcpiEvent;
    d.DxgkDdiResetDevice = ResetDevice;
    d.DxgkDdiUnload = Unload;
    d.DxgkDdiQueryInterface = QueryInterface;
    d.DxgkDdiControlEtwLogging = ControlEtwLogging;
    d.DxgkDdiQueryAdapterInfo = QueryAdapterInfo;
    d.DxgkDdiCreateDevice = CreateDevice;
    d.DxgkDdiCreateAllocation = CreateAllocation;
    d.DxgkDdiDestroyAllocation = DestroyAllocation;
    d.DxgkDdiDescribeAllocation = DescribeAllocation;
    d.DxgkDdiGetStandardAllocationDriverData = GetStandardAllocationDriverData;
    d.DxgkDdiAcquireSwizzlingRange = AcquireSwizzlingRange;
    d.DxgkDdiReleaseSwizzlingRange = ReleaseSwizzlingRange;
    d.DxgkDdiPatch = Patch;
    d.DxgkDdiSubmitCommand = SubmitCommand;
    d.DxgkDdiPreemptCommand = PreemptCommand;
    d.DxgkDdiBuildPagingBuffer = BuildPagingBuffer;
    d.DxgkDdiResetFromTimeout = ResetFromTimeout;
    d.DxgkDdiRestartFromTimeout = RestartFromTimeout;
    d.DxgkDdiEscape = Escape;
    d.DxgkDdiCollectDbgInfo = CollectDbgInfo;
    d.DxgkDdiQueryCurrentFence = QueryCurrentFence;
    d.DxgkDdiControlInterrupt = ControlInterrupt;
    d.DxgkDdiDestroyDevice = DestroyDevice;
    d.DxgkDdiOpenAllocation = OpenAllocation;
    d.DxgkDdiCloseAllocation = CloseAllocation;
    d.DxgkDdiRender = Render;
    d.DxgkDdiPresent = Present;
    d.DxgkDdiCreateContext = CreateContext;
    d.DxgkDdiDestroyContext = DestroyContext;
    d.DxgkDdiQueryDependentEngineGroup = QueryDependentEngineGroup;
    d.DxgkDdiQueryEngineStatus = QueryEngineStatus;
    d.DxgkDdiResetEngine = ResetEngine;
    d.DxgkDdiCancelCommand = CancelCommand;
    d.DxgkDdiGetNodeMetadata = GetNodeMetadata;
    d.DxgkDdiControlInterrupt2 = ControlInterrupt2;
    d.DxgkDdiCalibrateGpuClock = CalibrateGpuClock;
    d.DxgkDdiSetStablePowerState = SetStablePowerState;
    d.DxgkDdiStopCapture = StopCapture;
    d.DxgkDdiSetPalette = SetPalette;
    d.DxgkDdiSetPointerPosition = SetPointerPosition;
    d.DxgkDdiSetPointerShape = SetPointerShape;
    d.DxgkDdiStopDeviceAndReleasePostDisplayOwnership = StopDeviceAndReleasePostDisplayOwnership;
    d.DxgkDdiSystemDisplayEnable = SystemDisplayEnable;
    d.DxgkDdiSystemDisplayWrite = SystemDisplayWrite;
    d.DxgkDdiIsSupportedVidPn = IsSupportedVidPn;
    d.DxgkDdiRecommendFunctionalVidPn = RecommendFunctionalVidPn;
    d.DxgkDdiRecommendVidPnTopology = RecommendVidPnTopology;
    d.DxgkDdiRecommendMonitorModes = RecommendMonitorModes;
    d.DxgkDdiEnumVidPnCofuncModality = EnumVidPnCofuncModality;
    d.DxgkDdiSetVidPnSourceVisibility = SetVidPnSourceVisibility;
    d.DxgkDdiCommitVidPn = CommitVidPn;
    d.DxgkDdiUpdateActiveVidPnPresentPath = UpdateActiveVidPnPresentPath;
    d.DxgkDdiQueryVidPnHWCapability = QueryVidPnHWCapability;
    d.DxgkDdiSetVidPnSourceAddress = SetVidPnSourceAddress;
    d.DxgkDdiGetScanLine = GetScanLine;
    MsmInit();
    s = DxgkInitialize(drv, path, &d);
    if (!NT_SUCCESS(s)) MsmUnload();
    Say("DriverEntry: ruanwddm " DRV_VERSION " DxgkInitialize %08lX (interface %x)", s, (ULONG)DXGKDDI_INTERFACE_VERSION);
    AddLog("DxgkInitialize -> %08lX", s);
    return s;
}
