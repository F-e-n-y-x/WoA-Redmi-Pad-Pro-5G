/*
 * msm.c - ruanwddm v0.11: the msm DRM ioctls over DxgkDdiEscape (ruanmsm.h), the kernel side Turnip's tu_knl_wddm.cc talks to.
 * SPDX-License-Identifier: MIT. Own code; protocol/struct layouts from ruanmsm.h (msm_drm.h MIT, topazgpu_escape.h MIT).
 *
 * Model (research/gpu-ruanwddm-plan.md v0.11):
 *  - BOs: MmAllocatePagesForMdlEx(MmWriteCombined) pages, GPU-mapped user-RW (RO for MSM_BO_GPU_READONLY) in the BO window = gpucore
 *    aperture offsets 64..768 MiB (GPU VA 0x54000000..0x80000000; VidMm only knows the first 64 MiB), user-mapped WC on MMAP.
 *  - One timeline: every GEM_SUBMIT gets fence = ++seq, written end-of-pipe to gpucore fence slot 1 (slot 0 = dxgkrnl's fences).
 *  - Ownership: a BO belongs to the D3D device (DxgkDdiCreateDevice) and its creating process; escapes from another process are refused.
 *  - Lifetime: user mappings are torn down in the owner's context (process-exit notify routine, or DestroyDevice with an attach);
 *    pages are freed only after the BO's last fence signalled, else they stay allocated and GPU-mapped (counted as leaked).
 * PASSIVE_LEVEL only (DxgkDdiEscape, CreateDevice, DestroyDevice, the process notify routine).
 */
#include <ntifs.h>   /* KeStackAttachProcess */
#include "ruanmsm.h"
#include "../ruangpu/gpucore.h"

VOID Say(const char *fmt, ...);   /* ruanwddm.c: flushed status line */

#define BO_WIN_OFF    (64u * 1024u * 1024u)   /* aperture offset of the BO window */
#define BO_WIN_PAGES  ((GPU_APERTURE_MAX - BO_WIN_OFF) / PAGE_SIZE)   /* 180224 = 704 MiB */
#define BO_MAX_BYTES  (256u * 1024u * 1024u)
#define MAX_HANDLES   4096u
#define MAX_SUBMIT_BOS 1024u
#define MSM_SLOT      1u
#define E_NOENT 2
#define E_IO    5
#define E_NOMEM 12
#define E_FAULT 14
#define E_BUSY  16
#define E_INVAL 22

typedef struct {
    PMDL mdl; ULONG first, pages; ULONG64 size;
    PVOID uva;          /* user mapping in the device's process, or NULL */
    ULONG lastFence;    /* last submission that listed this BO */
} BO;
typedef struct MSMDEV {
    LIST_ENTRY link; PEPROCESS proc; HANDLE pid; BOOLEAN procGone;
    ULONG queues, live;
    BO *bo[MAX_HANDLES];
} MSMDEV;

static ERESOURCE lock; static BOOLEAN inited, notifyOn;
static KEVENT fenceEvent;
static LIST_ENTRY devs;
static RTL_BITMAP win; static ULONG winBits[BO_WIN_PAGES / 32];
static ULONG seq;                     /* last msm fence issued (0 = none) */
static LONG leaked, cnt[16], fails, pmDone, refusedOnce, escOnce;   /* pmDone: one post-mortem per load */

VOID MsmSignalFence(VOID) { if (inited) KeSetEvent(&fenceEvent, IO_NO_INCREMENT, FALSE); }

static VOID Lk(VOID) { ExEnterCriticalRegionAndAcquireResourceExclusive(&lock); }
static VOID Ul(VOID) { ExReleaseResourceAndLeaveCriticalRegion(&lock); }
static BOOLEAN Signaled(ULONG f) { return !f || (LONG)(GpuCoreFenceSlot(MSM_SLOT) - f) >= 0; }   /* 0 = never submitted */
static BOOLEAN WaitFence(ULONG f, ULONG ms)   /* spin 2 ms, then IRQ-driven event wait (10 ms slice fallback) */
{
    ULONG64 end = KeQueryInterruptTime() + (ULONG64)ms * 10000u; ULONG spins = 0;
    while (!Signaled(f)) {
        ULONGLONG now = KeQueryInterruptTime();
        if (now >= end) return FALSE;
        if (spins < 200) { KeStallExecutionProcessor(10); spins++; continue; }
        KeClearEvent(&fenceEvent);
        __dsb(_ARM64_BARRIER_SY);
        if (Signaled(f)) return TRUE;
        {
            ULONGLONG rem = end - now;
            LARGE_INTEGER d;
            d.QuadPart = -(LONGLONG)(rem > 100000ull ? 100000ull : rem);
            (void)KeWaitForSingleObject(&fenceEvent, Executive, KernelMode, FALSE, &d);
        }
    }
    return TRUE;
}
static ULONG64 Iova(const BO *b) { return (ULONG64)GPU_APERTURE_GVA + BO_WIN_OFF + (ULONG64)b->first * PAGE_SIZE; }

