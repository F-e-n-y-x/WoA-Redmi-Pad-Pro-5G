/*
 * wddmtest.c - user-mode D3DKMT client for ruanwddm (no UMD needed). SPDX-License-Identifier: MIT. CRT-free (gdi32/kernel32/user32).
 * Finds the adapter whose DXGKQAITYPE_UMDRIVERPRIVATE dword 0 is RUAN_UMD_MAGIC, creates a device, a context and one 64 KiB allocation
 * (RUAN_ALLOC_PRIV), submits one DMA buffer = CP_MEM_WRITE 600D600D whose address dword is a patch location on the allocation (the KMD
 * writes the allocation's aperture GPU VA there), then D3DKMTLock (waits until the submission retired) and prints dword 0 of the allocation.
 * v0.9 (ruanwddm RingSubmit 1): the CP executes the DMA buffer as an IB, so dword 0 = 600D600D proves the whole WDDM path on the GPU.
 * (v0.8c MapWriteTest: C0DE<page> written by the KMD at map time.) Exit: 0 = 600D600D, 1 = calls ok without it, 2+ = a call failed.
 */
#include <windows.h>
typedef LONG NTSTATUS;
#include <d3dkmthk.h>
#include "../ruanwddm_priv.h"

static void out(const char *fmt, ...)
{
    char b[512]; DWORD w; va_list ap; int n;
    va_start(ap, fmt); n = wvsprintfA(b, fmt, ap); va_end(ap);
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), b, (DWORD)n, &w, NULL); WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), "\r\n", 2, &w, NULL);
}
#define CHK(call, what, code) do { NTSTATUS s_ = (call); out("%s -> %08lx", what, (unsigned long)s_); if (s_ < 0) return code; } while (0)

static int str_eq(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return *a == 0 && *b == 0;
}

