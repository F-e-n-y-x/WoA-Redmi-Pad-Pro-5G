/*
 * wddmtest2.c - ruanwddm v0.11 test: Turnip's tu_knl_wddm.cc sequence over D3DKMTEscape (msm ioctls, ../ruanmsm.h), no UMD.
 * SPDX-License-Identifier: MIT. Built with llvm-mingw (aarch64-w64-mingw32, the Turnip toolchain), D3DKMT via GetProcAddress as Turnip.
 *  1 find the adapter: CreateDevice + VERSION "msm" on each (tu_knl_wddm_load), GET_PARAM GPU_ID/CHIP_ID/GMEM_SIZE/GMEM_BASE/TIMESTAMP
 *  2 SUBMITQUEUE_NEW, GEM_NEW + GEM_INFO(IOVA, OFFSET) + MMAP of a 64 KiB command BO and a 16 KiB target BO (wddm_bo_init/bo_map)
 *  3 one GEM_SUBMIT: CP_MEM_WRITE 600D0011 to target[0] + CP_EVENT_WRITE CACHE_CLEAN|TS EE0FF00D to target[1] (end-of-pipe write from an
 *    IB, gpu-prior-art.md check 4), WAIT_FENCE, read both through the CPU mapping
 *  4 trust-boundary checks: bad offset (-EINVAL), bad handle (-ENOENT), never-issued fence (-EINVAL)
 *  5 ring wrap: 3500 submits (one CP_MEM_WRITE A5000000|i each), retry on -EBUSY, then every value checked + RUANMSM_PARAM_RING wraps
 *  6 MUNMAP, GEM_CLOSE, SUBMITQUEUE_CLOSE, DestroyDevice, CloseAdapter
 * Exit 0 = RESULT: PASS. Output: one line per step.
 */
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include "kmt.h"
#include "../ruanmsm.h"
#include "../../ruangpu/RuanA710Pm4.h"   /* cp_type7_packet */

typedef LONG (WINAPI *PFN_ENUM2)(KMT_ENUMADAPTERS2 *);
typedef LONG (WINAPI *PFN_ESC)(const KMT_ESCAPE *);
typedef LONG (WINAPI *PFN_CLOSE)(const KMT_CLOSEADAPTER *);
typedef LONG (WINAPI *PFN_CDEV)(KMT_CREATEDEVICE *);
typedef LONG (WINAPI *PFN_DDEV)(const KMT_DESTROYDEVICE *);
static PFN_ENUM2 pEnum2; static PFN_ESC pEsc; static PFN_CLOSE pClose; static PFN_CDEV pCDev; static PFN_DDEV pDDev;
static KMT_HANDLE hA, hD;
static int bad;