static VOID BoUnmapUser(MSMDEV *d, BO *b)
{
    KAPC_STATE as;
    if (!b->uva) return;
    if (PsGetCurrentProcess() == d->proc) MmUnmapLockedPages(b->uva, b->mdl);
    else { KeStackAttachProcess(d->proc, &as); MmUnmapLockedPages(b->uva, b->mdl); KeUnstackDetachProcess(&as); }
    b->uva = NULL;
}
static VOID BoFree(MSMDEV *d, BO *b)
{
    BoUnmapUser(d, b);
    if (!WaitFence(b->lastFence, 2000)) {   /* shortcut: a busy BO keeps its pages and GPU mapping forever (leak) until a GPU reset exists */
        InterlockedIncrement(&leaked);
        Say("msm: BO iova %I64x busy (fence %lu, gpu at %lu): pages kept (leaked)", Iova(b), b->lastFence, GpuCoreFenceSlot(MSM_SLOT));
        ExFreePool(b); return;
    }
    (void)GpuCoreApertureUnmap(BO_WIN_OFF + b->first * PAGE_SIZE, b->pages);
    RtlClearBits(&win, b->first, b->pages);
    MmFreePagesFromMdl(b->mdl); ExFreePool(b->mdl); ExFreePool(b);
}

static VOID ProcNotify(HANDLE parent, HANDLE pid, BOOLEAN create)   /* runs in the exiting process (last thread), address space intact */
{
    PLIST_ENTRY e; ULONG i, n = 0;
    UNREFERENCED_PARAMETER(parent);
    if (create) return;
    Lk();
    for (e = devs.Flink; e != &devs; e = e->Flink) {
        MSMDEV *d = CONTAINING_RECORD(e, MSMDEV, link);
        if (d->pid != pid || d->procGone) continue;
        for (i = 0; i < MAX_HANDLES; i++) if (d->bo[i] && d->bo[i]->uva) { BoUnmapUser(d, d->bo[i]); n++; }
        d->procGone = TRUE;
    }
    Ul();
    if (n) Say("msm: process %p exited: %lu user mappings removed", pid, n);
}

VOID MsmInit(VOID)
{
    ExInitializeResourceLite(&lock);
    KeInitializeEvent(&fenceEvent, NotificationEvent, FALSE);
    InitializeListHead(&devs);
    RtlInitializeBitMap(&win, winBits, BO_WIN_PAGES);
    RtlClearAllBits(&win);
    inited = TRUE;
}
VOID MsmUnload(VOID)
{
    if (notifyOn) (void)PsSetCreateProcessNotifyRoutine(ProcNotify, TRUE);
    notifyOn = FALSE;
    if (inited) ExDeleteResourceLite(&lock);
    inited = FALSE;
}
MSMDEV *MsmDeviceCreate(VOID)
{
    MSMDEV *d = (MSMDEV *)ExAllocatePool2(POOL_FLAG_PAGED, sizeof *d, 'MSMR');   /* zeroed */
    if (!d) return NULL;
    d->proc = PsGetCurrentProcess(); ObReferenceObject(d->proc); d->pid = PsGetCurrentProcessId();
    Lk();
    NTSTATUS s = STATUS_SUCCESS;
    if (!notifyOn) {   /* the exit callback is what makes user mappings safe: without it MMAP is refused */
        s = PsSetCreateProcessNotifyRoutine(ProcNotify, FALSE);
        notifyOn = NT_SUCCESS(s);
        if (!notifyOn) InterlockedIncrement(&fails);
    }
    InsertTailList(&devs, &d->link);
    Ul();
    if (!NT_SUCCESS(s)) Say("msm: PsSetCreateProcessNotifyRoutine -> %08lX: MMAP will be refused", s);
    return d;
}
VOID MsmDeviceDestroy(MSMDEV *d)
{
    ULONG i, n = 0; ULONG w = 0, f = 0; BOOLEAN own;
    if (!d) return;
    own = PsGetCurrentProcess() == d->proc;
    Lk();
    for (i = 0; i < MAX_HANDLES; i++) if (d->bo[i]) { BoFree(d, d->bo[i]); d->bo[i] = NULL; n++; }
    RemoveEntryList(&d->link);
    Ul();
    GpuCoreRingStats(&w, &f);
    Say("msm: device of pid %p destroyed in %s context (process exited %u): %lu BOs freed, leaked total %ld | escapes ver %ld param %ld "
        "new %ld info %ld submit %ld wait %ld qnew %ld close %ld mmap %ld munmap %ld fails %ld | seq %lu gpu %lu | ring wraps %lu full %lu",
        d->pid, own ? "its own" : "another", d->procGone, n, leaked, cnt[13], cnt[0], cnt[2], cnt[3], cnt[6], cnt[7], cnt[10], cnt[12],
        cnt[14], cnt[15], fails, seq, GpuCoreFenceSlot(MSM_SLOT), w, f);
    ObDereferenceObject(d->proc);
    ExFreePool(d);
}