static int run(int loop_sec, int use_vram)
{
    D3DKMT_ADAPTERINFO ai[16]; D3DKMT_ENUMADAPTERS2 en; D3DKMT_HANDLE hA = 0; ULONG i;
    D3DKMT_CREATEDEVICE cd; D3DKMT_CREATEPAGINGQUEUE pq; D3DDDI_DESTROYPAGINGQUEUE dpq;
    D3DKMT_CREATECONTEXT cc; D3DKMT_CREATEALLOCATION ca; D3DDDI_ALLOCATIONINFO al; RUAN_ALLOC_PRIV pv;
    D3DDDI_MAKERESIDENT mr; D3DKMT_RENDER rd; D3DKMT_LOCK lk; D3DKMT_UNLOCK ul;
    D3DKMT_DESTROYALLOCATION da; D3DKMT_DESTROYCONTEXT dc; D3DKMT_DESTROYDEVICE dd;
    D3DKMT_DRIVERVERSION dv = 0; UINT *cmd; ULONG v; int rc;
    ZeroMemory(&en, sizeof en); en.NumAdapters = 16; en.pAdapters = ai;
    CHK(D3DKMTEnumAdapters2(&en), "D3DKMTEnumAdapters2", 2);
    for (i = 0; i < en.NumAdapters; i++) {
        D3DKMT_QUERYADAPTERINFO q; ULONG priv[16];
        ZeroMemory(&q, sizeof q); ZeroMemory(priv, sizeof priv);
        q.hAdapter = ai[i].hAdapter; q.Type = KMTQAITYPE_UMDRIVERPRIVATE; q.pPrivateDriverData = priv; q.PrivateDriverDataSize = sizeof priv;
        {   /* v0.8c printed priv[0] evaluated before the call in the same argument list (unspecified order): call first */
            NTSTATUS qs = D3DKMTQueryAdapterInfo(&q);
            out("adapter %lu: luid %08lx:%08lx sources %lu umd-private -> %08lx dword0 %08lx", i, (unsigned long)ai[i].AdapterLuid.HighPart,
                (unsigned long)ai[i].AdapterLuid.LowPart, (unsigned long)ai[i].NumOfSources, (unsigned long)qs, (unsigned long)priv[0]);
        }
        if (priv[0] == RUAN_UMD_MAGIC && !hA) hA = ai[i].hAdapter;
    }
    if (!hA) { out("no ruanwddm adapter (UMDRIVERPRIVATE magic) found"); return 3; }
    {
        D3DKMT_QUERYADAPTERINFO q;
        ZeroMemory(&q, sizeof q);
        q.hAdapter = hA; q.Type = KMTQAITYPE_DRIVERVERSION; q.pPrivateDriverData = &dv; q.PrivateDriverDataSize = sizeof dv;
        CHK(D3DKMTQueryAdapterInfo(&q), "KMTQAITYPE_DRIVERVERSION", 3);
        out("driver version %u (WDDM 2.0 = 2000)", (unsigned)dv);
    }
    ZeroMemory(&cd, sizeof cd); cd.hAdapter = hA;
    CHK(D3DKMTCreateDevice(&cd), "D3DKMTCreateDevice", 4);
    ZeroMemory(&pq, sizeof pq); pq.hDevice = cd.hDevice; pq.Priority = D3DDDI_PAGINGQUEUE_PRIORITY_NORMAL;
    CHK(D3DKMTCreatePagingQueue(&pq), "D3DKMTCreatePagingQueue", 5);
    ZeroMemory(&cc, sizeof cc); cc.hDevice = cd.hDevice; cc.NodeOrdinal = 0; cc.ClientHint = D3DKMT_CLIENTHINT_UNKNOWN;
    CHK(D3DKMTCreateContext(&cc), "D3DKMTCreateContext", 5);
    out("context: command buffer %p size %u, allocation list %u, patch list %u", cc.pCommandBuffer, cc.CommandBufferSize, cc.AllocationListSize,
        cc.PatchLocationListSize);
    pv.Magic = use_vram ? RUAN_ALLOC_VRAM_MAGIC : RUAN_ALLOC_MAGIC;
    pv.Size = use_vram ? (64u * 1024u * 1024u) : (64u * 1024u);
    ZeroMemory(&al, sizeof al); al.pPrivateDriverData = &pv; al.PrivateDriverDataSize = sizeof pv;
    ZeroMemory(&ca, sizeof ca); ca.hDevice = cd.hDevice; ca.NumAllocations = 1; ca.pAllocationInfo = &al;
    CHK(D3DKMTCreateAllocation(&ca), "D3DKMTCreateAllocation", 6);
    out("allocation handle %08lx", (unsigned long)al.hAllocation);
    ZeroMemory(&mr, sizeof mr); mr.hPagingQueue = pq.hPagingQueue; mr.NumAllocations = 1; mr.AllocationList = &al.hAllocation;
    CHK(D3DKMTMakeResident(&mr), "D3DKMTMakeResident", 6);
    out("MakeResident: paging fence %I64u (current %I64u)", (unsigned long long)mr.PagingFenceValue,
        pq.FenceValueCPUVirtualAddress ? (unsigned long long)*(volatile UINT64 *)pq.FenceValueCPUVirtualAddress : 0ull);
    if (!pq.FenceValueCPUVirtualAddress || *(volatile UINT64 *)pq.FenceValueCPUVirtualAddress < mr.PagingFenceValue) {
        D3DKMT_WAITFORSYNCHRONIZATIONOBJECTFROMCPU wf;
        ZeroMemory(&wf, sizeof wf);
        wf.hDevice = cd.hDevice; wf.ObjectCount = 1; wf.ObjectHandleArray = &pq.hSyncObject; wf.FenceValueArray = &mr.PagingFenceValue;
        CHK(D3DKMTWaitForSynchronizationObjectFromCpu(&wf), "D3DKMTWaitForSynchronizationObjectFromCpu", 7);
    }
    if (!cc.pCommandBuffer || cc.CommandBufferSize < 16 || !cc.pAllocationList || cc.AllocationListSize < 1 || !cc.pPatchLocationList ||
        cc.PatchLocationListSize < 1) { out("context buffers too small"); return 7; }
    cmd = (UINT *)cc.pCommandBuffer;
    cmd[0] = 0x703d8003u;   /* type-7 CP_MEM_WRITE (0x3d), 3 dwords = cp_type7_packet(0x3d, 3) incl. both parity bits */
    cmd[1] = 0;             /* address low: patched by the KMD with the allocation's aperture GPU VA */
    cmd[2] = 0;             /* address high (the aperture is below 4 GiB) */
    cmd[3] = 0x600D600Du;
    ZeroMemory(cc.pAllocationList, sizeof(D3DDDI_ALLOCATIONLIST));
    cc.pAllocationList[0].hAllocation = al.hAllocation; cc.pAllocationList[0].WriteOperation = 1;
    ZeroMemory(cc.pPatchLocationList, sizeof(D3DDDI_PATCHLOCATIONLIST));
    cc.pPatchLocationList[0].AllocationIndex = 0; cc.pPatchLocationList[0].AllocationOffset = 0; cc.pPatchLocationList[0].PatchOffset = 4;
    ZeroMemory(&rd, sizeof rd); rd.hContext = cc.hContext; rd.CommandOffset = 0; rd.CommandLength = 16; rd.AllocationCount = 1; rd.PatchLocationCount = 1;
    rd.NewCommandBufferSize = cc.CommandBufferSize; rd.NewAllocationListSize = cc.AllocationListSize; rd.NewPatchLocationListSize = cc.PatchLocationListSize;
    CHK(D3DKMTRender(&rd), "D3DKMTRender", 8);
    ZeroMemory(&lk, sizeof lk); lk.hDevice = cd.hDevice; lk.hAllocation = al.hAllocation;   /* waits until the submission retired */
    CHK(D3DKMTLock(&lk), "D3DKMTLock", 9);
    v = lk.pData ? *(volatile ULONG *)lk.pData : 0;
    out("allocation dword0 = %08lx (600D600D = the CP executed our DMA buffer; C0DExxxx = the KMD's map-time write)", (unsigned long)v);
    rc = v == 0x600D600Du ? 0 : 1;
    ZeroMemory(&ul, sizeof ul); ul.hDevice = cd.hDevice; ul.NumAllocations = 1; ul.phAllocations = &al.hAllocation;
    CHK(D3DKMTUnlock(&ul), "D3DKMTUnlock", 10);
    if (rc == 0 && loop_sec > 0) {
        ULONGLONG t0 = GetTickCount64(), end = t0 + (ULONGLONG)loop_sec * 1000ull; ULONG iters = 0;
        out("render loop for %d s (TM-C)...", loop_sec);
        while (GetTickCount64() < end) {
            cmd = (UINT *)rd.pNewCommandBuffer;
            if (!cmd || rd.NewCommandBufferSize < 16 || !rd.pNewAllocationList || !rd.pNewPatchLocationList) break;
            cmd[0] = 0x703d8003u; cmd[1] = 0; cmd[2] = 0; cmd[3] = 0x600D600Du;
            ZeroMemory(rd.pNewAllocationList, sizeof(D3DDDI_ALLOCATIONLIST));
            rd.pNewAllocationList[0].hAllocation = al.hAllocation; rd.pNewAllocationList[0].WriteOperation = 1;
            ZeroMemory(rd.pNewPatchLocationList, sizeof(D3DDDI_PATCHLOCATIONLIST));
            rd.pNewPatchLocationList[0].AllocationIndex = 0; rd.pNewPatchLocationList[0].PatchOffset = 4;
            rd.CommandOffset = 0; rd.CommandLength = 16; rd.AllocationCount = 1; rd.PatchLocationCount = 1;
            if (D3DKMTRender(&rd) < 0) break;
            if (D3DKMTLock(&lk) < 0) break;
            if (D3DKMTUnlock(&ul) < 0) break;
            iters++;
        }
        out("render loop done: %lu iterations in %llu ms", iters, (unsigned long long)(GetTickCount64() - t0));
    }
    ZeroMemory(&da, sizeof da); da.hDevice = cd.hDevice; da.phAllocationList = &al.hAllocation; da.AllocationCount = 1;
    CHK(D3DKMTDestroyAllocation(&da), "D3DKMTDestroyAllocation", 11);
    ZeroMemory(&dc, sizeof dc); dc.hContext = cc.hContext;
    CHK(D3DKMTDestroyContext(&dc), "D3DKMTDestroyContext", 12);
    ZeroMemory(&dpq, sizeof dpq); dpq.hPagingQueue = pq.hPagingQueue;
    CHK(D3DKMTDestroyPagingQueue(&dpq), "D3DKMTDestroyPagingQueue", 12);
    ZeroMemory(&dd, sizeof dd); dd.hDevice = cd.hDevice;
    CHK(D3DKMTDestroyDevice(&dd), "D3DKMTDestroyDevice", 13);
    out(rc ? "RESULT: calls ok, no 600D600D" : "RESULT: PASS (the GPU executed a user DMA buffer that wrote the allocation; CPU read it via D3DKMTLock)");
    return rc;
}
void __stdcall start(void)
{
    LPSTR cl = GetCommandLineA(); int loop_sec = 0, use_vram = 0;
    LPSTR p = cl;
    while (*p) {
        if (p[0] == 'l' && p[1] == 'o' && p[2] == 'o' && p[3] == 'p' && (p[4] == 0 || p[4] == ' ')) loop_sec = 10;
        if (p[0] == 'v' && p[1] == 'r' && p[2] == 'a' && p[3] == 'm' && (p[4] == 0 || p[4] == ' ')) use_vram = 1;
        p++;
    }
    (void)str_eq;
    ExitProcess((UINT)run(loop_sec, use_vram));
}