static int esc(KMT_HANDLE a, KMT_HANDLE d, unsigned nr, void *data, unsigned size)   /* = wddm_escape_adapter_dev */
{
    static struct ruanmsm_escape e; KMT_ESCAPE q; LONG st;
    memset(&e, 0, sizeof e); e.magic = RUANMSM_ESC_MAGIC; e.nr = nr; e.size = size;
    if (size) memcpy(e.data, data, size);
    memset(&q, 0, sizeof q); q.hAdapter = a; q.hDevice = d; q.Type = 0; q.pPrivateDriverData = &e; q.PrivateDriverDataSize = sizeof e;
    st = pEsc(&q);
    if (st < 0) return -1000 - (int)(st & 0xffff);   /* the escape itself failed (NTSTATUS): not a driver -errno */
    if (size) memcpy(data, e.data, size);
    return e.ret;
}
static int param(unsigned p, unsigned long long *v)
{
    struct drm_msm_param r = { MSM_PIPE_3D0, p, 0 }; int ret = esc(hA, hD, DRM_COMMAND_BASE + DRM_MSM_GET_PARAM, &r, sizeof r);
    *v = r.value; return ret;
}
static void expect(const char *what, int got, int want)
{
    printf("%s -> %d (want %d)%s\n", what, got, want, got == want ? "" : "  FAIL"); if (got != want) bad++;
}
typedef struct { unsigned handle; unsigned long long iova, size; volatile unsigned *map; } BO;
static int bo_new(BO *b, unsigned long long size)   /* wddm_bo_init + wddm_bo_map */
{
    struct drm_msm_gem_new n = { size, MSM_BO_WC, 0 }; struct drm_msm_gem_info in; struct ruanmsm_mmap m; int r;
    if ((r = esc(hA, hD, DRM_COMMAND_BASE + DRM_MSM_GEM_NEW, &n, sizeof n))) return r;
    memset(&in, 0, sizeof in); in.handle = n.handle; in.info = MSM_INFO_GET_IOVA;
    if ((r = esc(hA, hD, DRM_COMMAND_BASE + DRM_MSM_GEM_INFO, &in, sizeof in))) return r;
    b->handle = n.handle; b->iova = in.value; b->size = size;
    memset(&in, 0, sizeof in); in.handle = n.handle; in.info = MSM_INFO_GET_OFFSET;
    if ((r = esc(hA, hD, DRM_COMMAND_BASE + DRM_MSM_GEM_INFO, &in, sizeof in))) return r;
    memset(&m, 0, sizeof m); m.offset = in.value; m.size = size;
    if ((r = esc(hA, hD, RUANMSM_NR_MMAP, &m, sizeof m))) return r;
    b->map = (volatile unsigned *)(ULONG_PTR)m.addr;
    printf("BO handle %u size %llu iova %llx offset-token %llx map %p\n", b->handle, size, b->iova, in.value, (void *)b->map);
    return b->map ? 0 : -1;
}
static int submit(unsigned queue, const BO *cmd, unsigned off, unsigned bytes, const BO *tgt, unsigned *fence)   /* wddm_queue_submit */
{
    struct drm_msm_gem_submit_bo bos[2]; struct drm_msm_gem_submit_cmd c; struct drm_msm_gem_submit s; int r;
    bos[0].flags = MSM_SUBMIT_BO_READ; bos[0].handle = cmd->handle; bos[0].presumed = cmd->iova;
    bos[1].flags = MSM_SUBMIT_BO_READ | MSM_SUBMIT_BO_WRITE; bos[1].handle = tgt->handle; bos[1].presumed = tgt->iova;
    memset(&c, 0, sizeof c); c.type = MSM_SUBMIT_CMD_BUF; c.submit_idx = 0; c.submit_offset = off; c.size = bytes;
    memset(&s, 0, sizeof s); s.flags = MSM_PIPE_3D0; s.queueid = queue; s.bos = (ULONG_PTR)bos; s.nr_bos = 2; s.cmds = (ULONG_PTR)&c; s.nr_cmds = 1;
    r = esc(hA, hD, DRM_COMMAND_BASE + DRM_MSM_GEM_SUBMIT, &s, sizeof s);
    *fence = s.fence; return r;
}
static int wait_fence(unsigned queue, unsigned fence, long long ms)
{
    struct drm_msm_wait_fence w; memset(&w, 0, sizeof w); w.fence = fence; w.queueid = queue;
    w.timeout.tv_sec = ms / 1000; w.timeout.tv_nsec = (ms % 1000) * 1000000;
    return esc(hA, hD, DRM_COMMAND_BASE + DRM_MSM_WAIT_FENCE, &w, sizeof w);
}