static int Param(struct drm_msm_param *p)
{
    ULONG w, f; ULONG64 t;
    if (p->pipe != MSM_PIPE_3D0) return -E_INVAL;
    switch (p->param) {
    case MSM_PARAM_GPU_ID: p->value = 0; return 0;            /* chip-id-only part (Mesa FD710 entry, as Linux a7xx) */
    case MSM_PARAM_CHIP_ID: p->value = 0x07010000; return 0;   /* KGSL gen7_3_0 */
    case MSM_PARAM_GMEM_SIZE: p->value = 512u * 1024u; return 0;
    case MSM_PARAM_GMEM_BASE: p->value = 0; return 0;           /* a7xx: 0 (gpu-prior-art.md 1(d)9; ruan uche_gmem_alignment 0) */
    case MSM_PARAM_NR_RINGS: p->value = 1; return 0;
    case MSM_PARAM_PP_PGTABLE: case MSM_PARAM_FAULTS: p->value = 0; return 0;
    case MSM_PARAM_TIMESTAMP: __asm__ volatile("isb; mrs %0, cntvct_el0" : "=r"(t)); p->value = t; return 0;   /* 19.2 MHz, the GPU's always-on clock [I] */
    case RUANMSM_PARAM_RING: GpuCoreRingStats(&w, &f); p->value = ((ULONG64)w << 32) | f; return 0;
    case RUANMSM_PARAM_FENCE: p->value = ((ULONG64)GpuCoreFenceSlot(MSM_SLOT) << 32) | seq; return 0;
    }
    return -E_INVAL;
}

static int GemNew(MSMDEV *d, struct drm_msm_gem_new *r)
{
    PHYSICAL_ADDRESS lo, hi, sk; BO *b; ULONG h, i, done = 0; ULONG64 pa[32]; NTSTATUS st = STATUS_SUCCESS; PPFN_NUMBER pfn;
    ULONG64 size = (r->size + PAGE_SIZE - 1) & ~(ULONG64)(PAGE_SIZE - 1);
    if (!r->size || size > BO_MAX_BYTES) return -E_INVAL;
    for (h = 0; h < MAX_HANDLES && d->bo[h]; h++) ;
    if (h == MAX_HANDLES) return -E_NOMEM;
    b = (BO *)ExAllocatePool2(POOL_FLAG_PAGED, sizeof *b, 'MSMB');
    if (!b) return -E_NOMEM;
    lo.QuadPart = 0; hi.QuadPart = (1ll << 40) - 1; sk.QuadPart = 0;
    b->mdl = MmAllocatePagesForMdlEx(lo, hi, sk, (SIZE_T)size, MmWriteCombined, MM_ALLOCATE_FULLY_REQUIRED);   /* zeroed pages */
    if (!b->mdl) { ExFreePool(b); return -E_NOMEM; }
    if (MmGetMdlByteCount(b->mdl) != size) { MmFreePagesFromMdl(b->mdl); ExFreePool(b->mdl); ExFreePool(b); return -E_NOMEM; }
    b->size = size; b->pages = (ULONG)(size / PAGE_SIZE);
    b->first = RtlFindClearBitsAndSet(&win, b->pages, 0);
    if (b->first == 0xFFFFFFFFu) { MmFreePagesFromMdl(b->mdl); ExFreePool(b->mdl); ExFreePool(b); return -E_NOMEM; }
    pfn = MmGetMdlPfnArray(b->mdl);
    while (done < b->pages && NT_SUCCESS(st)) {
        ULONG c = b->pages - done > ARRAYSIZE(pa) ? ARRAYSIZE(pa) : b->pages - done;
        for (i = 0; i < c; i++) pa[i] = (ULONG64)pfn[done + i] << PAGE_SHIFT;
        st = GpuCoreApertureMap(BO_WIN_OFF + (b->first + done) * PAGE_SIZE, pa, c, (r->flags & MSM_BO_GPU_READONLY) != 0);
        done += c;
    }
    if (!NT_SUCCESS(st)) {
        (void)GpuCoreApertureUnmap(BO_WIN_OFF + b->first * PAGE_SIZE, b->pages);
        RtlClearBits(&win, b->first, b->pages);
        MmFreePagesFromMdl(b->mdl); ExFreePool(b->mdl); ExFreePool(b);
        Say("msm: GEM_NEW map %08lX", st);
        return -E_IO;
    }
    d->bo[h] = b; d->live++;
    r->handle = h + 1;
    return 0;
}
static BO *Get(MSMDEV *d, ULONG handle) { return handle && handle <= MAX_HANDLES ? d->bo[handle - 1] : NULL; }

static int GemSubmit(MSMDEV *d, struct drm_msm_gem_submit *r)
{
    struct drm_msm_gem_submit_bo *ub = NULL; struct drm_msm_gem_submit_cmd uc[GPU_SUBMIT_MAX_IBS]; BO **bl = NULL;
    ULONG64 ib[GPU_SUBMIT_MAX_IBS]; ULONG dw[GPU_SUBMIT_MAX_IBS], n = 0, i, tries; int ret = 0; NTSTATUS st; ULONG fence;
    if ((r->flags & MSM_PIPE_ID_MASK) != MSM_PIPE_3D0 ||
        (r->flags & (MSM_SUBMIT_FENCE_FD_IN | MSM_SUBMIT_FENCE_FD_OUT | MSM_SUBMIT_SUDO | MSM_SUBMIT_SYNCOBJ_IN | MSM_SUBMIT_SYNCOBJ_OUT)))
        return -E_INVAL;
    if (r->nr_bos > MAX_SUBMIT_BOS || r->nr_cmds > GPU_SUBMIT_MAX_IBS || r->queueid > d->queues) return -E_INVAL;
    if (r->nr_bos) {
        ub = (struct drm_msm_gem_submit_bo *)ExAllocatePool2(POOL_FLAG_PAGED, r->nr_bos * sizeof *ub, 'MSMS');
        bl = (BO **)ExAllocatePool2(POOL_FLAG_PAGED, r->nr_bos * sizeof *bl, 'MSMS');
        if (!ub || !bl) { ret = -E_NOMEM; goto out; }
    }
    __try {   /* trust boundary: bos/cmds are raw user pointers inside the (dxgkrnl-copied) escape data */
        if (r->nr_bos) { ProbeForRead((PVOID)(ULONG_PTR)r->bos, r->nr_bos * sizeof *ub, 8); RtlCopyMemory(ub, (PVOID)(ULONG_PTR)r->bos, r->nr_bos * sizeof *ub); }
        if (r->nr_cmds) { ProbeForRead((PVOID)(ULONG_PTR)r->cmds, r->nr_cmds * sizeof *uc, 8); RtlCopyMemory(uc, (PVOID)(ULONG_PTR)r->cmds, r->nr_cmds * sizeof *uc); }
    } __except (EXCEPTION_EXECUTE_HANDLER) { ret = -E_FAULT; goto out; }
    for (i = 0; i < r->nr_bos; i++) if (!(bl[i] = Get(d, ub[i].handle))) { ret = -E_NOENT; goto out; }
    for (i = 0; i < r->nr_cmds; i++) {
        const struct drm_msm_gem_submit_cmd *c = &uc[i]; const BO *b;
        if (c->type == MSM_SUBMIT_CMD_IB_TARGET_BUF) continue;   /* reached through another IB only */
        if ((c->type != MSM_SUBMIT_CMD_BUF && c->type != MSM_SUBMIT_CMD_CTX_RESTORE_BUF) || c->nr_relocs || c->submit_idx >= r->nr_bos ||
            !c->size || (c->size & 3) || (c->submit_offset & 3)) { ret = -E_INVAL; goto out; }
        b = bl[c->submit_idx];
        if ((ULONG64)c->submit_offset + c->size > b->size) { ret = -E_INVAL; goto out; }
        ib[n] = Iova(b) + c->submit_offset; dw[n] = c->size / 4; n++;
    }
    fence = seq + 1;
    for (tries = 0; ; tries++) {   /* ring full: wait for the newest msm fence (frees our share of the ring) + 1 ms, ~2 s at most */
        LARGE_INTEGER t;
        st = GpuCoreSubmitIbs(ib, dw, n, MSM_SLOT, fence);
        if (st != STATUS_DEVICE_BUSY || tries == 20) break;
        (void)WaitFence(seq, 100);
        t.QuadPart = -10000; (void)KeDelayExecutionThread(KernelMode, FALSE, &t);
    }
    if (!NT_SUCCESS(st)) {
        if (st == STATUS_DEVICE_BUSY && !InterlockedExchange(&pmDone, 1)) {
            Say("msm: ring still full after ~2 s (seq %lu, gpu %lu): post-mortem", seq, GpuCoreFenceSlot(MSM_SLOT)); GpuCorePostMortem(0, 0);
        }
        ret = st == STATUS_DEVICE_BUSY ? -E_BUSY : -E_INVAL; goto out;
    }
    seq = fence;
    for (i = 0; i < r->nr_bos; i++) bl[i]->lastFence = fence;
    r->fence = fence;
out:
    if (ub) ExFreePool(ub);
    if (bl) ExFreePool(bl);
    return ret;
}