int main(void)
{
    HMODULE g = LoadLibraryA("gdi32.dll"); KMT_ADAPTERINFO ai[16]; KMT_ENUMADAPTERS2 en; ULONG i; unsigned long long v, t0, t1, ring0, ring1;
    struct drm_msm_submitqueue q; BO cmd, tgt; unsigned fence = 0, last = 0, n, busy = 0, consec = 0, mism = 0; int r;
    setvbuf(stdout, NULL, _IONBF, 0);
    if (!g) { printf("no gdi32\n"); return 2; }
    pEnum2 = (PFN_ENUM2)GetProcAddress(g, "D3DKMTEnumAdapters2"); pEsc = (PFN_ESC)GetProcAddress(g, "D3DKMTEscape");
    pClose = (PFN_CLOSE)GetProcAddress(g, "D3DKMTCloseAdapter"); pCDev = (PFN_CDEV)GetProcAddress(g, "D3DKMTCreateDevice");
    pDDev = (PFN_DDEV)GetProcAddress(g, "D3DKMTDestroyDevice");
    if (!pEnum2 || !pEsc || !pClose || !pCDev || !pDDev) { printf("D3DKMT exports missing\n"); return 2; }
    memset(&en, 0, sizeof en); en.NumAdapters = 16; en.pAdapters = ai;
    if ((r = pEnum2(&en)) < 0) { printf("EnumAdapters2 %08x\n", (unsigned)r); return 2; }
    /* 1: tu_knl_wddm_load's probe */
    for (i = 0; i < en.NumAdapters && !hA; i++) {
        KMT_CREATEDEVICE cd; struct ruanmsm_version ver;
        memset(&cd, 0, sizeof cd); cd.hAdapter = ai[i].hAdapter;
        if ((r = pCDev(&cd)) < 0) { printf("adapter %lu: CreateDevice %08x\n", i, (unsigned)r); continue; }
        memset(&ver, 0, sizeof ver);
        r = esc(ai[i].hAdapter, cd.hDevice, RUANMSM_NR_VERSION, &ver, sizeof ver);
        printf("adapter %lu luid %08lx:%08lx: VERSION -> %d '%.15s' %d.%d.%d\n", i, (unsigned long)ai[i].AdapterLuid.HighPart,
               (unsigned long)ai[i].AdapterLuid.LowPart, r, ver.name, ver.major, ver.minor, ver.patch);
        if (r == 0 && !strcmp(ver.name, "msm")) { hA = ai[i].hAdapter; hD = cd.hDevice; }
        else { KMT_DESTROYDEVICE dd = { cd.hDevice }; pDDev(&dd); }
    }
    if (!hA) { printf("no msm adapter\nRESULT: FAIL\n"); return 3; }
    expect("GET_PARAM CHIP_ID", param(MSM_PARAM_CHIP_ID, &v), 0); printf("  chip id %llx\n", v); if (v != 0x07010000) bad++;
    expect("GET_PARAM GPU_ID", param(MSM_PARAM_GPU_ID, &v), 0); printf("  gpu id %llu\n", v);
    expect("GET_PARAM GMEM_SIZE", param(MSM_PARAM_GMEM_SIZE, &v), 0); printf("  gmem %llu\n", v);
    expect("GET_PARAM GMEM_BASE", param(MSM_PARAM_GMEM_BASE, &v), 0); printf("  gmem base %llx\n", v);
    param(MSM_PARAM_TIMESTAMP, &t0); Sleep(100); param(MSM_PARAM_TIMESTAMP, &t1);
    printf("TIMESTAMP %llu -> %llu: %llu ticks in ~100 ms (19.2 MHz = ~1920000)\n", t0, t1, t1 - t0); if (t1 <= t0) bad++;
    expect("GET_PARAM unknown 0x77", param(0x77, &v), -22);
    param(RUANMSM_PARAM_RING, &ring0);
    /* 2 */
    memset(&q, 0, sizeof q);
    expect("SUBMITQUEUE_NEW", esc(hA, hD, DRM_COMMAND_BASE + DRM_MSM_SUBMITQUEUE_NEW, &q, sizeof q), 0); printf("  queue id %u\n", q.id);
    if (bo_new(&cmd, 65536) || bo_new(&tgt, 16384)) { printf("BO setup failed\nRESULT: FAIL\n"); return 4; }
    /* 3: one submission, two writes (CP-ME write + end-of-pipe event write) */
    tgt.map[0] = 0; tgt.map[1] = 0;
    cmd.map[0] = cp_type7_packet(CP_MEM_WRITE, 3); cmd.map[1] = (unsigned)tgt.iova; cmd.map[2] = (unsigned)(tgt.iova >> 32); cmd.map[3] = 0x600D0011u;
    cmd.map[4] = cp_type7_packet(CP_EVENT_WRITE7, 4); cmd.map[5] = 0x08000031u;   /* CACHE_CLEAN | TS (bit 27), as KGSL's fence */
    cmd.map[6] = (unsigned)(tgt.iova + 4); cmd.map[7] = (unsigned)((tgt.iova + 4) >> 32); cmd.map[8] = 0xEE0FF00Du;
    MemoryBarrier();
    expect("GEM_SUBMIT single", submit(q.id, &cmd, 0, 9 * 4, &tgt, &fence), 0); printf("  fence %u\n", fence);
    r = wait_fence(q.id, fence, 2000); expect("WAIT_FENCE single", r, 0);
    if (r) { param(RUANMSM_PARAM_FENCE, &v); printf("  msm fence: gpu %llu issued %llu\n", v >> 32, v & 0xffffffffu); }
    printf("target[0] = %08x (want 600D0011), target[1] = %08x (want EE0FF00D)\n", tgt.map[0], tgt.map[1]);
    if (tgt.map[0] != 0x600D0011u) bad++;
    if (tgt.map[1] != 0xEE0FF00Du) { bad++; printf("  end-of-pipe write from the IB did not land\n"); }
    /* 4: trust boundary */
    expect("GEM_SUBMIT offset past the BO", submit(q.id, &cmd, 65536 - 4, 8, &tgt, &n), -22);
    { BO fake = cmd; fake.handle = 4000; expect("GEM_SUBMIT unknown handle", submit(q.id, &fake, 0, 16, &tgt, &n), -2); }
    expect("WAIT_FENCE never issued", wait_fence(q.id, fence + 1000, 10), -22);
    /* 5: ring wrap: 3500 submissions of 21 ring dwords each = ~9 trips round the 8192-dword ring (only if the single one completed) */
    if (r || tgt.map[0] != 0x600D0011u) { printf("wrap loop skipped: the single submission did not complete\n"); bad++; goto cleanup; }
    for (n = 0; n < 3500; n++) {
        volatile unsigned *c = cmd.map + 16 + n * 4; unsigned long long a = tgt.iova + (16 + n) * 4;
        c[0] = cp_type7_packet(CP_MEM_WRITE, 3); c[1] = (unsigned)a; c[2] = (unsigned)(a >> 32); c[3] = 0xA5000000u | n;
        tgt.map[16 + n] = 0;
    }
    MemoryBarrier();
    for (n = 0; n < 3500; n++) {
        r = submit(q.id, &cmd, (16 + n * 4) * 4, 16, &tgt, &fence);
        if (r == -16) {   /* ring full although the KMD waited ~2 s: wait for our newest fence and retry; 20 in a row = stuck */
            busy++;
            if (++consec >= 20) { param(RUANMSM_PARAM_FENCE, &v); printf("wrap submit %u: -EBUSY x20 in a row, msm fence gpu %llu issued %llu: giving up\n", n, v >> 32, v & 0xffffffffu); bad++; break; }
            if (last && wait_fence(q.id, last, 2000)) { param(RUANMSM_PARAM_FENCE, &v); printf("  wait %u failed: gpu %llu issued %llu\n", last, v >> 32, v & 0xffffffffu); }
            n--; continue;
        }
        if (r) { printf("wrap submit %u -> %d\n", n, r); bad++; break; }
        last = fence; consec = 0;
    }
    r = wait_fence(q.id, last, 5000); expect("WAIT_FENCE last of the wrap loop", r, 0);
    for (n = 0; n < 3500; n++) if (tgt.map[16 + n] != (0xA5000000u | n)) { if (mism++ < 5) printf("  target[%u] = %08x\n", 16 + n, tgt.map[16 + n]); }
    param(RUANMSM_PARAM_RING, &ring1);
    printf("wrap loop: 3500 submits, last fence %u, -EBUSY retries %u, mismatches %u, ring wraps %llu -> %llu, ring-full refusals %llu -> %llu\n",
           last, busy, mism, ring0 >> 32, ring1 >> 32, ring0 & 0xffffffffu, ring1 & 0xffffffffu);
    if (mism || (ring1 >> 32) - (ring0 >> 32) < 2) bad++;
cleanup:
    param(RUANMSM_PARAM_FENCE, &v); printf("msm fence: gpu %llu issued %llu\n", v >> 32, v & 0xffffffffu);
    /* 6: cleanup */
    { struct ruanmsm_mmap m; memset(&m, 0, sizeof m); m.addr = (ULONG_PTR)cmd.map; expect("MUNMAP cmd", esc(hA, hD, RUANMSM_NR_MUNMAP, &m, sizeof m), 0);
      expect("MUNMAP same address again", esc(hA, hD, RUANMSM_NR_MUNMAP, &m, sizeof m), -22); }
    { struct drm_gem_close c = { cmd.handle, 0 }; expect("GEM_CLOSE cmd", esc(hA, hD, RUANMSM_NR_GEM_CLOSE, &c, sizeof c), 0); }
    { struct drm_gem_close c = { tgt.handle, 0 }; expect("GEM_CLOSE target (still mapped: the KMD unmaps)", esc(hA, hD, RUANMSM_NR_GEM_CLOSE, &c, sizeof c), 0); }
    { unsigned id = q.id; expect("SUBMITQUEUE_CLOSE", esc(hA, hD, DRM_COMMAND_BASE + DRM_MSM_SUBMITQUEUE_CLOSE, &id, sizeof id), 0); }
    { KMT_DESTROYDEVICE dd = { hD }; printf("DestroyDevice -> %08x\n", (unsigned)pDDev(&dd)); }
    { KMT_CLOSEADAPTER ca = { hA }; pClose(&ca); }
    printf("RESULT: %s (%d failed checks)\n", bad ? "FAIL" : "PASS", bad);
    return bad ? 1 : 0;
}