static int Mmap(MSMDEV *d, struct ruanmsm_mmap *m)
{
    BO *b = Get(d, (ULONG)(m->offset >> 32)); PVOID va = NULL;
    if (!b || (ULONG)m->offset || m->size > b->size || !notifyOn) return -E_INVAL;
    if (!b->uva) {
        __try { va = MmMapLockedPagesSpecifyCache(b->mdl, UserMode, MmWriteCombined, NULL, FALSE, NormalPagePriority | MdlMappingNoExecute); }
        __except (EXCEPTION_EXECUTE_HANDLER) { va = NULL; }
        if (!va) return -E_NOMEM;
        b->uva = va;
    }
    m->addr = (ULONG64)(ULONG_PTR)b->uva;
    return 0;
}
static int Munmap(MSMDEV *d, struct ruanmsm_mmap *m)
{
    ULONG i;
    if (!m->addr) return -E_INVAL;
    for (i = 0; i < MAX_HANDLES; i++)
        if (d->bo[i] && (ULONG64)(ULONG_PTR)d->bo[i]->uva == m->addr) { BoUnmapUser(d, d->bo[i]); return 0; }
    return -E_INVAL;   /* never unmap an address this device did not map */
}

#define NEED(T) do { if (e->size < sizeof(T)) { ret = -E_INVAL; goto done; } } while (0)
/* e: kernel copy of the client's escape (dxgkrnl copies it in and out). gpu: aperture + ring usable. Always STATUS_SUCCESS:
 * the result is e->ret (the client reads -errno from there). */
NTSTATUS MsmEscape(MSMDEV *d, BOOLEAN gpu, struct ruanmsm_escape *e)
{
    int ret = 0; ULONG nr = e->nr, k; BOOLEAN locked = FALSE; PVOID p = e->data;
    k = nr >= DRM_COMMAND_BASE && nr < DRM_COMMAND_BASE + 13 ? nr - DRM_COMMAND_BASE : nr == RUANMSM_NR_GEM_CLOSE ? 12 :
        nr == RUANMSM_NR_VERSION ? 13 : nr == RUANMSM_NR_MMAP ? 14 : nr == RUANMSM_NR_MUNMAP ? 15 : 11;
    InterlockedIncrement(&cnt[k]);
    if (e->size > RUANMSM_ESC_MAX_DATA) { ret = -E_INVAL; goto done; }
    if (nr == RUANMSM_NR_VERSION) {
        struct ruanmsm_version *v = (struct ruanmsm_version *)p; NEED(*v);
        RtlZeroMemory(v, sizeof *v); v->major = 1; v->minor = 9; v->patch = 0;   /* msm 1.9 (submitqueues) */
        v->name[0] = 'm'; v->name[1] = 's'; v->name[2] = 'm';
        goto done;
    }
    if (nr == DRM_COMMAND_BASE + DRM_MSM_GET_PARAM) { NEED(struct drm_msm_param); ret = Param((struct drm_msm_param *)p); goto done; }
    /* everything else needs a device of this process and a live GPU */
    if (!InterlockedExchange(&escOnce, 1)) Say("msm: first device escape nr %lx in pid %p (device pid %p)", nr, PsGetCurrentProcessId(), d ? d->pid : NULL);
    if (!d || !gpu || d->procGone || PsGetCurrentProcess() != d->proc) {
        if (!InterlockedExchange(&refusedOnce, 1))
            Say("msm: escape nr %lx refused: device %p gpu %u process exited %u caller pid %p device pid %p", nr, d, gpu,
                d ? d->procGone : 0, PsGetCurrentProcessId(), d ? d->pid : NULL);
        ret = -E_INVAL; goto done;
    }
    if (nr == DRM_COMMAND_BASE + DRM_MSM_WAIT_FENCE) {   /* no lock while waiting */
        struct drm_msm_wait_fence *w = (struct drm_msm_wait_fence *)p; LONG64 ms; NEED(*w);
        if ((LONG)(w->fence - seq) > 0) { ret = -E_INVAL; goto done; }   /* never issued */
        ms = w->timeout.tv_sec * 1000 + w->timeout.tv_nsec / 1000000;
        if (ms < 0) ms = 0;
        if (ms > 10000) ms = 10000;
        ret = WaitFence(w->fence, (ULONG)ms) ? 0 : -E_BUSY;   /* tu_knl_wddm.cc: -EBUSY -> VK_TIMEOUT (UCRT ETIMEDOUT is 138, not 110) */
        if (ret && ms >= 1000 && !InterlockedExchange(&pmDone, 1)) {   /* first real timeout: was it the CP or the end-of-pipe write? */
            Say("msm: WAIT_FENCE %lu timed out after %I64d ms (gpu %lu, issued %lu): post-mortem", w->fence, ms, GpuCoreFenceSlot(MSM_SLOT), seq);
            GpuCorePostMortem(0, 0);
        }
        goto done;
    }
    Lk(); locked = TRUE;
    switch (nr) {
    case DRM_COMMAND_BASE + DRM_MSM_GEM_NEW: NEED(struct drm_msm_gem_new); ret = GemNew(d, (struct drm_msm_gem_new *)p); break;
    case DRM_COMMAND_BASE + DRM_MSM_GEM_INFO: {
        struct drm_msm_gem_info *in = (struct drm_msm_gem_info *)p; BO *b; NEED(*in);
        if (!(b = Get(d, in->handle))) { ret = -E_NOENT; break; }
        if (in->info == MSM_INFO_GET_IOVA) in->value = Iova(b);
        else if (in->info == MSM_INFO_GET_OFFSET) in->value = (ULONG64)in->handle << 32;
        else if (in->info != MSM_INFO_SET_NAME) ret = -E_INVAL;
        break; }
    case DRM_COMMAND_BASE + DRM_MSM_GEM_SUBMIT: NEED(struct drm_msm_gem_submit); ret = GemSubmit(d, (struct drm_msm_gem_submit *)p); break;
    case DRM_COMMAND_BASE + DRM_MSM_SUBMITQUEUE_NEW: {
        struct drm_msm_submitqueue *q = (struct drm_msm_submitqueue *)p; NEED(*q);
        q->id = ++d->queues;   /* one ring, one timeline: queues are ids only */
        break; }
    case DRM_COMMAND_BASE + DRM_MSM_SUBMITQUEUE_CLOSE: break;
    case RUANMSM_NR_GEM_CLOSE: {
        struct drm_gem_close *c = (struct drm_gem_close *)p; BO *b; NEED(*c);
        if (!(b = Get(d, c->handle))) { ret = -E_NOENT; break; }
        d->bo[c->handle - 1] = NULL; d->live--;
        BoFree(d, b);
        break; }
    case RUANMSM_NR_MMAP: NEED(struct ruanmsm_mmap); ret = Mmap(d, (struct ruanmsm_mmap *)p); break;
    case RUANMSM_NR_MUNMAP: NEED(struct ruanmsm_mmap); ret = Munmap(d, (struct ruanmsm_mmap *)p); break;
    default: ret = -E_INVAL;
    }
done:
    if (locked) Ul();
    e->ret = ret;
    if (ret && InterlockedIncrement(&fails) <= 40) Say("msm: escape nr %lx -> %d", nr, ret);
    else if (!ret && cnt[k] <= 3) Say("msm: escape nr %lx ok (#%ld)", nr, cnt[k]);
    return STATUS_SUCCESS;
}
