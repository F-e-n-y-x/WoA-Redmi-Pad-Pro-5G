/*
 * ruangpu.c - Redmi Pad Pro 5G (ruan, SM7435 "parrot") Adreno 710 bring-up TEST driver for Windows ARM64 (KMDF).
 * Goal: prove the GPU powers up and executes commands under Windows. No rendering, no display, no interrupts (all polled).
 *
 * GPU facts: Adreno 710 = KGSL gen7_3_0 (DT "qcom,adreno-gpu-gen7-3-0", qcom,gpu-model "Adreno710v1"), A7xx Gen1, chip id
 * 0x07010000 (KGSL adreno-gpulist.h / Mesa FD710). gen7 has no chip-id register: the driver WRITES the id to GMU_GENERAL_10.
 *
 * Port of the macOS/iPadOS bring-up in the LIVE tree /root/unixnu-work/UniXNU-ruan-macos/package (RuanGpuPower.c s2a/s2b/s2c/
 * s3_gx_on/s3_hw_init/s3_cp_start/s3_smoke_test, RuanAdrenoGlue.cpp zapExit; macOS/unixnu-ruan/package is stale). These files
 * are copied UNCHANGED from that tree: RuanGpuPowerBoard.h (gated power sequence, gpb_run), RuanGmuBoard.h, RuanGmuMmu.h,
 * RuanZap.h (SMC + mbn parser), RuanSha256.h, RuanA710Regs.h, RuanA710HwInit.h (KGSL tables), RuanA710Pm4.h, AdrenoHfi.c/.h.
 *
 * Steps (registry MaxStep; each one needs every step before it):
 *   1 probe  read-only, gpb_run mode 1: GCC GPU branches; GPUCC only if gcc_gpu_cfg_ahb_clk is enabled; GPU block only if CX+GX on
 *   2 power  gpb_run mode 3 (cfg_ahb, CX GDSC, GPU-CC AHB + SMMU vote clocks) + s2a (GPLL0 votes, GMU 200 MHz / hub 150 MHz RCGs,
 *            GMU branches) + read-only GMU and SMMU survey
 *   3 gmu    GMU firmware into TCM + DDR (SMMU stream 5), cold boot to FW_INIT, PDC/RSC, HFI, perf/bw tables, OOB GPU SET -> GX on
 *   4 cp     gen7 hw_init, SMMU stream 0, SQE microcode, ME_INIT, CP_NOP + CP_MEM_WRITE readback  <- "the GPU runs"
 *   5 zap    a710_zap through SCM PAS 13, then CP_SET_SECURE_MODE 0 + CP_MEM_WRITE readback (KGSL order: zap after CP init)
 * Every write goes through Allowed() (the macOS whitelist): the GX GDSC is never written, RBBM_SECVID_TRUST_CNTL never written.
 *
 * Source tags in comments: [M] macOS live tree (ran on ruan), [L] Linux/KGSL source or the live DT, [G] guess/inference,
 * [W] Windows-specific choice.
 *
 * Registry, HKLM\SYSTEM\CurrentControlSet\Services\ruangpu\Parameters:
 *   MaxStep  DWORD 0..5 (INF default 1)
 *   Step3Part DWORD 1 = step 3 stops at "GMU up, HFI ready" (no cmd-db votes, no HFI messages, no OOB, GX stays off: macOS's S2
 *            boundary, rbu7); 0/absent = full step 3 (GX on)
 *   Arm      DWORD 1 = run once at the next device start that is >= 2 min after boot (a boot-time start is skipped: the hive
 *            may not be flushable yet). Cleared and flushed BEFORE the first hardware access, so a step that resets the SoC
 *            cannot repeat at the next boot (no boot loop). INF default 0: installing touches nothing.
 *   RuanGpuStatus      REG_MULTI_SZ, one line per action; each line is written and flushed BEFORE the access it names, so after
 *                      a reset the last line is the access that killed the SoC.
 *   RuanGpuStatusLast  the previous run's lines. An unarmed start (every normal boot) writes nothing, so after a reset
 *                      RuanGpuStatus still holds the run that died.
 * Unload: power is reverted (macOS `gpu off`, only what this driver turned on) only if no SMMU register was written yet (steps
 * 1-2). After that nothing is powered off and the DMA memory is never freed: reboot to power off.
 */
#include <ntddk.h>
#ifndef RUANGPU_CORE_ONLY   /* -DRUANGPU_CORE_ONLY: the GPU bring-up as a library (gpucore.h) for ruanwddm, without the KMDF plumbing */
#include <wdf.h>
#endif
#include "gpucore.h"
#include <ntstrsafe.h>
#include <stdarg.h>
#include "RuanGpuPowerBoard.h"
#include "RuanGmuBoard.h"
#include "RuanGmuMmu.h"
#include "RuanA710Regs.h"
#include "RuanA710HwInit.h"
#include "RuanA710Pm4.h"
#include "RuanZap.h"
#include "AdrenoHfi.h"

#define DRV_VERSION "1.0.0.10"
#define LOG(fmt, ...) DbgPrintEx(DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL, "ruangpu: " fmt "\n", __VA_ARGS__)

/* ---------------- MMIO windows. The first five are RuanGpuPowerBoard.h's GPB_WIN_* indexes (gpb_run uses them). ---------------- */
enum {W_GCC = GPB_WIN_GCC_GPU, W_VOTE = GPB_WIN_GCC_VOTE, W_GPUCC = GPB_WIN_GPUCC, W_SMMU = GPB_WIN_SMMU, W_GPU = GPB_WIN_GPU,
      W_GMU = GPB_WINDOWS, W_RSCC, W_CXMISC, W_PDC, NWIN};
static const struct {ULONGLONG pa; ULONG len; const char *name;} win[NWIN] = {
    {GPB_GCC_GPU_PAGE, 0x1000, "GCC+0x81000"},       /* [M][L gcc-parrot.c GCC_GPU_BCR 0x81000] */
    {GPB_GCC_VOTE_PAGE, 0x1000, "GCC+0x62000"},      /* [M][L gcc-parrot.c gcc_gpu_gpll0{,_div}_clk_src enable_reg] */
    {GPB_GPUCC_BASE, 0xa000, "GPUCC"},               /* [M][L DT clock-controller@3d90000] */
    {GPB_SMMU_BASE, 0x40000, "GPU SMMU"},            /* [M][L DT kgsl-smmu@3da0000]; Gunyah lets HLOS have banks/SMRs 0-5 [M] */
    {RUAN_GPU_BASE, 0x40000, "GPU"},                 /* [M][L DT kgsl_3d0_reg_memory] */
    {RUAN_GMU_BASE, 0x37000, "GMU"},                 /* [M][L DT qcom,gmu reg "gmu"]; overlaps GPUCC + CX_MISC: writes by register */
    {RUAN_GMU_RSCC_BASE, 0x10000, "RSCC"},           /* [M][L DT rscc] */
    {RUAN_GPU_CX_MISC_BASE, 0x1000, "CX_MISC"},      /* [M][L DT cx_misc] */
    {RUAN_GMU_PDC_BASE, 0x10000, "GMU PDC"},         /* [M][L DT gmu_pdc] */
};
#define PA_CMDDB 0x80860000ull   /* [M][L DT aop_cmd_db_region, no-map]; UEFI MemoryMapLib "AOP" 0x80800000+0xA0000 Reserv [W] */
#define CMDDB_LEN 0x20000u
/* Zap carveout [M][L DT gpu_microcode_region@89e1a000, no-map]: inside UEFI "PIL Reserved" 0x84B00000+0x1C900000 (Reserv), so
 * Windows never owns it [W]. NOT 0x80D40000 (macOS's metadata page): in Windows that gap is RAM (RamManagerDxe maps every hole
 * of a RAM partition as EfiConventionalMemory), so the metadata page is a Windows allocation below 4 GiB instead [W][L]. */
#define PA_ZAP RUAN_ZAP_REGION_BASE
#define ZAP_LEN ((ULONG)RUAN_ZAP_REGION_BYTES)
static PUCHAR va[NWIN];

/* ---------------- status lines + knobs (Services\ruangpu\Parameters) ---------------- */
#define ST_CHARS 30000u
static WCHAR st[ST_CHARS];
static ULONG stLen;
static HANDLE key;          /* WDM handle of the Parameters key (ruangpu: WdfRegistryWdmGetHandle; ruanwddm: its own key) */
#ifndef RUANGPU_CORE_ONLY
static WDFKEY wkey;
#endif
static BOOLEAN stFull;

static VOID SetValue(PCWSTR name, ULONG type, PVOID data, ULONG bytes)
{
    UNICODE_STRING n;
    if (!key) return;
    RtlInitUnicodeString(&n, name);
    ZwSetValueKey(key, &n, 0, type, data, bytes);
    ZwFlushKey(key);   /* the lazy hive flush would lose the last lines on a SoC reset */
}

static VOID Say(const char *fmt, ...)
{
    char a[240]; va_list ap; ULONG i;
    va_start(ap, fmt);
    RtlStringCchVPrintfA(a, sizeof a, fmt, ap);
    va_end(ap);
    LOG("%s", a);
    if (stFull) return;
    if (stLen + sizeof a + 40 >= ST_CHARS) {
        static const char t[] = "... status full, later lines only in DbgPrint";
        for (i = 0; t[i]; i++) st[stLen++] = (WCHAR)t[i];
        st[stLen++] = 0;
        stFull = TRUE;
    } else {
        for (i = 0; a[i]; i++) st[stLen++] = (WCHAR)(UCHAR)a[i];
        st[stLen++] = 0;
    }
    st[stLen] = 0;   /* MULTI_SZ: the final empty string */
    SetValue(L"RuanGpuStatus", REG_MULTI_SZ, st, (stLen + 1) * sizeof(WCHAR));
}

static ULONG ReadDword(HANDLE h, PCWSTR name, ULONG dflt)
{
    UCHAR buf[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + 8]; PKEY_VALUE_PARTIAL_INFORMATION p = (PKEY_VALUE_PARTIAL_INFORMATION)buf;
    UNICODE_STRING n; ULONG got;
    if (!h) return dflt;
    RtlInitUnicodeString(&n, name);
    if (!NT_SUCCESS(ZwQueryValueKey(h, &n, KeyValuePartialInformation, p, sizeof buf, &got)) || p->Type != REG_DWORD || p->DataLength != 4)
        return dflt;
    return *(ULONG *)p->Data;
}

/* ---------------- register access: every write is checked against the whitelist ---------------- */
#define GMU_REG(dw) ((uint32_t)((dw) * 4u - (uint32_t)(RUAN_GMU_BASE - RUAN_GPU_BASE)))
#define TCM_ITCM_OFF GMU_REG(0x1b400u)   /* [M][L gen7_reg.h GEN7_GMU_CM3_ITCM_START] */
#define TCM_DTCM_OFF GMU_REG(0x1c400u)   /* [M][L GEN7_GMU_CM3_DTCM_START] */
#define TCM_BYTES 0x4000u
#define GMU_VA_DTCM 0x10004000u
#define GMU_VA_CACHE_END 0x01000000u
#define GMU_VA_NONCACHED 0x60000000u
#define CC_GMU_RCG RUAN_CC_GMU_RCGR
#define CC_HUB_RCG RUAN_CC_HUB_RCGR
#define RCG_UPDATE (1u << 0)
#define RCG_ROOT_EN (1u << 1)
#define RCG_ROOT_OFF (1u << 31)
#define RCG_CFG_MASK 0x371fu
#define S2CR_FAULT 0x00020000u            /* [M] what every unused S2CR reads on ruan */
#define SMMU_HLOS 6u                      /* [M][L DT num-context-banks-override / num-smr-override 6] */
enum {CB_SCTLR = 0x0, CB_TCR2 = 0x10, CB_TTBR0_LO = 0x20, CB_TTBR0_HI = 0x24, CB_TCR = 0x30, CB_MAIR0 = 0x38, CB_MAIR1 = 0x3c,
      CB_FSR = 0x58, CB_FAR_LO = 0x60, CB_FAR_HI = 0x64, CB_FSYNR0 = 0x68, CB_TLBIASID = 0x610, CB_TLBIALL = 0x618, CB_TLBSYNC = 0x7f0, CB_TLBSTATUS = 0x7f4};

static const uint32_t s2a_branch[4] = {RUAN_CC_CX_GMU_CLK, RUAN_CC_CXO_CLK, RUAN_CC_HUB_CX_INT_CLK, RUAN_CC_HUB_AON_CLK};
static const uint32_t gmu_writable[] = {0x1f800, 0x1f801, 0x1f81c, 0x1f82d, 0x1f400, 0x1f401, 0x1f40f, 0x1f984, 0x1f985, 0x1f986,
                                        0x1f9cd, 0x1f9ce, 0x1f9cf, 0x1f8f0, 0x1f8f1, 0x23b11, RUAN_GMU_GMU2HOST_INTR_CLR,
                                        RUAN_GMU_GMU2HOST_INTR_MASK, RUAN_GMU_HOST2GMU_INTR_SET, 0x1f8c3, 0x23b04};   /* [M] */
static const uint32_t rscc_writable[] = {0x4, 0x8, 0x9, 0xa, 0xb, 0xd, 0xe, 0xf, 0x10, 0x11, 0x12, 0x100, 0x180, 0x181, 0x182,
                                         0x183, 0x184};   /* [M] */
static ULONG gmuBank = ~0u, gmuSlot = ~0u, gpuBank = ~0u, gpuSlot = ~0u, gmuCb, gpuCb;

static BOOLEAN SmmuCtxReg(ULONG bank, ULONG slot, ULONG cb, uint32_t off)
{
    if (bank >= SMMU_HLOS || slot >= SMMU_HLOS) return FALSE;
    return off == GPB_SMMU_SMR(slot) || off == GPB_SMMU_S2CR(slot) || off == 0x1000u + 4u * bank || off == 0x1800u + 4u * bank ||
           (cb && off >= cb && off < cb + 0x1000u);
}

static BOOLEAN GpuWritable(uint32_t off)   /* RuanGpuPower.c gpu_s3_writable, minus CP_SCRATCH(2) (only its gpu 17 used it) */
{
    unsigned i;
    if (off == RUAN_GBIF_HALT * 4u || off == RUAN_RBBM_GBIF_HALT * 4u || off == RUAN_RBBM_SW_RESET_CMD * 4u) return TRUE;
    if (off == RUAN_RBBM_INT_CLEAR_CMD * 4u || off == RUAN_RBBM_INT_0_MASK * 4u) return TRUE;
    if (off == RUAN_CP_PROTECT_CNTL * 4u || off == RUAN_CP_APRIV_CNTL * 4u || off == RUAN_CP_BV_APRIV_CNTL * 4u || off == RUAN_CP_AHB_CNTL * 4u) return TRUE;
    if (off >= RUAN_CP_RB_BASE * 4u && off <= RUAN_CP_SQE_CNTL * 4u) return TRUE;
    if (off == RUAN_CP_BV_RB_RPTR_ADDR_LO * 4u || off == RUAN_CP_BV_RB_RPTR_ADDR_HI * 4u) return TRUE;
    if (off == RUAN_CP_SQE_INSTR_BASE_LO * 4u || off == RUAN_CP_SQE_INSTR_BASE_HI * 4u) return TRUE;
    if (off == RUAN_RBBM_PERFCTR_CNTL * 4u || off == RUAN_RBBM_PERFCTR_GPU_BUSY_MASKED * 4u || off == RUAN_RBBM_INTERFACE_HANG_INT_CNTL * 4u) return TRUE;
    if (off >= RUAN_UCHE_MODE_CNTL * 4u && off <= RUAN_UCHE_CLIENT_PF * 4u) return TRUE;
    if (off >= RUAN_RBBM_SECVID_TSB_TRUSTED_BASE_LO * 4u && off <= RUAN_RBBM_SECVID_TSB_CNTL * 4u) return TRUE;
    if (off == RUAN_UCHE_CMDQ_CONFIG * 4u || off == RUAN_RB_NC_MODE_CNTL * 4u || off == RUAN_TPL1_NC_MODE_CNTL * 4u ||
        off == RUAN_SP_NC_MODE_CNTL * 4u || off == RUAN_GRAS_NC_MODE_CNTL * 4u || off == RUAN_RB_CMP_DBG_ECO_CNTL * 4u) return TRUE;
    if (off == 0x00e3au * 4u || off == RUAN_RBBM_NC_MODE_CNTL * 4u) return TRUE;
    for (i = 0; i < RUAN_A710_HWCG_COUNT; i++) if (off == ruan_a710_hwcg[i].reg * 4u) return TRUE;
    for (i = 0; i < RUAN_A710_GBIF_COUNT; i++) if (off == ruan_a710_gbif[i].reg * 4u) return TRUE;
    for (i = 0; i < RUAN_A710_PROTECT_COUNT; i++) if (off == ruan_a710_protect[i].reg * 4u) return TRUE;
    return FALSE;
}

static BOOLEAN Allowed(unsigned w, uint32_t off)   /* RuanGpuPower.c allowed() */
{
    unsigned i;
    switch (w) {
    case W_GPU: return GpuWritable(off);
    case W_CXMISC: return off == 0x39u * 4u;                              /* GPU_CX_MISC_TCM_RET_CNTL */
    case W_PDC: return off == 0x1140u * 4u || off == 0x1148u * 4u;
    case W_RSCC: for (i = 0; i < ARRAYSIZE(rscc_writable); i++) if (off == rscc_writable[i] * 4u) return TRUE; return FALSE;
    case W_SMMU: return SmmuCtxReg(gmuBank, gmuSlot, gmuCb, off) || SmmuCtxReg(gpuBank, gpuSlot, gpuCb, off);
    case W_GMU:
        for (i = 0; i < ARRAYSIZE(gmu_writable); i++) if (off == GMU_REG(gmu_writable[i])) return TRUE;
        return off >= TCM_ITCM_OFF && off < TCM_DTCM_OFF + TCM_BYTES;
    case W_GCC: return off == GPB_GCC_GPU_CFG_AHB;
    case W_VOTE: return off == GPB_GCC_PLL_VOTE;
    case W_GPUCC:
        if (off == GPB_CC_CX_GDSCR || off == GPB_CC_AHB_CLK || off == GPB_CC_SMMU_VOTE_CLK) return TRUE;   /* never GX_GDSCR */
        if (off == CC_GMU_RCG || off == CC_GMU_RCG + 4 || off == CC_HUB_RCG || off == CC_HUB_RCG + 4) return TRUE;
        for (i = 0; i < 4; i++) if (off == s2a_branch[i]) return TRUE;
        return FALSE;
    }
    return FALSE;
}

static int Rd(void *c, unsigned w, uint32_t off, uint32_t *out)
{
    UNREFERENCED_PARAMETER(c);
    if (w >= NWIN || !va[w] || off + 4 > win[w].len) { *out = 0; return -1; }
    *out = READ_REGISTER_ULONG((volatile ULONG *)(va[w] + off));
    return 0;
}
static uint32_t R(unsigned w, uint32_t off) { uint32_t v = 0; (void)Rd(NULL, w, off, &v); return v; }

static BOOLEAN smmuTouched;   /* any SMMU register written: from then on nothing is powered off or freed */
static int Wr(void *c, unsigned w, uint32_t off, uint32_t v)
{
    UNREFERENCED_PARAMETER(c);
    if (w >= NWIN || !va[w] || off + 4 > win[w].len || !Allowed(w, off)) {
        Say("REFUSED write %s+0x%x <- %08x (not in the whitelist)", w < NWIN ? win[w].name : "?", off, v);
        return -1;
    }
    if (w == W_SMMU) smmuTouched = TRUE;
    WRITE_REGISTER_ULONG((volatile ULONG *)(va[w] + off), v);
    __dsb(_ARM64_BARRIER_SY);
    return 0;
}

static VOID Delay(unsigned us)
{
    LARGE_INTEGER t;
    if (us < 1000) { KeStallExecutionProcessor(us); return; }
    t.QuadPart = -10ll * us;
    KeDelayExecutionThread(KernelMode, FALSE, &t);
}
static void DelayCb(void *c, unsigned us) { UNREFERENCED_PARAMETER(c); Delay(us); }
static void StageCb(void *c, unsigned w)
{
    UNREFERENCED_PARAMETER(c);
    Say("  touching %s", w == GPB_STAGE_CX_GDSC ? "CX GDSC (power-up writes)" : w < NWIN ? win[w].name : "?");
}

/* 0 when (reg & mask) == want within tries x us */
static int Poll(unsigned w, uint32_t off, uint32_t mask, uint32_t want, unsigned tries, unsigned us, uint32_t *last)
{
    unsigned i;
    for (i = 0; i < tries; i++) {
        if (Rd(NULL, w, off, last)) return -1;
        if ((*last & mask) == want) return 0;
        Delay(us);
    }
    return 1;
}

/* ---------------- what this driver turned on (for the revert on unload; RuanGpuPower.c `owned`) ---------------- */
static struct {unsigned cx, smmu_clock, vote_bits, branch_mask, gmu_cfg_valid, hub_cfg_valid; uint32_t gmu_cfg_old, hub_cfg_old;} owned;
static KSPIN_LOCK ringLock; static ULONG ringFull, ringWraps;   /* 1.0.0.7: ring writes from Submit (PASSIVE) and GpuCoreSubmitIbs (DISPATCH) */
static KEVENT mapLock;   /* 1.0.0.9: aperture map/unmap from BuildPagingBuffer and the msm escapes (PASSIVE, both) */
static LONG gpuResetting;
static BOOLEAN gmuStarted, gxOn, cpReady, zapOk;   /* zapOk: step 5 left secure mode (1.0.0.9: EOP fences only then) */   /* cpReady: step 4 passed in this driver load (ring + stream-0 bank usable) */
static BOOLEAN irqEnabled;
static ULONG irqMask = RUAN_A710_GEN7_INT_MASK, irqErrCount, lastIrqErr;
/* 1.0.0.6: the aperture's L1/L2/L3 tables are built in step 4 BEFORE the bank is enabled (v0.8b: tables added while the bank was live
 * gave a translation fault at the aperture base: stale walk cache for the L1 line, I). Later map/unmap change leaf PTEs only. */
static ULONG apReserve, apBytes;
static BOOLEAN apReady;
static ULONG step3Part;   /* registry Step3Part, read at the armed start */
static struct gpb_result gr;

/* ---------------- DMA memory [W]: one contiguous write-combined (Normal-NC) block, the macOS pool layout [M] ---------------- */
#define POOL_GMU_BYTES   RUAN_GMU_POOL_BYTES   /* 0x80000: GMU page tables + firmware DDR regions + HFI + log */
#define POOL_SQE_OFF     0x090000u
#define POOL_RB_OFF      0x0A0000u
#define POOL_MEMPTRS_OFF 0x0A8000u
#define POOL_SCRATCH_OFF 0x0A9000u
#define POOL_PWRUP_OFF   0x0AA000u
#define POOL_DUMMY_OFF   0x0AB000u   /* aperture: every unmapped page points here (1.0.0.5) */
#define POOL_APTEST_OFF  0x0AC000u   /* aperture self-test page */
#define POOL_FENCE_OFF   0x0AD000u   /* 1.0.0.7: ring submissions write their fence id here (CP_MEM_WRITE); 1.0.0.9: one slot per
                                       * 64-byte line (0 = dxgkrnl SubmitCommand, 1 = msm escapes), GPU_FENCE_SLOTS */
#define GVA_FENCE        (0x40000000u + POOL_FENCE_OFF)
#define POOL_BYTES       0x0B0000u
#define S0PT_BYTES       0x2A0000u   /* 672 pages: L1 + 2 L2 + 1 L3 (pool) + 384 L3 (768M aperture) + 256 L3 (512M VRAM) */
#define GVA_SQE          (0x40000000u + POOL_SQE_OFF)       /* GPU VAs on stream 0 [M] */
#define GVA_RB           (0x40000000u + POOL_RB_OFF)
#define GVA_MEMPTRS      (0x40000000u + POOL_MEMPTRS_OFF)
#define GVA_SCRATCH      (0x40000000u + POOL_SCRATCH_OFF)
#define GVA_PWRUP        (0x40000000u + POOL_PWRUP_OFF)
#define RB_DWORDS        8192u
static PUCHAR pool, s0PtPool;
static ULONGLONG poolPa, s0PtPoolPa;
static struct ruan_pt gmuPt, s0Pt;
static struct ruan_gmu_region gmuReg[RUAN_GMU_MAX_REGIONS];
static unsigned gmuRegions, wptr;
static AdrenoHfi hfi;

static BOOLEAN PoolAlloc(VOID)
{
    PHYSICAL_ADDRESS lo, hi, bd;
    if (pool && s0PtPool) return TRUE;
    lo.QuadPart = 0; hi.QuadPart = (1ll << 40) - 1; bd.QuadPart = 0;   /* SMMU PASize 40 bits (RUAN_SMMU_TCR2) */
    if (!pool) {
        pool = (PUCHAR)MmAllocateContiguousMemorySpecifyCache(POOL_BYTES, lo, hi, bd, MmWriteCombined);
        if (!pool) return FALSE;
        poolPa = (ULONGLONG)MmGetPhysicalAddress(pool).QuadPart;
        RtlZeroMemory(pool, POOL_BYTES);
    }
    if (!s0PtPool) {
        s0PtPool = (PUCHAR)MmAllocateContiguousMemorySpecifyCache(S0PT_BYTES, lo, hi, bd, MmWriteCombined);
        if (!s0PtPool) return FALSE;
        s0PtPoolPa = (ULONGLONG)MmGetPhysicalAddress(s0PtPool).QuadPart;
        RtlZeroMemory(s0PtPool, S0PT_BYTES);
    }
    /* shortcut: the pools are never freed (an SMMU bank may still point at them and a halted GMU/CP could DMA into them). */
    return TRUE;
}

/* ---------------- firmware [W]: \SystemRoot\System32\drivers\ruangpu\<name> (INF CopyFiles) ---------------- */
static NTSTATUS LoadFile(PCWSTR path, UCHAR **buf, ULONG *len)   /* ruantouchbb.c LoadFile */
{
    UNICODE_STRING us; OBJECT_ATTRIBUTES oa; IO_STATUS_BLOCK io; HANDLE h; NTSTATUS s; FILE_STANDARD_INFORMATION fsi;
    RtlInitUnicodeString(&us, path);
    InitializeObjectAttributes(&oa, &us, OBJ_KERNEL_HANDLE | OBJ_CASE_INSENSITIVE, NULL, NULL);
    s = ZwCreateFile(&h, GENERIC_READ | SYNCHRONIZE, &oa, &io, NULL, FILE_ATTRIBUTE_NORMAL, FILE_SHARE_READ, FILE_OPEN,
                     FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE, NULL, 0);
    if (!NT_SUCCESS(s)) return s;
    s = ZwQueryInformationFile(h, &io, &fsi, sizeof fsi, FileStandardInformation);
    if (NT_SUCCESS(s) && (fsi.EndOfFile.QuadPart < 0x100 || fsi.EndOfFile.QuadPart > 0x100000)) s = STATUS_INVALID_IMAGE_FORMAT;
    if (NT_SUCCESS(s)) {
        *len = fsi.EndOfFile.LowPart;
        *buf = (UCHAR *)ExAllocatePool2(POOL_FLAG_PAGED, *len, 'UPGR');
        if (!*buf) s = STATUS_INSUFFICIENT_RESOURCES;
        else if (!NT_SUCCESS(s = ZwReadFile(h, NULL, NULL, NULL, &io, *buf, *len, NULL, NULL))) { ExFreePool(*buf); *buf = NULL; }
    }
    ZwClose(h);
    return s;
}

/* Loads and checks size + sha256 (pinned in RuanGmuBoard.h / the stock vendor_a files). Caller frees. */
static UCHAR *Firmware(PCWSTR path, const char *name, ULONG want, const char *sha, ULONG *len)
{
    UCHAR *b = NULL; NTSTATUS s = LoadFile(path, &b, len);
    if (!NT_SUCCESS(s)) { Say("  firmware %s: open/read failed %08lX", name, s); return NULL; }
    if (*len != want || !ruan_sha256_matches_hex(b, *len, sha)) {
        Say("  firmware %s: %lu bytes, wanted %lu with sha256 %.16s...: refused", name, *len, want, sha);
        ExFreePool(b);
        return NULL;
    }
    Say("  firmware %s: %lu bytes, sha256 ok", name, *len);
    return b;
}
#define SQE_SHA "c5588585641edb47176d86d9b1e5d1db91ede0fd23589ff5203c7c86dd880df7"   /* stock vendor_a a710_sqe.fw [M] */
#define ZAP_SHA "21c5a569cecfb09a00bc86cf1a6e6cd008893596065ad2d3a5ba802c855cca12"   /* stock vendor_a a710_zap.mbn [M] */
#define ZAP_BYTES 12088u

/* ======================================== step 1: probe (read-only) ======================================== */
static BOOLEAN Step1Probe(VOID)
{
    struct gpb_io io = {NULL, Rd, Wr, StageCb, DelayCb};
    Say("step 1 probe: gated reads only (gpb_run mode 1) [M]");
    gpb_run(&io, 1, (1u << GPB_WINDOWS) - 1, &gr);
    Say("  gcc %s cfg_ahb %08x memnoc %08x snoc_dvm %08x ddrss_axi %08x gpll0_vote %08x", gpb_state_text(gr.gcc), gr.cfg_ahb,
        gr.memnoc, gr.dvm, gr.axi, gr.pll_vote);
    if (gr.cc != GPB_DONE) Say("  GPUCC not read (%s): gcc_gpu_cfg_ahb_clk is disabled; an unclocked GPUCC read can reset the SoC",
                               gpb_state_text(gr.cc));
    else Say("  gpucc cx_gdscr %08x cx_hw %08x gx_gdscr %08x ahb %08x smmu_vote %08x cx_gmu %08x", gr.cx_gdscr, gr.cx_hwctrl,
             gr.gx_gdscr, gr.cc_ahb, gr.cc_smmu, gr.cc_gmu);
    Say("  smmu %s (why %u) id0 %08x id1 %08x; gpu block %s rbbm_status %08x", gpb_state_text(gr.smmu), gr.smmu_why, gr.id0,
        gr.id1, gpb_state_text(gr.gpu), gr.rbbm_status);
    Say("  chip id: gen7 has no chip-id register; Adreno 710 = 0x07010000 from KGSL/DT, written to GMU_GENERAL_10 in step 3");
    if (gr.io_error) { Say("step 1 FAILED: read error"); return FALSE; }
    Say("step 1 ok");
    return TRUE;
}

/* ======================================== step 2: power (CX + GMU clocks) ======================================== */
/* clk_rcg2 update on a root that may be off (RuanGpuPower.c rcg_set) [M] */
static int RcgSet(uint32_t cmd_off, uint32_t cfg, unsigned *valid, uint32_t *old)
{
    uint32_t cmd = R(W_GPUCC, cmd_off), v = R(W_GPUCC, cmd_off + 4), last = 0; int rc;
    if ((v & RCG_CFG_MASK) == cfg) return 0;
    if (!*valid) *old = v, *valid = 1;
    if (Wr(NULL, W_GPUCC, cmd_off, cmd | RCG_ROOT_EN)) return -1;
    if (Poll(W_GPUCC, cmd_off, RCG_ROOT_OFF, 0, 500, 1, &last)) return 2;
    if (Wr(NULL, W_GPUCC, cmd_off + 4, (v & ~RCG_CFG_MASK) | cfg)) return -1;
    if (Wr(NULL, W_GPUCC, cmd_off, cmd | RCG_ROOT_EN | RCG_UPDATE)) return -1;
    rc = Poll(W_GPUCC, cmd_off, RCG_UPDATE, 0, 500, 1, &last) ? 3 : 0;
    if (!(cmd & RCG_ROOT_EN)) (void)Wr(NULL, W_GPUCC, cmd_off, last & ~(RCG_ROOT_EN | RCG_UPDATE));
    return rc;
}

/* SMMU survey (RuanGpuPower.c smmu_survey) + choice of two free banks and slots, one for the GMU (SID 5), one for the GPU (SID 0) */
static uint32_t CbOff(uint32_t id1, unsigned bank)
{
    const uint32_t page = (id1 & (1u << 31)) ? 0x10000u : 0x1000u;
    return page * ((2u << ((id1 >> 28) & 7u)) + bank);
}
static BOOLEAN SmrOverlap(uint32_t smr, uint32_t id, uint32_t mask)   /* [L] arm-smmu: two entries match a common stream */
{
    return (smr & GPB_SMMU_SMR_VALID) && !(((smr ^ id) & 0x7fffu) & ~(((smr >> 16) & 0x7fffu) | mask));
}
static BOOLEAN SmmuSurvey(VOID)
{
    uint32_t id1 = R(W_SMMU, GPB_SMMU_ID1), smr[SMMU_HLOS], s2cr[SMMU_HLOS], sctlr[SMMU_HLOS]; unsigned n, i, banks;
    Say("  smmu survey: id0 %08x id1 %08x scr0 %08x", R(W_SMMU, GPB_SMMU_ID0), id1, R(W_SMMU, GPB_SMMU_SCR0));
    banks = (id1 & 0xffu) < SMMU_HLOS ? (id1 & 0xffu) : SMMU_HLOS;
    for (i = 0; i < SMMU_HLOS; i++) { smr[i] = R(W_SMMU, GPB_SMMU_SMR(i)); s2cr[i] = R(W_SMMU, GPB_SMMU_S2CR(i)); sctlr[i] = 1; }
    for (n = 0; n < banks; n++) {
        const uint32_t cb = CbOff(id1, n);
        if (cb + 0x1000u > win[W_SMMU].len) break;
        sctlr[n] = R(W_SMMU, cb + CB_SCTLR);
        Say("  smmu cb%u @%05x cbar %08x sctlr %08x ttbr0 %08x%08x tcr %08x | smr%u %08x s2cr %08x", n, cb, R(W_SMMU, 0x1000u + 4u * n),
            sctlr[n], R(W_SMMU, cb + CB_TTBR0_HI), R(W_SMMU, cb + CB_TTBR0_LO), R(W_SMMU, cb + CB_TCR), n, smr[n], s2cr[n]);
    }
    for (i = 0; i < SMMU_HLOS; i++)
        if (SmrOverlap(smr[i], RUAN_SMMU_SID_GPU, RUAN_SMMU_SID_GMU_MASK) || SmrOverlap(smr[i], RUAN_SMMU_SID_GMU, RUAN_SMMU_SID_GMU_MASK)) {
            Say("  smmu: SMR%u %08x already matches SID 0 or 5: someone routes the GPU/GMU streams, not touching", i, smr[i]);
            return FALSE;
        }
    for (n = 1; n < banks; n++) {   /* bank 0 stays unused, as macOS */
        BOOLEAN used = (sctlr[n] & 1u) != 0;
        for (i = 0; i < SMMU_HLOS; i++)
            if ((smr[i] & GPB_SMMU_SMR_VALID) && ((s2cr[i] >> 16) & 3u) == 0 && (s2cr[i] & 0xffu) == n) used = TRUE;
        if (used) continue;
        if (gmuBank == ~0u) gmuBank = n; else if (gpuBank == ~0u) gpuBank = n;
    }
    for (i = 0; i < SMMU_HLOS; i++) {
        if ((smr[i] & GPB_SMMU_SMR_VALID) || s2cr[i] != S2CR_FAULT) continue;
        if (gmuSlot == ~0u) gmuSlot = i; else if (gpuSlot == ~0u) gpuSlot = i;
    }
    if (gmuBank == ~0u || gpuBank == ~0u || gmuSlot == ~0u || gpuSlot == ~0u) {
        Say("  smmu: need 2 free banks + 2 free slots, got gmu %d/%d gpu %d/%d", (int)gmuBank, (int)gmuSlot, (int)gpuBank, (int)gpuSlot);
        gmuBank = gmuSlot = gpuBank = gpuSlot = ~0u;
        return FALSE;
    }
    gmuCb = CbOff(id1, gmuBank); gpuCb = CbOff(id1, gpuBank);
    Say("  smmu: GMU (SID 5) -> bank %lu slot %lu, GPU (SID 0) -> bank %lu slot %lu (macOS: GMU bank 1, GPU bank 2 slot 1)",
        gmuBank, gmuSlot, gpuBank, gpuSlot);
    return TRUE;
}

#define SETTLE_US 5000u   /* [W] ms-scale gap after power/clock changes, as the USB-paced macOS runs had */
static BOOLEAN Step2Power(VOID)
{
    struct gpb_io io = {NULL, Rd, Wr, StageCb, DelayCb};
    const uint32_t want = GPB_GCC_GPLL0_GPU | GPB_GCC_GPLL0_DIV_GPU; uint32_t v, vote; unsigned i, fail = 0; int rc;
    Say("step 2 power: gcc_gpu_cfg_ahb, CX GDSC, GPU-CC ahb + smmu vote (gpb_run mode 3) [M][L gdsc-regulator, gcc-parrot]");
    /* GCC + GPUCC only: with the SMMU/GPU windows "unmapped" gpb_run skips its stage-3 SMMU read, which would land right after CX
     * PWR_ON (the macOS boot-time reset). SmmuSurvey below reads the SMMU after the settle delays and the snoc_dvm gate [M][W] */
    gpb_run(&io, 3, (1u << GPB_WIN_GCC_GPU) | (1u << GPB_WIN_GCC_VOTE) | (1u << GPB_WIN_GPUCC), &gr);
    if (gr.powered_cx) owned.cx = 1;
    if (gr.powered_clocks) owned.smmu_clock = 1;
    Say("  cfg_ahb %08x>%08x cx before %08x init %08x after %08x hw %08x tries %u refused %u powered cx %u clocks %u writes %u",
        gr.cfg_ahb, gr.cfg_ahb_after, gr.cx_before, gr.cx_init, gr.cx_after, gr.cx_hwctrl, gr.cx_tries, gr.cx_refused,
        gr.powered_cx, gr.powered_clocks, gr.writes);
    /* settle after the CX GDSC / clock change: macOS's boot-time g3 reset came from an SMMU read microseconds after CX PWR_ON,
     * the same run over USB (ms between accesses) passed [M gpu-dev/README "g3 passed over USB"] */
    Delay(SETTLE_US);
    if (gr.io_error || gr.cc != GPB_DONE || !(gpb_gdsc_on(gr.cx_gdscr) || gpb_gdsc_on(gr.cx_hwctrl))) {
        Say("step 2 FAILED: CX is not on (cc %s, io error %d)", gpb_state_text(gr.cc), gr.io_error);
        return FALSE;
    }
    /* CX was already on (not by us): gpb_run skips the two clocks; enable them here [G: macOS only does it after its own CX-up] */
    v = R(W_GPUCC, GPB_CC_AHB_CLK);   /* BRANCH_HALT_DELAY: no status to poll [L gpucc-parrot.c] */
    if (!(v & GPB_CBCR_ENABLE)) { if (Wr(NULL, W_GPUCC, GPB_CC_AHB_CLK, v | GPB_CBCR_ENABLE)) return FALSE; Delay(GPB_BRANCH_HALT_DELAY_US); }
    v = R(W_GPUCC, GPB_CC_SMMU_VOTE_CLK);
    if (!(v & GPB_CBCR_ENABLE) && Wr(NULL, W_GPUCC, GPB_CC_SMMU_VOTE_CLK, v | GPB_CBCR_ENABLE)) return FALSE;
    if (Poll(W_GPUCC, GPB_CC_SMMU_VOTE_CLK, GPB_CBCR_CLK_OFF, 0, 50, 10, &v)) { Say("step 2 FAILED: smmu vote clock stays off (%08x)", v); return FALSE; }
    Say("  s2a: GPLL0 GPU votes (GCC 0x162000 bits 15/16) [M][L]");
    vote = R(W_VOTE, GPB_GCC_PLL_VOTE);
    if ((vote & want) != want) {
        owned.vote_bits |= want & ~vote;
        if (Wr(NULL, W_VOTE, GPB_GCC_PLL_VOTE, vote | want)) return FALSE;
        Delay(GPB_BRANCH_HALT_DELAY_US);
    }
    Say("  s2a: gmu_clk_src 200 MHz, hub_clk_src 150 MHz (GPLL0_DIV; RCG 0x9318/0x93ec) [M][L gpucc-parrot.c, KGSL GMU_FREQ_MIN]");
    rc = RcgSet(CC_GMU_RCG, RUAN_GMU_RCG_CFG, &owned.gmu_cfg_valid, &owned.gmu_cfg_old);
    if (!rc) rc = RcgSet(CC_HUB_RCG, RUAN_HUB_RCG_CFG, &owned.hub_cfg_valid, &owned.hub_cfg_old);
    if (rc) { Say("step 2 FAILED: RCG rc %d (gmu cfg %08x hub cfg %08x)", rc, R(W_GPUCC, CC_GMU_RCG + 4), R(W_GPUCC, CC_HUB_RCG + 4)); return FALSE; }
    Say("  s2a: GMU branches cx_gmu (+0xf0 sleep bits) cxo hub_cx_int hub_aon [M][L gpucc-parrot.c]");
    for (i = 0; i < 4; i++) {
        const uint32_t set = GPB_CBCR_ENABLE | (i == 0 ? 0xf0u : 0u);
        v = R(W_GPUCC, s2a_branch[i]);
        if ((v & set) != set) {
            if (!(v & GPB_CBCR_ENABLE)) owned.branch_mask |= 1u << i;
            if (Wr(NULL, W_GPUCC, s2a_branch[i], v | set)) return FALSE;
        }
        if (Poll(W_GPUCC, s2a_branch[i], GPB_CBCR_CLK_OFF, 0, 500, 1, &v)) fail |= 1u << i;
        Say("  branch +%x = %08x", s2a_branch[i], v);
    }
    if (fail & 7u) { Say("step 2 FAILED: GMU clock(s) %x did not start (hub_aon is optional)", fail); return FALSE; }
    Delay(SETTLE_US);   /* settle after the GMU clocks start, before the first GMU/RSCC/SMMU read [M timing lesson, see above] */
    /* SMMU access: CX, the smmu vote clock, cx_gmu, hub_cx_int (checked above) and gcc snoc_dvm, the full gate of macOS g3 and
     * RuanGpuPowerBoard.h stage 3 [M]. G0 read snoc_dvm 80000001 (CLK_OFF) with CX off; macOS read 00000001 after CX up. */
    v = R(W_GCC, GPB_GCC_GPU_SNOC_DVM_GFX);
    Say("  smmu clocks: vote %08x cx_gmu %08x hub %08x snoc_dvm %08x", R(W_GPUCC, GPB_CC_SMMU_VOTE_CLK),
        R(W_GPUCC, GPB_CC_CX_GMU_CLK), R(W_GPUCC, GPB_CC_HUB_CX_INT_CLK), v);
    if (!gpb_clock_on(v)) { Say("step 2 FAILED: gcc snoc_dvm reads CLK_OFF: GMU/SMMU not read (macOS g3 gate)"); return FALSE; }
    Say("  reading GMU state (read-only; the GMU stays in reset) [M]");
    Say("  gmu sysreset %08x boot %08x fwinit %08x cm3cfg %08x hfi %08x rpmh %08x aoirq %08x rsc_status0 %08x",
        R(W_GMU, GMU_REG(0x1f800)), R(W_GMU, GMU_REG(0x1f801)), R(W_GMU, GMU_REG(0x1f81c)), R(W_GMU, GMU_REG(0x1f82d)),
        R(W_GMU, GMU_REG(0x1f980)), R(W_GMU, GMU_REG(0x1f8ec)), R(W_GMU, GMU_REG(0x23b05)), R(W_RSCC, 0x4 * 4));
    Say("  reading the GPU SMMU (read-only) [M]");
    if (!SmmuSurvey()) { Say("step 2 FAILED: SMMU survey refused"); return FALSE; }
    Say("step 2 ok: CX + GMU clocks on, GMU and SMMU readable");
    return TRUE;
}

/* ======================================== step 3: GMU boot + GX on ======================================== */
static int HfiNotify(void *c) { UNREFERENCED_PARAMETER(c); __dsb(_ARM64_BARRIER_SY); return Wr(NULL, W_GMU, GMU_REG(RUAN_GMU_HOST2GMU_INTR_SET), 1u); }
static int HfiWait(void *c) { UNREFERENCED_PARAMETER(c); Delay(100); return 0; }

static uint32_t smmuBadOff, smmuBadWant, smmuBadGot;
static int SmmuWr(uint32_t off, uint32_t v, BOOLEAN superset)   /* write + read back: a hypervisor that owns the SMMU drops writes */
{
    uint32_t rb = 0;
    if (Wr(NULL, W_SMMU, off, v) || Rd(NULL, W_SMMU, off, &rb)) return -1;
    if (rb == v || (superset && (rb & v) == v)) return 0;
    if (!smmuBadOff) smmuBadOff = off, smmuBadWant = v, smmuBadGot = rb;
    return 1;
}
static BOOLEAN TlbSync(ULONG cb)   /* TRUE when TLBSTATUS cleared; a timeout is logged (it was ignored before 1.0.0.5) */
{
    uint32_t s = 0;
    (void)Wr(NULL, W_SMMU, cb + CB_TLBIASID, 0);   /* 1.0.0.6: also by ASID (the GPU context uses ASID 0), as Linux does for stage 1 */
    (void)Wr(NULL, W_SMMU, cb + CB_TLBIALL, 0);
    (void)Wr(NULL, W_SMMU, cb + CB_TLBSYNC, 0);
    if (Poll(W_SMMU, cb + CB_TLBSTATUS, 1u, 0u, 1000, 1, &s)) { Say("  smmu cb @%05x TLB sync timeout (status %08x)", cb, s); return FALSE; }
    return TRUE;
}
/* arm-smmu order: CBA2R, CBAR, TCR2, TTBR0, TCR, MAIR, FSR clear, SCTLR, TLB sync, S2CR, SMR last [M][L arm-smmu] */
static BOOLEAN SmmuContext(ULONG bank, ULONG slot, ULONG cb, ULONGLONG ttbr0, uint32_t sid, const char *who)
{
    int bad = 0;
    if ((R(W_SMMU, GPB_SMMU_SMR(slot)) & GPB_SMMU_SMR_VALID) || R(W_SMMU, GPB_SMMU_S2CR(slot)) != S2CR_FAULT || (R(W_SMMU, cb + CB_SCTLR) & 1u)) {
        Say("  smmu %s: slot %lu / bank %lu in use now, not touched", who, slot, bank);
        return FALSE;
    }
    smmuBadOff = 0;
    Say("  smmu %s: bank %lu slot %lu ttbr0 %016I64x sid %u mask 0x400", who, bank, slot, ttbr0, sid);
    bad |= SmmuWr(0x1800u + 4u * bank, 1u, FALSE);                                  /* CBA2R.VA64 */
    bad |= SmmuWr(0x1000u + 4u * bank, (1u << 16) | (3u << 8) | (0xfu << 12), FALSE);   /* CBAR 0x1f300: S1, NSH, WB */
    bad |= SmmuWr(cb + CB_TCR2, RUAN_SMMU_TCR2, TRUE);                               /* PASize 40 bits (hardware adds bits) */
    bad |= SmmuWr(cb + CB_TTBR0_LO, (uint32_t)ttbr0, FALSE);
    bad |= SmmuWr(cb + CB_TTBR0_HI, (uint32_t)(ttbr0 >> 32), FALSE);
    bad |= SmmuWr(cb + CB_TCR, RUAN_SMMU_TCR, FALSE);                                /* T0SZ 32, NC walks, 4K, EPD1 */
    bad |= SmmuWr(cb + CB_MAIR0, RUAN_SMMU_MAIR0, FALSE);
    bad |= SmmuWr(cb + CB_MAIR1, 0u, FALSE);
    (void)Wr(NULL, W_SMMU, cb + CB_FSR, 0xffffffffu);
    bad |= SmmuWr(cb + CB_SCTLR, 0x27u, FALSE);                                      /* M TRE AFE CFRE, no CFIE */
    TlbSync(cb);
    bad |= SmmuWr(GPB_SMMU_S2CR(slot), bank, FALSE);
    bad |= SmmuWr(GPB_SMMU_SMR(slot), GPB_SMMU_SMR_VALID | (RUAN_SMMU_SID_GMU_MASK << 16) | sid, FALSE);
    if (bad) {   /* never torn down: macOS froze writing CBAR 0, and disabling a bank faults under Gunyah [M] */
        Say("  smmu %s REFUSED: +%x wrote %08x read %08x (bad %d); left as is", who, smmuBadOff, smmuBadWant, smmuBadGot, bad);
        return FALSE;
    }
    return TRUE;
}
static VOID SmmuFault(ULONG cb, const char *who)
{
    Say("  smmu %s fsr %08x far %08x%08x fsynr0 %08x", who, R(W_SMMU, cb + CB_FSR), R(W_SMMU, cb + CB_FAR_HI), R(W_SMMU, cb + CB_FAR_LO),
        R(W_SMMU, cb + CB_FSYNR0));
}

/* AOP cmd-db (RuanGpuPower.c ruan_build_hfi_tables) [M][L cmd-db.c layout]. FALSE when cmd-db or a rail is missing: no
 * made-up votes [W: macOS falls back to constant votes there, never needed on ruan] */
struct cmddb_res {uint32_t address, length; uint8_t aux[32]; int found;};
static int ArcVote(const struct cmddb_res *pri, const struct cmddb_res *sec, uint32_t lvl, uint32_t *vote)   /* ruan_arc_vote [M][L a6xx_gmu.c] */
{
    uint32_t p, s = 0;
    if (!pri->found || !pri->length || (pri->length & 1)) return 0;
    for (p = 0; p < pri->length / 2; p++) if ((uint32_t)(pri->aux[2 * p] | pri->aux[2 * p + 1] << 8) >= lvl) break;
    if (p >= pri->length / 2) p = pri->length / 2 - 1;
    if (sec->found && sec->length >= 2) {
        for (s = 0; s < sec->length / 2; s++) if ((uint32_t)(sec->aux[2 * s] | sec->aux[2 * s + 1] << 8) >= lvl) break;
        if (s >= sec->length / 2) s = sec->length / 2 - 1;
    }
    *vote = ((uint32_t)(pri->aux[2 * p] | pri->aux[2 * p + 1] << 8) << 16) | (s << 8) | p;
    return 1;
}
static BOOLEAN HfiTables(uint32_t *perf, uint32_t *bw)
{
    static const char *const names[7] = {"gfx.lvl", "mx.lvl", "cx.lvl", "SH0", "MC0", "ACV", "SH2"};
    struct cmddb_res res[7]; PHYSICAL_ADDRESS pa; PUCHAR c; uint32_t gpuVote = 0, gmuVote = 0, slave, i, n, b;
    const uint32_t corner = 256, khz = 734000;   /* RPMh NOM = 734 MHz: the macOS default since rbu124u [M][L DT gpu-pwrlevels] */
    RtlZeroMemory(res, sizeof res); RtlZeroMemory(perf, 58 * 4); RtlZeroMemory(bw, 159 * 4);
    pa.QuadPart = (LONGLONG)PA_CMDDB;
    c = (PUCHAR)MmMapIoSpaceEx(pa, CMDDB_LEN, PAGE_READONLY | PAGE_NOCACHE);
    if (!c) { Say("  cmd-db map failed"); return FALSE; }
    if (READ_REGISTER_ULONG((volatile ULONG *)(c + 4)) != 0x0c0330dbu) {
        Say("  cmd-db magic %08x != 0c0330db: no rail votes, GX not powered", READ_REGISTER_ULONG((volatile ULONG *)(c + 4)));
        MmUnmapIoSpace(c, CMDDB_LEN);
        return FALSE;
    }
    for (slave = 0; slave < 8; slave++) {
        const uint32_t h0 = READ_REGISTER_ULONG((volatile ULONG *)(c + 8 + 16 * slave)), h1 = READ_REGISTER_ULONG((volatile ULONG *)(c + 12 + 16 * slave));
        const uint32_t rec = 144 + (h0 >> 16), aux = 144 + (h1 & 0xffff), cnt = h1 >> 16;
        if (!(h0 & 0xffff)) break;
        if (cnt > 4096 || rec + cnt * 24 > CMDDB_LEN) break;
        for (i = 0; i < cnt; i++) {
            const uint32_t r0 = READ_REGISTER_ULONG((volatile ULONG *)(c + rec + i * 24)), r1 = READ_REGISTER_ULONG((volatile ULONG *)(c + rec + i * 24 + 4));
            const uint32_t addr = READ_REGISTER_ULONG((volatile ULONG *)(c + rec + i * 24 + 16)), ra = READ_REGISTER_ULONG((volatile ULONG *)(c + rec + i * 24 + 20));
            for (n = 0; n < 7; n++) {
                uint32_t lo = 0, hi = 0, k;
                for (k = 0; k < 8 && names[n][k]; k++) { if (k < 4) lo |= (uint32_t)(UCHAR)names[n][k] << (8 * k); else hi |= (uint32_t)(UCHAR)names[n][k] << (8 * (k - 4)); }
                if (res[n].found || r0 != lo || r1 != hi) continue;
                res[n].found = 1; res[n].address = addr; res[n].length = (ra & 0xffff) > 32 ? 32 : (ra & 0xffff);
                if (aux + (ra >> 16) + res[n].length > CMDDB_LEN) { res[n].found = 0; continue; }
                for (b = 0; b < res[n].length; b++) res[n].aux[b] = READ_REGISTER_UCHAR(c + aux + (ra >> 16) + b);
            }
        }
    }
    MmUnmapIoSpace(c, CMDDB_LEN);
    if (!ArcVote(&res[0], &res[1], corner, &gpuVote) || !ArcVote(&res[2], &res[1], 48, &gmuVote) || !res[3].found || !res[4].found || !res[5].found) {
        Say("  cmd-db: a resource is missing (gfx %d mx %d cx %d SH0 %d MC0 %d ACV %d)", res[0].found, res[1].found, res[2].found,
            res[3].found, res[4].found, res[5].found);
        return FALSE;
    }
    Say("  cmd-db ok: gpu vote %08x (corner %u) gmu vote %08x sh0 %05x mc0 %05x acv %05x sh2 %05x (found %d)", gpuVote, corner, gmuVote,
        res[3].address, res[4].address, res[5].address, res[6].address, res[6].found);
    perf[0] = 2; perf[1] = 2;                                        /* gpu/gmu level count: off + one active level [M] */
    perf[2] = 0; perf[3] = 0xffffffffu; perf[4] = 0;
    perf[5] = gpuVote; perf[6] = 0xffffffffu; perf[7] = khz;
    perf[50] = 0; perf[51] = 0; perf[52] = gmuVote; perf[53] = 200000;
    bw[0] = 2; bw[1] = 1; bw[2] = 3; bw[3] = 1; bw[4] = 1u << 2;     /* off + active; 1 CNOC, 3 DDR (SH0 MC0 ACV) [M] */
    bw[5] = res[6].found ? res[6].address : 0x50000u;               /* CNOC: SH2, else macOS's fallback address [M][G] */
    bw[11] = 0x40000000u; bw[17] = 0x60000001u;
    bw[23] = res[3].address; bw[24] = res[4].address; bw[25] = res[5].address;
    bw[31] = 0; bw[32] = 0; bw[33] = 0x40000000u;
    bw[39] = 0x60000001u; bw[40] = 0x60000001u; bw[41] = 0x60000008u;   /* ACV_APPS BIT(3) */
    return TRUE;
}

static BOOLEAN HfiMsg(unsigned id, const uint32_t *p, size_t n, const char *what)
{
    uint32_t out[16]; size_t cnt = 0; uint32_t err = 0;
    AdrenoHfiStatus s;
    Say("  HFI %u %s (%u words)", id, what, (unsigned)n);
    s = AdrenoHfiExchange(&hfi, id, p, n, 500, HfiWait, out, 16, &cnt, &err);
    if (s != AdrenoHfiSuccess) { Say("  HFI %u %s FAILED: status %d fw error %u (skipped %u)", id, what, (int)s, err, hfi.skipped); return FALSE; }
    return TRUE;
}

static BOOLEAN Step3Gmu(VOID)
{
    UCHAR *fw = NULL; ULONG fwLen = 0; size_t o; uint32_t h[4], v, i; BOOLEAN ok = FALSE; int n; unsigned polls;
    uint32_t perf[58], bw[159];
    Say("step 3 gmu: firmware, SMMU stream 5, cold boot, HFI, GX on [M][L adreno_gen7_gmu.c]");
    fw = Firmware(L"\\SystemRoot\\System32\\drivers\\ruangpu\\gmu_gen70000.bin", RUAN_GMU_FW, RUAN_GMU_FW_BYTES, RUAN_GMU_FW_SHA256, &fwLen);
    if (!fw) goto out;
    /* pass 1: every block must fit the gen7 GMU VA map before anything is written (RuanGpuPower.c s2b_tcm) */
    for (o = 0; o + 16 <= fwLen;) {
        RtlCopyMemory(h, fw + o, 16); o += 16;
        if (h[1] > fwLen - o) { Say("  firmware block runs past the end"); goto out; }
        if (h[1]) {
            const BOOLEAN itcm = h[0] < TCM_BYTES && h[0] + h[1] <= TCM_BYTES, dtcm = h[0] >= GMU_VA_DTCM && h[0] + h[1] <= GMU_VA_DTCM + TCM_BYTES;
            const BOOLEAN ddr = (h[0] >= TCM_BYTES && h[0] + h[1] <= GMU_VA_CACHE_END) || h[0] >= GMU_VA_NONCACHED;
            if (!(((itcm || dtcm) && !(h[1] & 3)) || ddr)) { Say("  firmware block %08x+%x outside the gen7 GMU map", h[0], h[1]); goto out; }
        }
        o += h[1];
    }
    v = R(W_GMU, GMU_REG(0x1f800));
    if (v != 1) { Say("step 3 FAILED: CM3_SYSRESET = %08x, not 1: the GMU already ran this boot (reboot first)", v); goto out; }
    Say("  TCM write + read back (GMU held in reset)");
    for (n = 0; n < 2; n++) {
        unsigned bad = 0;
        for (o = 0; o + 16 <= fwLen;) {
            RtlCopyMemory(h, fw + o, 16); o += 16;
            if (h[1] && !(h[1] & 3) && ((h[0] < TCM_BYTES && h[0] + h[1] <= TCM_BYTES) || (h[0] >= GMU_VA_DTCM && h[0] + h[1] <= GMU_VA_DTCM + TCM_BYTES))) {
                const uint32_t base = h[0] < TCM_BYTES ? TCM_ITCM_OFF + h[0] : TCM_DTCM_OFF + (h[0] - GMU_VA_DTCM);
                for (i = 0; i < h[1]; i += 4) {
                    uint32_t want; RtlCopyMemory(&want, fw + o + i, 4);
                    if (!n) { if (Wr(NULL, W_GMU, base + i, want)) goto out; }
                    else if (R(W_GMU, base + i) != want) bad++;
                }
            }
            o += h[1];
        }
        if (n && bad) { Say("step 3 FAILED: %u TCM words read back wrong", bad); goto out; }
    }
    if (!PoolAlloc()) { Say("step 3 FAILED: no %u KiB contiguous memory", POOL_BYTES / 1024); goto out; }
    Say("  DMA pool %016I64x + %x (write-combined, never freed)", poolPa, POOL_BYTES);
    if (ruan_pt_init(&gmuPt, pool, poolPa, POOL_GMU_BYTES)) { Say("step 3 FAILED: GMU page-table pool"); goto out; }
    n = ruan_gmu_layout(&gmuPt, fw, fwLen, gmuReg);
    if (n < 0) { Say("step 3 FAILED: GMU regions do not fit the pool"); goto out; }
    gmuRegions = (unsigned)n;
    for (o = 0; o + 16 <= fwLen;) {   /* the DDR blocks (code at GMU VA 0x4000) into their regions */
        RtlCopyMemory(h, fw + o, 16); o += 16;
        if (h[1] && !ruan_gmu_va_in_tcm(h[0])) {
            uint8_t *dst = ruan_gmu_cpu(&gmuPt, gmuReg, gmuRegions, h[0], h[1]);
            if (!dst) { Say("step 3 FAILED: no region for block %08x+%x", h[0], h[1]); goto out; }
            RtlCopyMemory(dst, fw + o, h[1]);
        }
        o += h[1];
    }
    {
        uint8_t *q = ruan_gmu_cpu(&gmuPt, gmuReg, gmuRegions, RUAN_GMU_HFI_VA, RUAN_GMU_HFI_BYTES);
        if (!q || AdrenoHfiInitializeStopped(&hfi, (volatile uint32_t *)(void *)q, RUAN_GMU_HFI_BYTES, RUAN_GMU_HFI_VA, NULL, HfiNotify) != AdrenoHfiSuccess) {
            Say("step 3 FAILED: HFI queue table init"); goto out;
        }
    }
    Say("  %u GMU regions, %u page-table pool pages used", gmuRegions, gmuPt.used);
    __dsb(_ARM64_BARRIER_SY);
    Say("  writing the GMU context (SMMU stream 5) [M]");
    if (!SmmuContext(gmuBank, gmuSlot, gmuCb, gmuPt.pa | (1ull << 48), RUAN_SMMU_SID_GMU, "gmu")) goto out;   /* ASID 1 */
    Say("  GMU register config (KGSL gen7_gmu_register_config) [M][L]");
    {
        static const struct {unsigned w; uint32_t off, v;} cfg[] = {
            {W_GMU, GMU_REG(0x1f8f1), 1}, {W_GMU, GMU_REG(0x1f8f0), 1},               /* FALNEXT_INTF, FAL_INTF */
            {W_CXMISC, 0x39u * 4u, 1},                                               /* TCM retention */
            {W_GMU, GMU_REG(0x1f81c), 0}, {W_GMU, GMU_REG(0x1f801), 2},              /* FW_INIT_RESULT 0, BOOT_CONFIG 2 */
            {W_GMU, GMU_REG(0x1f985), RUAN_GMU_HFI_VA}, {W_GMU, GMU_REG(0x1f984), 1},   /* HFI_QTBL_ADDR, HFI_QTBL_INFO */
            {W_GMU, GMU_REG(0x23b11), (1u << 31) | (0x32u << 18) | 0x8a0u},          /* AHB_FENCE_RANGE_0 */
            {W_GMU, GMU_REG(0x1f82d), 0x4052},                                       /* CM3_CFG reset value */
            {W_GPU, 0x3c45u * 4u, 0},                                                /* GBIF_HALT clear (CX side) */
            {W_GMU, GMU_REG(0x1f9ce), 0}, {W_GMU, GMU_REG(0x1f9cf), RUAN_A710_CHIPID_GMU},   /* GENERAL_9, GENERAL_10 = chip id */
            {W_GMU, GMU_REG(0x1f9cd), (RUAN_GMU_LOG_VA & 0xfffff000u) | (RUAN_GMU_LOG_BYTES / 4096u - 1u)},   /* GENERAL_8 log */
            {W_GMU, GMU_REG(0x1f40f), 1}, {W_GMU, GMU_REG(0x1f400), 1}, {W_GMU, GMU_REG(0x1f401), 1}};        /* SYS_BUS/ICACHE/DCACHE */
        for (i = 0; i < ARRAYSIZE(cfg); i++) {
            if (!i || cfg[i].w != cfg[i - 1].w) Say("    -> %s +0x%x", win[cfg[i].w].name, cfg[i].off);   /* a reset names the window */
            if (Wr(NULL, cfg[i].w, cfg[i].off, cfg[i].v)) goto out;
        }
    }
    Say("  CM3_SYSRESET 0: the GMU starts; poll FW_INIT_RESULT for 0x100 (100 ms)");
    if (Wr(NULL, W_GMU, GMU_REG(0x1f800), 0)) goto out;
    gmuStarted = TRUE;
    for (polls = 0; polls < 1000 && (R(W_GMU, GMU_REG(0x1f81c)) & 0x1ffu) != 0x100u; polls++) Delay(100);
    v = R(W_GMU, GMU_REG(0x1f81c));
    Say("  fw_init %08x after %u polls", v, polls);
    if ((v & 0x1ffu) != 0x100u) { Say("step 3 FAILED: GMU did not report FW_INIT"); SmmuFault(gmuCb, "gmu"); goto out; }
    Say("  PDC + RSC microcode (gen7_load_pdc_ucode / gen7_load_rsc_ucode) [M][L]");
    {
        static const struct {unsigned w; uint32_t dw, v;} rsc[] = {
            {W_PDC, 0x1148, 0}, {W_PDC, 0x1140, 0x80000001u},
            {W_RSCC, 0x4, 1u << 24}, {W_RSCC, 0xb, 1}, {W_RSCC, 0xe, 0}, {W_RSCC, 0xd, 0}, {W_RSCC, 0x10, 0}, {W_RSCC, 0xf, 0},
            {W_RSCC, 0x12, 0x80000000u}, {W_RSCC, 0x11, 0}, {W_RSCC, 0x100, 0}, {W_RSCC, 0x8, 0x4520}, {W_RSCC, 0x9, 0x4510},
            {W_RSCC, 0xa, 0x4514}, {W_RSCC, 0x180, 0xeaaae5a0u}, {W_RSCC, 0x181, 0xe1a1ebabu}, {W_RSCC, 0x182, 0xa2e0a581u},
            {W_RSCC, 0x183, 0xecac82e2u}, {W_RSCC, 0x184, 0x0020edadu}};
        for (i = 0; i < ARRAYSIZE(rsc); i++) {
            if (!i || rsc[i].w != rsc[i - 1].w) Say("    -> %s +0x%x", win[rsc[i].w].name, rsc[i].dw * 4u);
            if (Wr(NULL, rsc[i].w, rsc[i].dw * 4u, rsc[i].v)) goto out;
        }
    }
    Say("  HFI_CTRL_INIT 1, poll HFI_CTRL_STATUS bit 0");
    if (Wr(NULL, W_GMU, GMU_REG(0x1f986), 1)) goto out;
    if (Poll(W_GMU, GMU_REG(0x1f980), 1u, 1u, 1000, 100, &v)) { Say("step 3 FAILED: HFI not ready (%08x)", v); SmmuFault(gmuCb, "gmu"); goto out; }
    Say("  GMU up, HFI ready (%08x)", v);
    SmmuFault(gmuCb, "gmu");   /* info only: macOS rbu7 showed fsr 00000400 here with HFI working [M] */
    if (step3Part == 1) { Say("step 3 ok (Step3Part 1): GMU firmware runs, HFI ready; no rail votes, GX not requested"); ok = TRUE; goto out; }
    Say("  reading cmd-db for the rail votes");
    if (!HfiTables(perf, bw)) { Say("step 3 FAILED: no HFI tables"); goto out; }
    if (!HfiMsg(4, perf, 58, "PERF_TBL") || !HfiMsg(3, bw, 159, "BW_TBL")) goto out;
    { const uint32_t z = 0; if (!HfiMsg(14, &z, 1, "CORE_FW_START")) goto out; }
    { static const uint32_t vote[3] = {1, 1, 1}; if (!HfiMsg(30, vote, 3, "GX_BW_PERF_VOTE")) goto out; }
    Say("  GMU interrupts: clear, unmask bit 23; OOB GPU SET (HOST2GMU bit 30), poll ack bit 31 (0.5 s)");
    if (Wr(NULL, W_GMU, GMU_REG(RUAN_GMU_GMU2HOST_INTR_CLR), ~0u)) goto out;
    (void)Wr(NULL, W_GMU, GMU_REG(0x23b04u), ~0u);   /* AO_HOST_INTERRUPT_CLR */
    if (Wr(NULL, W_GMU, GMU_REG(RUAN_GMU_GMU2HOST_INTR_MASK), ~(1u << 23))) goto out;
    Say("  gx_gdscr before %08x pwr %08x", R(W_GPUCC, GPB_CC_GX_GDSCR), R(W_GMU, GMU_REG(0x1f8d0)));
    if (Wr(NULL, W_GMU, GMU_REG(RUAN_GMU_HOST2GMU_INTR_SET), RUAN_OOB_GPU_SET_REQUEST)) goto out;
    if (Poll(W_GMU, GMU_REG(RUAN_GMU_GMU2HOST_INTR_INFO), RUAN_OOB_GPU_SET_ACK, RUAN_OOB_GPU_SET_ACK, 50000, 10, &v)) {
        Say("step 3 FAILED: OOB GPU SET not acked (info %08x)", v); goto out;
    }
    (void)Wr(NULL, W_GMU, GMU_REG(RUAN_GMU_GMU2HOST_INTR_CLR), RUAN_OOB_GPU_SET_ACK);
    if (!HfiMsg(10, NULL, 0, "START")) goto out;
    Say("  SPTPRAC on (0x1f8c3 = 1), poll GX power status, AHB fence");
    if (Wr(NULL, W_GMU, GMU_REG(0x1f8c3), 1)) goto out;
    if (Poll(W_GMU, GMU_REG(0x1f8d0), 3u, 0u, 50000, 10, &v)) { Say("step 3 FAILED: GX power status %08x", v); goto out; }
    (void)Poll(W_GMU, GMU_REG(0x23b10), ~0u, 0u, 50000, 10, &v);
    gxOn = TRUE;
    Say("  GX on: gx_gdscr %08x; reading RBBM", R(W_GPUCC, GPB_CC_GX_GDSCR));
    Say("  rbbm_status %08x int0 %08x gbif_halt %08x gmu_general10 %08x", R(W_GPU, RUAN_RBBM_STATUS * 4u),
        R(W_GPU, RUAN_RBBM_INT_0_STATUS * 4u), R(W_GPU, RUAN_RBBM_GBIF_HALT * 4u), R(W_GMU, GMU_REG(0x1f9cf)));
    Say("step 3 ok: GMU firmware runs, GX powered");
    ok = TRUE;
out:
    if (fw) ExFreePool(fw);
    return ok;
}

/* ======================================== step 4: CP up + first commands ======================================== */
/* RuanGpuPower.c s3_hw_init (gen7_start values, KGSL gen7_3_0) [M][L adreno_gen7.c gen7_start] */
static BOOLEAN HwInit(VOID)
{
    const uint32_t hbbLo = 14 - 13;   /* highest bank bit 14: what Android KGSL reports on ruan (macOS default) [M]; table says 15 [L] */
    unsigned i;
    (void)Wr(NULL, W_GPU, RUAN_GBIF_HALT * 4u, 0u); (void)R(W_GPU, RUAN_GBIF_HALT * 4u);
    (void)Wr(NULL, W_GPU, RUAN_RBBM_GBIF_HALT * 4u, 0u); (void)R(W_GPU, RUAN_RBBM_GBIF_HALT * 4u);
    for (i = 0; i < RUAN_A710_GBIF_COUNT; i++) if (Wr(NULL, W_GPU, ruan_a710_gbif[i].reg * 4u, ruan_a710_gbif[i].val)) return FALSE;
    (void)Wr(NULL, W_GPU, 0x00e3au * 4u, 0x10240e0u);   /* UCHE_GBIF_GX_CONFIG */
    (void)Wr(NULL, W_GPU, RUAN_RBBM_PERFCTR_GPU_BUSY_MASKED * 4u, 0xffffffffu);
    (void)Wr(NULL, W_GPU, RUAN_UCHE_TRAP_BASE_LO * 4u, 0xfffff000u);
    (void)Wr(NULL, W_GPU, RUAN_UCHE_TRAP_BASE_HI * 4u, 0x0001ffffu);
    (void)Wr(NULL, W_GPU, RUAN_UCHE_WRITE_THRU_BASE_LO * 4u, 0xfffff000u);
    (void)Wr(NULL, W_GPU, RUAN_UCHE_WRITE_THRU_BASE_HI * 4u, 0x0001ffffu);
    (void)Wr(NULL, W_GPU, RUAN_RBBM_SECVID_TSB_CNTL * 4u, 0u);   /* _set_secvid: trusted buffer off */
    (void)Wr(NULL, W_GPU, RUAN_RBBM_SECVID_TSB_TRUSTED_BASE_LO * 4u, 0u);
    (void)Wr(NULL, W_GPU, (RUAN_RBBM_SECVID_TSB_TRUSTED_BASE_LO + 1u) * 4u, 0u);
    (void)Wr(NULL, W_GPU, RUAN_RBBM_SECVID_TSB_TRUSTED_SIZE * 4u, 0u);
    (void)Wr(NULL, W_GPU, RUAN_UCHE_CACHE_WAYS * 4u, 0x800000u);
    (void)Wr(NULL, W_GPU, RUAN_UCHE_CMDQ_CONFIG * 4u, (6u << 16) | (6u << 12) | (9u << 8) | (1u << 3) | (1u << 2) | 2u);
    (void)Wr(NULL, W_GPU, RUAN_RB_NC_MODE_CNTL * 4u, (1u << 11) | (1u << 4) | (hbbLo << 1));
    (void)Wr(NULL, W_GPU, RUAN_TPL1_NC_MODE_CNTL * 4u, hbbLo << 1);
    (void)Wr(NULL, W_GPU, RUAN_SP_NC_MODE_CNTL * 4u, (2u << 4) | (hbbLo << 1));
    (void)Wr(NULL, W_GPU, RUAN_GRAS_NC_MODE_CNTL * 4u, hbbLo << 5);
    (void)Wr(NULL, W_GPU, RUAN_RBBM_NC_MODE_CNTL * 4u, 0u);   /* macrotile 0 = what Turnip assumes [M] */
    (void)Wr(NULL, W_GPU, RUAN_UCHE_MODE_CNTL * 4u, hbbLo << 21);
    (void)Wr(NULL, W_GPU, RUAN_UCHE_CLIENT_PF * 4u, 1u);
    (void)Wr(NULL, W_GPU, RUAN_RB_CMP_DBG_ECO_CNTL * 4u, R(W_GPU, RUAN_RB_CMP_DBG_ECO_CNTL * 4u) | (1u << 11));
    (void)Wr(NULL, W_GPU, RUAN_CP_AHB_CNTL * 4u, 0x1u);
    (void)Wr(NULL, W_GPU, RUAN_RBBM_PERFCTR_CNTL * 4u, 0x1u);
    (void)Wr(NULL, W_GPU, RUAN_RBBM_INTERFACE_HANG_INT_CNTL * 4u, (1u << 30) | (RUAN_A710_HANG_DETECT_CYCLES & 0x0fffffffu));
    if (Wr(NULL, W_GPU, RUAN_CP_PROTECT_CNTL * 4u, RUAN_A710_CP_PROTECT_CNTL_VAL)) return FALSE;
    for (i = 0; i < RUAN_A710_PROTECT_COUNT; i++) if (Wr(NULL, W_GPU, ruan_a710_protect[i].reg * 4u, ruan_a710_protect[i].val)) return FALSE;
    (void)Wr(NULL, W_GPU, RUAN_CP_APRIV_CNTL * 4u, RUAN_BR_APRIV_DEFAULT);
    (void)Wr(NULL, W_GPU, RUAN_CP_BV_APRIV_CNTL * 4u, RUAN_BV_APRIV_DEFAULT);
    for (i = 0; i < RUAN_A710_HWCG_COUNT; i++) if (Wr(NULL, W_GPU, ruan_a710_hwcg[i].reg * 4u, ruan_a710_hwcg[i].val)) return FALSE;
    return TRUE;
}

/* 1.0.0.9 ring writer with wrap (caller holds ringLock or is the only ring user). The ring is RB_DWORDS (CP_RB_CNTL size field 12 =
 * log2 of 4096 qwords = 8192 dwords). Free = (rptr - wptr - 1) mod size; a packet never straddles the end: the tail is filled with one
 * CP_NOP (count = tail - 1) and writing restarts at 0, as KGSL does. Returns the new wptr, or ~0u when the CP has not consumed enough.
 * rptr: READ_REGISTER_ULONG directly (no Say/Rd at DISPATCH). */
static unsigned RingPut(const uint32_t *d, unsigned n)
{
    volatile uint32_t *rb = (volatile uint32_t *)(pool + POOL_RB_OFF); unsigned i, pad = 0, rptr, freeDw;
    rptr = READ_REGISTER_ULONG((volatile ULONG *)(va[W_GPU] + RUAN_CP_RB_RPTR * 4u)) % RB_DWORDS;
    if (wptr + n >= RB_DWORDS) pad = RB_DWORDS - wptr;   /* >= keeps wptr < RB_DWORDS after the write (wptr 0 needs rptr != 0) */
    freeDw = (rptr + RB_DWORDS - wptr - 1) % RB_DWORDS;
    if (n + pad > freeDw) { ringFull++; return ~0u; }
    if (pad) { rb[wptr] = cp_type7_packet(CP_NOP, pad - 1); wptr = 0; ringWraps++; }
    for (i = 0; i < n; i++) rb[wptr + i] = d[i];
    wptr += n;
    __dsb(_ARM64_BARRIER_SY);
    WRITE_REGISTER_ULONG((volatile ULONG *)(va[W_GPU] + RUAN_CP_RB_WPTR * 4u), wptr);
    return wptr;
}
/* Puts n dwords on the ring, kicks CP_RB_WPTR, polls until the CP read pointer reaches them and RBBM is idle (200 ms) */
static BOOLEAN Submit(const uint32_t *d, unsigned n, const char *what)
{
    unsigned polls, w0; uint32_t rptr = 0, rs = 0;
    {   /* ring write under ringLock once WDDM submissions may run (cpReady); before that only this thread uses the ring */
        KIRQL old = PASSIVE_LEVEL; BOOLEAN lk = cpReady;
        if (lk) KeAcquireSpinLock(&ringLock, &old);
        w0 = RingPut(d, n);
        if (lk) KeReleaseSpinLock(&ringLock, old);
        if (w0 == ~0u) { Say("  submit %s: ring full (%u dwords)", what, n); return FALSE; }
        Say("  submit %s: %u dwords, CP_RB_WPTR = %u", what, n, w0);
    }
    for (polls = 0; polls < 2000; polls++) {   /* done when the CP passed w0: later submissions may already have moved wptr on */
        rptr = R(W_GPU, RUAN_CP_RB_RPTR * 4u); rs = R(W_GPU, RUAN_RBBM_STATUS * 4u);
        if (rptr == w0 && !(rs & (1u << 31))) break;
        if (cpReady && rptr != w0 && ((rptr - w0) % RB_DWORDS) < ((wptr - w0) % RB_DWORDS)) break;
        Delay(100);
    }
    Say("  %s: rptr %u/%u rbbm_status %08x int0 %08x cp_hw_fault %08x cp_int %08x (%u polls)", what, rptr, w0, rs,
        R(W_GPU, RUAN_RBBM_INT_0_STATUS * 4u), R(W_GPU, RUAN_CP_HW_FAULT * 4u), R(W_GPU, RUAN_CP_INTERRUPT_STATUS * 4u), polls);
    if (polls >= 2000) { SmmuFault(gpuCb, "gpu"); return FALSE; }
    return TRUE;
}

static BOOLEAN CpProgramAndMeInit(const char *tag)
{
    uint32_t d[16]; unsigned n = 0;
    RtlZeroMemory(pool + POOL_RB_OFF, 0x8000);
    RtlZeroMemory(pool + POOL_MEMPTRS_OFF, 0x1000);
    __dsb(_ARM64_BARRIER_SY);
    (void)Wr(NULL, W_GPU, RUAN_CP_RB_RPTR_ADDR_LO * 4u, GVA_MEMPTRS);
    (void)Wr(NULL, W_GPU, RUAN_CP_RB_RPTR_ADDR_HI * 4u, 0);
    (void)Wr(NULL, W_GPU, RUAN_CP_BV_RB_RPTR_ADDR_LO * 4u, GVA_MEMPTRS + 0x10u);
    (void)Wr(NULL, W_GPU, RUAN_CP_BV_RB_RPTR_ADDR_HI * 4u, 0);
    (void)Wr(NULL, W_GPU, RUAN_CP_RB_CNTL * 4u, RUAN_CP_RB_CNTL_DEFAULT);
    (void)Wr(NULL, W_GPU, RUAN_CP_RB_BASE * 4u, GVA_RB);
    (void)Wr(NULL, W_GPU, RUAN_CP_RB_BASE_HI * 4u, 0);
    (void)Wr(NULL, W_GPU, RUAN_CP_SQE_INSTR_BASE_LO * 4u, GVA_SQE);
    (void)Wr(NULL, W_GPU, RUAN_CP_SQE_INSTR_BASE_HI * 4u, 0);
    (void)Wr(NULL, W_GPU, RUAN_CP_RB_WPTR * 4u, 0);
    wptr = 0;
    if (Wr(NULL, W_GPU, RUAN_CP_SQE_CNTL * 4u, 1)) return FALSE;
    (void)Wr(NULL, W_GPU, RUAN_RBBM_INT_CLEAR_CMD * 4u, 0xffffffffu);
    irqErrCount = 0;
    irqMask = RUAN_A710_GEN7_INT_MASK;
    (void)Wr(NULL, W_GPU, RUAN_RBBM_INT_0_MASK * 4u, irqEnabled ? irqMask : 0u);
    d[n++] = cp_type7_packet(CP_THREAD_CONTROL, 1); d[n++] = 1u << 27;
    d[n++] = cp_type7_packet(CP_ME_INIT, 7);   /* RuanGpuPower.c s3_cp_start values [M][L gen7_send_cp_init] */
    d[n++] = 0x14bu; d[n++] = 3; d[n++] = 0x20000000u; d[n++] = 2; d[n++] = GVA_PWRUP; d[n++] = 0; d[n++] = 1u << 31;
    if (!Submit(d, n, tag)) { Say("  %s FAILED: the CP did not consume ME_INIT", tag); return FALSE; }
    return TRUE;
}

static BOOLEAN Step4Cp(VOID)
{
    UCHAR *sqe = NULL; ULONG sqeLen = 0; BOOLEAN ok = FALSE; volatile uint32_t *scratch = (volatile uint32_t *)(pool + POOL_SCRATCH_OFF);
    uint32_t d[16]; unsigned n = 0;
    Say("step 4 cp: gen7 hw_init, SMMU stream 0, SQE, ME_INIT, NOP + CP_MEM_WRITE [M][L gen7_start / gen7_rb_start]");
    sqe = Firmware(L"\\SystemRoot\\System32\\drivers\\ruangpu\\a710_sqe.fw", RUAN_SQE_FW, RUAN_SQE_FW_BYTES, SQE_SHA, &sqeLen);
    if (!sqe) goto out;
    Say("  hw_init: GBIF, UCHE, NC mode (hbb 14), CP_PROTECT x45, APRIV, HWCG x49");
    if (!HwInit()) { Say("step 4 FAILED: hw_init write refused"); goto out; }
    Say("  stream-0 page tables: SQE (RO) RB MEMPTRS SCRATCH PWRUP at GPU VA 0x40000000+ [M]");
    if (ruan_pt_init(&s0Pt, s0PtPool, s0PtPoolPa, S0PT_BYTES) ||
        ruan_pt_map_attr(&s0Pt, GVA_SQE, poolPa + POOL_SQE_OFF, 0x10000, RUAN_PT_ATTRS_PRIV_RO) ||
        ruan_pt_map_attr(&s0Pt, GVA_RB, poolPa + POOL_RB_OFF, 0x8000, RUAN_PT_ATTRS_PRIV_RW) ||
        ruan_pt_map_attr(&s0Pt, GVA_MEMPTRS, poolPa + POOL_MEMPTRS_OFF, 0x1000, RUAN_PT_ATTRS_PRIV_RW) ||
        ruan_pt_map_attr(&s0Pt, GVA_SCRATCH, poolPa + POOL_SCRATCH_OFF, 0x1000, RUAN_PT_ATTRS_PRIV_RW) ||
        ruan_pt_map_attr(&s0Pt, GVA_PWRUP, poolPa + POOL_PWRUP_OFF, 0x1000, RUAN_PT_ATTRS_PRIV_RW) ||
        ruan_pt_map_attr(&s0Pt, GVA_FENCE, poolPa + POOL_FENCE_OFF, 0x1000, RUAN_PT_ATTRS_PRIV_RW)) { Say("step 4 FAILED: page tables"); goto out; }
    RtlCopyMemory(pool + POOL_SQE_OFF, sqe + 4, sqeLen - 4);   /* SQE without its first dword (the version) [M][L] */
    RtlZeroMemory(pool + POOL_SCRATCH_OFF, 0x1000); RtlZeroMemory(pool + POOL_PWRUP_OFF, 0x1000);
    __dsb(_ARM64_BARRIER_SY);
    if (apReserve) {   /* aperture tables before the bank goes live (see apReserve) */
        ULONG off, before = s0Pt.used;
        for (off = 0; off < apReserve; off += RUAN_PT_PAGE)
            if (ruan_pt_remap_attr(&s0Pt, GPU_APERTURE_GVA + off, poolPa + POOL_DUMMY_OFF, RUAN_PT_PAGE, RUAN_PT_ATTRS_USER_RW)) {
                Say("step 4 FAILED: aperture page tables exhausted at +%lx (used %u/%u)", off, s0Pt.used, s0Pt.pages); goto out;
            }
        apBytes = apReserve;
        Say("  aperture tables: GPU VA %08x + %lx -> dummy %016I64x, page tables used %u -> %u of %u (before the bank is enabled)",
            GPU_APERTURE_GVA, apReserve, poolPa + POOL_DUMMY_OFF, before, s0Pt.used, s0Pt.pages);
        __dsb(_ARM64_BARRIER_SY);
    }
    if (ruan_pt_map_attr(&s0Pt, GPU_VRAM_GVA, GPU_VRAM_BASE, GPU_VRAM_BYTES, RUAN_PT_ATTRS_USER_RW)) {
        Say("step 4 FAILED: VRAM 4K page tables exhausted (used %u/%u)", s0Pt.used, s0Pt.pages); goto out;
    }
    Say("  vram tables: GPU VA %08x + %x -> PA %08x (4K L3), page tables used %u of %u",
        GPU_VRAM_GVA, GPU_VRAM_BYTES, (ULONG)GPU_VRAM_BASE, s0Pt.used, s0Pt.pages);
    __dsb(_ARM64_BARRIER_SY);
    if (!SmmuContext(gpuBank, gpuSlot, gpuCb, s0Pt.pa, RUAN_SMMU_SID_GPU, "gpu")) goto out;
    Say("  CP_RB / SQE base registers, CP_SQE_CNTL = 1 (the SQE starts) [M]");
    if (!CpProgramAndMeInit("ME_INIT")) goto out;
    n = 0;
    d[n++] = cp_type7_packet(CP_NOP, 1); d[n++] = 0x52554150u;   /* 'RUAP' */
    d[n++] = cp_type7_packet(CP_MEM_WRITE, 3); d[n++] = GVA_SCRATCH; d[n++] = 0; d[n++] = 0xC0FFEE01u;
    if (!Submit(d, n, "NOP + CP_MEM_WRITE")) { Say("step 4 FAILED: NOP/MEM_WRITE not consumed"); goto out; }
    __dsb(_ARM64_BARRIER_SY);
    Say("  scratch[0] = %08x (wanted C0FFEE01); memptrs rptr %08x", scratch[0], ((volatile uint32_t *)(pool + POOL_MEMPTRS_OFF))[0]);
    if (scratch[0] != 0xC0FFEE01u) { Say("step 4 FAILED: the GPU write did not land"); SmmuFault(gpuCb, "gpu"); goto out; }
    Say("step 4 ok: the CP ran SQE microcode, fetched the ring through the SMMU and wrote memory");
    KeInitializeSpinLock(&ringLock);
    KeInitializeEvent(&mapLock, SynchronizationEvent, TRUE);
    cpReady = TRUE;
    ok = TRUE;
out:
    if (sqe) ExFreePool(sqe);
    return ok;
}

/* ======================================== step 5: zap shader (SCM PAS 13) ======================================== */
struct scm_reply {uint64_t status, value; unsigned again;};
/* One SCM call; the thread stays on one CPU (DISPATCH_LEVEL) through every INTERRUPTED resume [W][L qcom_scm-smc.c] */
static struct scm_reply Scm(const char *what, uint32_t svc, uint32_t cmd, uint32_t arginfo, uint64_t a0, uint64_t a1, uint64_t a2)
{
    struct scm_reply r = {0, 0, 0}; uint64_t q[8] = {gpb_scm_fn(svc, cmd), arginfo, a0, a1, a2, 0, 0, 0}; KIRQL old;
    Say("  scm %s %08x %I64x %I64x %I64x (if this is the last line, the SoC reset inside TZ)", what, gpb_scm_fn(svc, cmd), a0, a1, a2);
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    for (;;) {
        uint64_t x[8]; unsigned i;
        for (i = 0; i < 8; i++) x[i] = q[i];
        ruan_smc_call(x);
        if (x[0] != GPB_SCM_INTERRUPTED || r.again >= 1000) { r.status = x[0]; r.value = x[1]; break; }
        r.again++;
        q[0] = GPB_SCM_INTERRUPTED; q[6] = x[6];   /* resume with the session in x6 */
    }
    KeLowerIrql(old);
    Say("  scm %s -> status %I64x value %I64x (resumed %u)", what, r.status, r.value, r.again);
    return r;
}

/* ruanbatt/ruanbuttons poll SPMI; SPMI traffic during a PAS call reset the SoC on macOS [M]. Each is quiet when (1.0.0.10) it acked
 * \Callback\RuanSpmiQuiet (Argument1 1, its bit in *Argument2: ruanbatt 0, ruanbuttons 1; SpmiResume sends 0 after the SCM calls), or
 * its Start is 4, or it is not installed. (1.0.0.9) The host's one-shot SpmiPaused = 1 (run script disabled both devnodes) also counts. */
static PCALLBACK_OBJECT spmiCb;
static VOID SpmiResume(VOID)
{
    if (!spmiCb) return;
    ExNotifyCallback(spmiCb, (PVOID)0, NULL);
    ObDereferenceObject(spmiCb); spmiCb = NULL;
    Say("  SPMI pollers resumed (RuanSpmiQuiet 0)");
}
static BOOLEAN SpmiQuiet(VOID)
{
    ULONG zero = 0; LONG acks = 0; UNICODE_STRING cn; OBJECT_ATTRIBUTES co;
    RtlInitUnicodeString(&cn, L"\\Callback\\RuanSpmiQuiet");
    InitializeObjectAttributes(&co, &cn, OBJ_CASE_INSENSITIVE | OBJ_PERMANENT | OBJ_KERNEL_HANDLE, NULL, NULL);
    if (!spmiCb && NT_SUCCESS(ExCreateCallback(&spmiCb, &co, TRUE, TRUE))) ExNotifyCallback(spmiCb, (PVOID)1, &acks);
    Say("  RuanSpmiQuiet: callback object %p, acks %lx (bit 0 ruanbatt, bit 1 ruanbuttons)", spmiCb, acks);
    if (key && ReadDword(key, L"SpmiPaused", 0) == 1) {
        SetValue(L"SpmiPaused", REG_DWORD, &zero, sizeof zero);   /* one shot (SetValue flushes) */
        Say("  SPMI pollers paused by the run script (SpmiPaused 1, cleared)");
        return TRUE;
    }
    static const PCWSTR svc[2] = {L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Services\\ruanbatt",
                                  L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Services\\ruanbuttons"};
    static const char *const nm[2] = {"ruanbatt", "ruanbuttons"};
    unsigned i; BOOLEAN quiet = TRUE;
    for (i = 0; i < 2; i++) {
        UNICODE_STRING n; OBJECT_ATTRIBUTES oa; HANDLE h; ULONG s;
        RtlInitUnicodeString(&n, svc[i]);
        InitializeObjectAttributes(&oa, &n, OBJ_KERNEL_HANDLE | OBJ_CASE_INSENSITIVE, NULL, NULL);
        if (!NT_SUCCESS(ZwOpenKey(&h, KEY_READ, &oa))) continue;   /* not installed */
        s = ReadDword(h, L"Start", 3);
        ZwClose(h);
        if (s != 4 && !(acks & (1 << i))) { Say("  %s has Start %lu and did not ack RuanSpmiQuiet (SPMI polling during SCM resets the SoC)", nm[i], s); quiet = FALSE; }
    }
    return quiet;
}

static BOOLEAN Step5Zap(VOID)
{
    UCHAR *img = NULL; ULONG len = 0; struct gpb_mdt m; unsigned rule; PHYSICAL_ADDRESS lo, hi, bd, pa; PUCHAR meta = NULL, zap = NULL;
    ULONGLONG metaPa; struct scm_reply q; BOOLEAN ok = FALSE; uint32_t d[8]; unsigned n = 0;
    volatile uint32_t *scratch = (volatile uint32_t *)(pool + POOL_SCRATCH_OFF);
    Say("step 5 zap: a710_zap via SCM PAS 13 into 0x89e1a000+0x2000, then CP_SET_SECURE_MODE 0 [M rbu62b gpu-zap=9][L gen7_rb_start]");
    if (!SpmiQuiet()) { Say("step 5 FAILED: SPMI pollers active"); goto out; }
    img = Firmware(L"\\SystemRoot\\System32\\drivers\\ruangpu\\a710_zap.mbn", "a710_zap.mbn", ZAP_BYTES, ZAP_SHA, &len);
    if (!img) goto out;
    rule = gpb_mdt_parse(img, len, ZAP_LEN, &m);
    Say("  mbn rule %u meta %x loads %u span %x-%x", rule, m.meta_bytes, m.loads, m.min_addr, m.max_addr);
    if (rule || m.meta_bytes > 0x1000) { Say("step 5 FAILED: mbn does not fit"); goto out; }
    /* metadata: one page below 4 GiB, as Linux's dma_alloc_coherent with the 32-bit mask; Windows-owned, so it aliases nothing
     * (the macOS HANG0 was a DMA buffer on top of the metadata page) [W][L][M]. Write-combined = Normal-NC: MmNonCached may be
     * Device memory on ARM64, where RtlZeroMemory's DC ZVA / unaligned stores fault [W] */
    lo.QuadPart = 0; hi.QuadPart = 0xffffffffll; bd.QuadPart = 0;
    meta = (PUCHAR)MmAllocateContiguousMemorySpecifyCache(0x1000, lo, hi, bd, MmWriteCombined);
    if (!meta) { Say("step 5 FAILED: no page below 4 GiB for the metadata"); goto out; }
    /* shortcut: the metadata page is never freed (TZ may keep reading it after a failed call); one page per run */
    metaPa = (ULONGLONG)MmGetPhysicalAddress(meta).QuadPart;
    RtlZeroMemory(meta, 0x1000);
    gpb_mdt_metadata(img, &m, meta);
    pa.QuadPart = (LONGLONG)PA_ZAP;
    zap = (PUCHAR)MmMapIoSpaceEx(pa, ZAP_LEN, PAGE_READWRITE | PAGE_WRITECOMBINE);
    if (!zap) { Say("step 5 FAILED: zap region map"); goto out; }
    Say("  writing the %u load segments into the carveout BEFORE init_image (TZ may lock it from mem_setup on) [M]", m.loads);
    gpb_mdt_place(img, &m, zap);
    __dsb(_ARM64_BARRIER_SY);
    Say("  trust_cntl %08x (read only; an HLOS write faults [M])", R(W_GPU, RUAN_RBBM_SECVID_TRUST_CNTL * 4u));
    q = Scm("is_supported(13), log only: ruan says 0 and PAS works anyway [M]", GPB_SCM_SVC_PIL, GPB_SCM_PAS_IS_SUPPORTED, GPB_SCM_ARGS_1, RUAN_ZAP_PAS_ID, 0, 0);
    q = Scm("init_image", GPB_SCM_SVC_PIL, GPB_SCM_PAS_INIT_IMAGE, GPB_SCM_ARGS_INIT_IMAGE, RUAN_ZAP_PAS_ID, metaPa, 0);
    if (q.status || q.value) { Say("step 5 FAILED: init_image"); goto out; }
    q = Scm("mem_setup", GPB_SCM_SVC_PIL, GPB_SCM_PAS_MEM_SETUP, GPB_SCM_ARGS_3, RUAN_ZAP_PAS_ID, PA_ZAP, m.max_addr - m.min_addr);
    if (q.status || q.value) { Say("step 5 FAILED: mem_setup"); goto out; }
    q = Scm("auth_and_reset", GPB_SCM_SVC_PIL, GPB_SCM_PAS_AUTH_AND_RESET, GPB_SCM_ARGS_1, RUAN_ZAP_PAS_ID, 0, 0);
    if (q.status || q.value) { Say("step 5 FAILED: auth_and_reset"); goto out; }
    scratch[1] = 0;
    d[n++] = cp_type7_packet(CP_SET_SECURE_MODE, 1); d[n++] = 0;
    d[n++] = cp_type7_packet(CP_MEM_WRITE, 3); d[n++] = GVA_SCRATCH + 4; d[n++] = 0; d[n++] = 0x05EC0FF1u;
    if (!Submit(d, n, "CP_SET_SECURE_MODE 0 + CP_MEM_WRITE")) { Say("step 5 FAILED: secure-mode exit not consumed"); goto out; }
    __dsb(_ARM64_BARRIER_SY);
    Say("  scratch[1] = %08x (wanted 05EC0FF1), trust_cntl %08x (0 = non-secure)", scratch[1], R(W_GPU, RUAN_RBBM_SECVID_TRUST_CNTL * 4u));
    if (scratch[1] != 0x05EC0FF1u) { Say("step 5 FAILED: no write after the secure-mode exit"); goto out; }
    Say("step 5 ok: TZ loaded the zap shader, the CP left secure mode");
    ok = TRUE; zapOk = TRUE;
out:
    SpmiResume();   /* also after a refusal: a poller that acked must not stay paused */
    if (zap) MmUnmapIoSpace(zap, ZAP_LEN);
    if (img) ExFreePool(img);
    return ok;
}

/* ======================================== revert (steps 1-2 only) ======================================== */
static VOID GpuOff(VOID)   /* RuanGpuPower.c gpu_off minus the GMU/SMMU parts (never reached: see Release) */
{
    uint32_t v; int i;
    for (i = 3; i >= 0; i--) if (owned.branch_mask & (1u << i)) (void)Wr(NULL, W_GPUCC, s2a_branch[i], R(W_GPUCC, s2a_branch[i]) & ~GPB_CBCR_ENABLE);
    if (owned.gmu_cfg_valid) {
        v = R(W_GPUCC, CC_GMU_RCG + 4);
        (void)Wr(NULL, W_GPUCC, CC_GMU_RCG + 4, (v & ~RCG_CFG_MASK) | (owned.gmu_cfg_old & RCG_CFG_MASK));
        if (!Wr(NULL, W_GPUCC, CC_GMU_RCG, R(W_GPUCC, CC_GMU_RCG) | RCG_UPDATE)) (void)Poll(W_GPUCC, CC_GMU_RCG, RCG_UPDATE, 0, 500, 1, &v);
    }
    if (owned.hub_cfg_valid) {
        v = R(W_GPUCC, CC_HUB_RCG + 4);
        (void)Wr(NULL, W_GPUCC, CC_HUB_RCG + 4, (v & ~RCG_CFG_MASK) | (owned.hub_cfg_old & RCG_CFG_MASK));
        if (!Wr(NULL, W_GPUCC, CC_HUB_RCG, R(W_GPUCC, CC_HUB_RCG) | RCG_UPDATE)) (void)Poll(W_GPUCC, CC_HUB_RCG, RCG_UPDATE, 0, 500, 1, &v);
    }
    if (owned.vote_bits) (void)Wr(NULL, W_VOTE, GPB_GCC_PLL_VOTE, R(W_VOTE, GPB_GCC_PLL_VOTE) & ~owned.vote_bits);
    if (owned.smmu_clock) (void)Wr(NULL, W_GPUCC, GPB_CC_SMMU_VOTE_CLK, R(W_GPUCC, GPB_CC_SMMU_VOTE_CLK) & ~GPB_CBCR_ENABLE);
    if (owned.cx) (void)Wr(NULL, W_GPUCC, GPB_CC_CX_GDSCR, R(W_GPUCC, GPB_CC_CX_GDSCR) | GPB_GDSC_SW_COLLAPSE);
    RtlZeroMemory(&owned, sizeof owned);
    Say("release: reverted; cx_gdscr %08x cx_hw %08x", R(W_GPUCC, GPB_CC_CX_GDSCR), R(W_GPUCC, GPB_CC_CX_GDS_HW_CTRL));
}

/* ======================================== aperture on SMMU bank 2 (gpucore.h, 1.0.0.5) ======================================== */
/* A WDDM aperture segment = GPU VA GPU_APERTURE_GVA.. on the stream-0 page tables of step 4. Unmapped pages point at a pool dummy page.
 * 64 MiB fits the existing 64-page s0Pt pool: step 4 uses L1 + 1 L2 + 1 L3 (0x40000000 GB), the aperture at 0x50000000 shares that
 * L1 entry and L2 table and adds 32 L3 tables. */
/* 1.0.0.8: aperture pages are user-accessible (AP 01 / 11). v0.9's IB stalled with privileged-only PTEs (0x603): IB contents run as
 * unprivileged GPU work, the ring/SQE/fence pages (privileged via APRIV) keep 0x603 (I, checked by the v0.9b post-mortem). */
#define AP_ATTR_RW RUAN_PT_ATTRS_USER_RW
#define AP_ATTR_RO RUAN_PT_ATTRS_USER_RO
static BOOLEAN ApRemap(ULONG off, ULONG64 pa, uint64_t attrs)
{
    return ruan_pt_remap_attr(&s0Pt, GPU_APERTURE_GVA + off, pa, RUAN_PT_PAGE, attrs) == 0;
}
VOID GpuCoreApertureReserve(ULONG bytes) { if (!(bytes & (RUAN_PT_PAGE - 1)) && bytes <= GPU_APERTURE_MAX) apReserve = bytes; }
static VOID MapLock(VOID) { KeEnterCriticalRegion(); (void)KeWaitForSingleObject(&mapLock, Executive, KernelMode, FALSE, NULL); }
static VOID MapUnlock(VOID) { KeSetEvent(&mapLock, IO_NO_INCREMENT, FALSE); KeLeaveCriticalRegion(); }
static VOID ApWalkLog(ULONG va, const char *what)   /* CPU walk of the stream-0 tables + the live bank registers */
{
    const uint64_t *l1 = (const uint64_t *)ruan_pt_tbl(&s0Pt, s0Pt.pa); uint64_t d1 = l1[(va >> 30) & 3], d2 = 0, d3 = 0;
    if ((d1 & 3ull) == RUAN_PT_TABLE) d2 = ruan_pt_tbl(&s0Pt, d1 & RUAN_PT_ADDR_MASK)[(va >> 21) & 511];
    if ((d2 & 3ull) == RUAN_PT_TABLE) d3 = ruan_pt_tbl(&s0Pt, d2 & RUAN_PT_ADDR_MASK)[(va >> 12) & 511];
    Say("  walk %s %08x: l1 %016I64x l2 %016I64x l3 %016I64x | ttbr0 %08x%08x tcr %08x sctlr %08x fsr %08x", what, va, d1, d2, d3,
        R(W_SMMU, gpuCb + CB_TTBR0_HI), R(W_SMMU, gpuCb + CB_TTBR0_LO), R(W_SMMU, gpuCb + CB_TCR), R(W_SMMU, gpuCb + CB_SCTLR),
        R(W_SMMU, gpuCb + CB_FSR));
}
NTSTATUS GpuCoreApertureInit(ULONG bytes)
{
    if (!cpReady || apReady || bytes != apBytes || !apBytes) {
        Say("aperture init refused: step 4 ok %d, reserved %lx, asked %lx (call GpuCoreApertureReserve before GpuCoreRun)", cpReady, apBytes, bytes);
        return STATUS_INVALID_DEVICE_STATE;
    }
    if (!TlbSync(gpuCb)) return STATUS_IO_TIMEOUT;
    apReady = TRUE;
    Say("aperture: GPU VA %08x + %lx on bank %lu, tables built before the bank went live (s0 tables %u of %u), unmapped -> dummy %016I64x",
        GPU_APERTURE_GVA, apBytes, gpuBank, s0Pt.used, s0Pt.pages, poolPa + POOL_DUMMY_OFF);
    ApWalkLog(GPU_APERTURE_GVA, "aperture base");
    ApWalkLog(GVA_SCRATCH, "scratch (works)");
    ApWalkLog(GPU_VRAM_GVA, "vram base");
    return STATUS_SUCCESS;
}
NTSTATUS GpuCoreApertureMap(ULONG off, const ULONG64 *pa, ULONG pages, BOOLEAN readOnly)
{
    ULONG i; NTSTATUS st = STATUS_SUCCESS;
    if (!apReady || (off & (RUAN_PT_PAGE - 1)) || off + (ULONG64)pages * RUAN_PT_PAGE > apBytes) return STATUS_INVALID_PARAMETER;
    MapLock();
    for (i = 0; i < pages && NT_SUCCESS(st); i++)
        if ((pa[i] & (RUAN_PT_PAGE - 1)) || pa[i] >= (1ull << 40) || !ApRemap(off + i * RUAN_PT_PAGE, pa[i], readOnly ? AP_ATTR_RO : AP_ATTR_RW))
            st = STATUS_INVALID_PARAMETER;
    __dsb(_ARM64_BARRIER_SY);
    if (!TlbSync(gpuCb) && NT_SUCCESS(st)) st = STATUS_IO_TIMEOUT;
    MapUnlock();
    return st;
}
NTSTATUS GpuCoreApertureUnmap(ULONG off, ULONG pages)
{
    ULONG i; NTSTATUS st = STATUS_SUCCESS;
    if (!apReady || (off & (RUAN_PT_PAGE - 1)) || off + (ULONG64)pages * RUAN_PT_PAGE > apBytes) return STATUS_INVALID_PARAMETER;
    MapLock();
    for (i = 0; i < pages; i++) (void)ApRemap(off + i * RUAN_PT_PAGE, poolPa + POOL_DUMMY_OFF, AP_ATTR_RW);
    __dsb(_ARM64_BARRIER_SY);
    if (!TlbSync(gpuCb)) st = STATUS_IO_TIMEOUT;
    MapUnlock();
    return st;
}
NTSTATUS GpuCoreMemWrite(ULONG gva, ULONG value)   /* CP_MEM_WRITE through the ring (polled) */
{
    uint32_t d[4];
    if (!cpReady) return STATUS_INVALID_DEVICE_STATE;
    d[0] = cp_type7_packet(CP_MEM_WRITE, 3); d[1] = gva; d[2] = 0; d[3] = value;
    return Submit(d, 4, "aperture CP_MEM_WRITE") ? STATUS_SUCCESS : STATUS_IO_DEVICE_ERROR;
}
/* KMD-only proof: (1) map a pool page at aperture offset 0, the CP writes A to GPU_APERTURE_GVA -> the page reads A; (2) unmap, the CP
 * writes B to the same GPU VA -> B lands in the dummy page and the test page still reads A (proves the TLB invalidate took effect). */
NTSTATUS GpuCoreApertureSelfTest(VOID)
{
    volatile ULONG *t = (volatile ULONG *)(pool + POOL_APTEST_OFF), *dm = (volatile ULONG *)(pool + POOL_DUMMY_OFF);
    ULONG64 tpa = poolPa + POOL_APTEST_OFF; NTSTATUS st;
    if (!apReady) return STATUS_INVALID_DEVICE_STATE;
    t[0] = 0; dm[0] = 0; __dsb(_ARM64_BARRIER_SY);
    (void)Wr(NULL, W_SMMU, gpuCb + CB_FSR, 0xffffffffu);   /* clear any old fault (write 1 to clear) */
    Say("aperture self-test: map test page %016I64x at %08x, CP_MEM_WRITE A9E7A001", tpa, GPU_APERTURE_GVA);
    if (!NT_SUCCESS(st = GpuCoreApertureMap(0, &tpa, 1, FALSE))) { Say("  map -> %08lX", st); return st; }
    ApWalkLog(GPU_APERTURE_GVA, "after map");
    if (!NT_SUCCESS(st = GpuCoreMemWrite(GPU_APERTURE_GVA, 0xA9E7A001u))) return st;
    Delay(100); __dsb(_ARM64_BARRIER_SY);
    Say("  test page[0] = %08x (want A9E7A001), dummy[0] = %08x", t[0], dm[0]);
    if (t[0] != 0xA9E7A001u) { SmmuFault(gpuCb, "gpu"); (void)Wr(NULL, W_SMMU, gpuCb + CB_FSR, 0xffffffffu); return STATUS_DATA_ERROR; }
    if (!NT_SUCCESS(st = GpuCoreApertureUnmap(0, 1))) { Say("  unmap -> %08lX", st); return st; }
    Say("  unmapped; CP_MEM_WRITE A9E7B002 to the same GPU VA");
    if (!NT_SUCCESS(st = GpuCoreMemWrite(GPU_APERTURE_GVA, 0xA9E7B002u))) return st;
    Delay(100); __dsb(_ARM64_BARRIER_SY);
    Say("  test page[0] = %08x (want A9E7A001), dummy[0] = %08x (want A9E7B002)", t[0], dm[0]);
    if (t[0] != 0xA9E7A001u || dm[0] != 0xA9E7B002u) { SmmuFault(gpuCb, "gpu"); (void)Wr(NULL, W_SMMU, gpuCb + CB_FSR, 0xffffffffu); return STATUS_DATA_ERROR; }
    Say("aperture self-test ok: map, CP write, unmap + TLB invalidate all take effect");
    return STATUS_SUCCESS;
}

/* ======================================== ring submission for WDDM (gpucore.h, 1.0.0.7) ======================================== */
/* DISPATCH_LEVEL safe (no status lines, no waits): one CP_INDIRECT_BUFFER_PFE per IB, then CP_MEM_WRITE fence -> fence slot, WPTR kick,
 * all in one ring reservation (the fence lands after every IB of the submission). KGSL gen7 issues IBs the same way
 * (adreno_gen7_ringbuffer.c: cp_type7_packet(CP_INDIRECT_BUFFER_PFE, 3), lo, hi, dwords). 1.0.0.9: ring wrap (RingPut). */
#define CP_INDIRECT_BUFFER_PFE 0x3fu
#define CP_SET_MARKER          0x65u   /* [L adreno_pm4types.h] */
#define TC_BR   1u                     /* CP_THREAD_CONTROL: CP_SET_THREAD_BR / _BOTH [L adreno_pm4types.h:175-177] */
#define TC_BOTH 3u
/* 1.0.0.9 framing as ruan's KGSL gen7_ringbuffer_addcmds (adreno_gen7_ringbuffer.c:279-286, 368-404; research/gpu-prior-art.md 1(d)1-2):
 * BOTH, SET_MARKER 0x101, BR, IBs, end-of-pipe fence CP_EVENT_WRITE CACHE_CLEAN|TS (bit 27) = 0x08000031 (A710: no concurrent
 * binning, so the BR-only fence), BOTH, SET_MARKER 0x100, BR. KGSL also sets bit 31 (IRQ); left off while there is no ISR (I).
 * Before the zap (secure mode) the fence stays the parse-time CP_MEM_WRITE that v0.9b proved (an EOP write could be dropped, I). */
NTSTATUS GpuCoreSubmitIbs(const ULONG64 *ibGva, const ULONG *dwords, ULONG count, ULONG slot, ULONG fence)
{
    uint32_t d[4 * GPU_SUBMIT_MAX_IBS + 17]; unsigned n = 0, i; KIRQL old; unsigned w; uint32_t fva = GVA_FENCE + slot * 64u;
    if (!cpReady || gpuResetting) return STATUS_INVALID_DEVICE_STATE;
    if (count > GPU_SUBMIT_MAX_IBS || slot >= GPU_FENCE_SLOTS) return STATUS_INVALID_PARAMETER;
    d[n++] = cp_type7_packet(CP_THREAD_CONTROL, 1); d[n++] = TC_BOTH;
    d[n++] = cp_type7_packet(CP_SET_MARKER, 1); d[n++] = 0x101u;   /* "IFPC disable" marker; IFPC is never enabled here */
    d[n++] = cp_type7_packet(CP_THREAD_CONTROL, 1); d[n++] = TC_BR;
    for (i = 0; i < count; i++) {
        if (!dwords[i] || dwords[i] >= (1u << 20)) return STATUS_INVALID_PARAMETER;   /* IB size field: 20 bits */
        d[n++] = cp_type7_packet(CP_INDIRECT_BUFFER_PFE, 3); d[n++] = (uint32_t)ibGva[i]; d[n++] = (uint32_t)(ibGva[i] >> 32); d[n++] = dwords[i];
    }
    if (zapOk) { d[n++] = cp_type7_packet(CP_EVENT_WRITE7, 4); d[n++] = irqEnabled ? 0x88000031u : 0x08000031u; d[n++] = fva; d[n++] = 0; d[n++] = fence; }
    else { d[n++] = cp_type7_packet(CP_MEM_WRITE, 3); d[n++] = fva; d[n++] = 0; d[n++] = fence; }
    d[n++] = cp_type7_packet(CP_THREAD_CONTROL, 1); d[n++] = TC_BOTH;
    d[n++] = cp_type7_packet(CP_SET_MARKER, 1); d[n++] = 0x100u;
    d[n++] = cp_type7_packet(CP_THREAD_CONTROL, 1); d[n++] = TC_BR;
    KeAcquireSpinLock(&ringLock, &old);
    w = gpuResetting ? ~0u : RingPut(d, n);   /* whitelisted WPTR write, done directly: no Say here */
    KeReleaseSpinLock(&ringLock, old);
    return w == ~0u ? STATUS_DEVICE_BUSY : STATUS_SUCCESS;
}
NTSTATUS GpuCoreSubmitIb(ULONG ibGva, ULONG dwords, ULONG fence)
{
    ULONG64 ib = ibGva;
    return GpuCoreSubmitIbs(&ib, &dwords, dwords ? 1 : 0, 0, fence);
}
ULONG GpuCoreFenceRead(VOID) { return GpuCoreFenceSlot(0); }
ULONG GpuCoreFenceSlot(ULONG slot) { return cpReady && slot < GPU_FENCE_SLOTS ? *(volatile ULONG *)(pool + POOL_FENCE_OFF + slot * 64u) : 0; }
VOID GpuCoreRingStats(ULONG *wraps, ULONG *full) { *wraps = ringWraps; *full = ringFull; }

VOID GpuCoreIrqEnable(BOOLEAN enable)
{
    irqEnabled = enable;
    if (!va[W_GPU] || !gxOn) return;
    if (enable) {
        irqErrCount = 0;
        irqMask = RUAN_A710_GEN7_INT_MASK;
        (void)Wr(NULL, W_GPU, RUAN_RBBM_INT_CLEAR_CMD * 4u, 0xffffffffu);
        (void)Wr(NULL, W_GPU, RUAN_RBBM_INT_0_MASK * 4u, irqMask);
    } else {
        (void)Wr(NULL, W_GPU, RUAN_RBBM_INT_0_MASK * 4u, 0u);
    }
}

BOOLEAN GpuCoreHandleIrq(ULONG *rbbmIntStatus, BOOLEAN *errorSeen)
{
    uint32_t raw, s;
    if (rbbmIntStatus) *rbbmIntStatus = 0;
    if (errorSeen) *errorSeen = FALSE;
    if (!irqEnabled || !gxOn || !va[W_GPU]) return FALSE;
    raw = READ_REGISTER_ULONG((volatile ULONG *)(va[W_GPU] + RUAN_RBBM_INT_0_STATUS * 4u));
    s = raw & irqMask;
    if (!s) return FALSE;
    WRITE_REGISTER_ULONG((volatile ULONG *)(va[W_GPU] + RUAN_RBBM_INT_CLEAR_CMD * 4u), s);
    __dsb(_ARM64_BARRIER_SY);
    (void)READ_REGISTER_ULONG((volatile ULONG *)(va[W_GPU] + RUAN_RBBM_INT_0_STATUS * 4u));
    if (rbbmIntStatus) *rbbmIntStatus = s;
    if (s & RUAN_A710_INT_ERRORS) {
        if (errorSeen) *errorSeen = TRUE;
        lastIrqErr = s;
        if (++irqErrCount > 16u) {   /* guard against a stuck error line storming a CPU core */
            irqMask &= ~(s & RUAN_A710_INT_ERRORS);
            WRITE_REGISTER_ULONG((volatile ULONG *)(va[W_GPU] + RUAN_RBBM_INT_0_MASK * 4u), irqMask);
            __dsb(_ARM64_BARRIER_SY);
        }
    }
    return TRUE;
}

/* Hard GPU recovery on TDR (PASSIVE_LEVEL): halt SQE & GBIF, pulse RBBM_SW_RESET_CMD (>= 100 us),
 * clear SMMU FSR + TLB, replay HwInit + CP/ring init, and re-exit secure mode if zap was loaded. */
NTSTATUS GpuCoreRestart(VOID)
{
    KIRQL old; uint32_t ack = 0; volatile uint32_t *scratch; uint32_t d[8]; unsigned n = 0; NTSTATUS st = STATUS_UNSUCCESSFUL;
    if (!cpReady || KeGetCurrentIrql() != PASSIVE_LEVEL) return STATUS_INVALID_DEVICE_STATE;
    Say("gpuRestart: halting SQE + GBIF, pulsing RBBM_SW_RESET_CMD (lastIrqErr %08lx)", lastIrqErr);
    InterlockedExchange(&gpuResetting, 1);
    KeAcquireSpinLock(&ringLock, &old);
    KeReleaseSpinLock(&ringLock, old);

    if (gxOn) (void)Wr(NULL, W_GPU, RUAN_CP_SQE_CNTL * 4u, 3u);
    (void)Wr(NULL, W_GPU, RUAN_RBBM_GBIF_HALT * 4u, 1u);
    (void)Poll(W_GPU, RUAN_RBBM_GBIF_HALT_ACK * 4u, 1u, 1u, 100000u, 1u, &ack);
    (void)Wr(NULL, W_GPU, RUAN_GBIF_HALT * 4u, 1u);
    (void)Poll(W_GPU, RUAN_GBIF_HALT_ACK * 4u, 1u, 1u, 100000u, 1u, &ack);
    (void)Wr(NULL, W_GPU, RUAN_GBIF_HALT * 4u, 2u);
    (void)Poll(W_GPU, RUAN_GBIF_HALT_ACK * 4u, 2u, 2u, 100000u, 1u, &ack);
    (void)Wr(NULL, W_GPU, RUAN_RBBM_SW_RESET_CMD * 4u, 1u);
    (void)R(W_GPU, RUAN_RBBM_SW_RESET_CMD * 4u);
    Delay(100);
    (void)Wr(NULL, W_GPU, RUAN_RBBM_SW_RESET_CMD * 4u, 0u);
    (void)R(W_GPU, RUAN_RBBM_SW_RESET_CMD * 4u);
    Delay(1);
    Say("  after SW reset: rbbm_status %08x", R(W_GPU, RUAN_RBBM_STATUS * 4u));

    (void)Wr(NULL, W_SMMU, gpuCb + CB_FSR, 0xffffffffu);
    (void)TlbSync(gpuCb);
    if (!HwInit()) { Say("gpuRestart FAILED: HwInit"); goto out; }
    if (!CpProgramAndMeInit("ME_INIT restart")) { Say("gpuRestart FAILED: ME_INIT"); goto out; }
    if (zapOk) {
        scratch = (volatile uint32_t *)(pool + POOL_SCRATCH_OFF);
        scratch[1] = 0;
        d[n++] = cp_type7_packet(CP_SET_SECURE_MODE, 1); d[n++] = 0;
        d[n++] = cp_type7_packet(CP_MEM_WRITE, 3); d[n++] = GVA_SCRATCH + 4; d[n++] = 0; d[n++] = 0x05EC0FF2u;
        if (!Submit(d, n, "CP_SET_SECURE_MODE 0 (restart)")) { Say("gpuRestart FAILED: secure-mode exit"); goto out; }
        __dsb(_ARM64_BARRIER_SY);
        Say("  restart zap exit: scratch[1]=%08x trust_cntl=%08x", scratch[1], R(W_GPU, RUAN_RBBM_SECVID_TRUST_CNTL * 4u));
    }
    st = STATUS_SUCCESS;
    Say("gpuRestart ok");
out:
    InterlockedExchange(&gpuResetting, 0);
    return st;
}
/* Stall post-mortem (PASSIVE only: status lines are registry writes; returns at once otherwise). Register offsets: KGSL gen7_reg.h. */
VOID GpuCorePostMortem(ULONG ibGva, ULONG targetGva)
{
    if (!cpReady || KeGetCurrentIrql() != PASSIVE_LEVEL) return;
    Say("post-mortem: rptr %u wptr %u fence %08x | rbbm_status %08x int0 %08x | cp_hw_fault %08x cp_int %08x cp_protect %08x cp2gmu %08x",
        R(W_GPU, 0x806u * 4u), wptr, GpuCoreFenceRead(), R(W_GPU, 0x210u * 4u), R(W_GPU, 0x201u * 4u), R(W_GPU, 0x821u * 4u),
        R(W_GPU, 0x823u * 4u), R(W_GPU, 0x824u * 4u), R(W_GPU, 0x812u * 4u));
    Say("  secvid trust_cntl %08x (1 = GPU in secure mode: macOS saw IB 3D/UCHE writes dropped until zap + CP_SET_SECURE_MODE 0) | tsb_cntl %08x",
        R(W_GPU, RUAN_RBBM_SECVID_TRUST_CNTL * 4u), R(W_GPU, RUAN_RBBM_SECVID_TSB_CNTL * 4u));
    Say("  ib1 %08x%08x rem %08x | ib2 %08x%08x rem %08x", R(W_GPU, 0x929u * 4u), R(W_GPU, 0x928u * 4u), R(W_GPU, 0x92au * 4u),
        R(W_GPU, 0x92cu * 4u), R(W_GPU, 0x92bu * 4u), R(W_GPU, 0x92du * 4u));
    /* 1.0.0.9 (gpu-prior-art.md 4.2): did the IB fetch complete? Reads only (CP_SQE_STAT needs an address write: left out) */
    Say("  rbbm_status3 %08x roq_ib1_status %08x | tsb f800 %08x %08x %08x fc00 %08x | fence slots %08x %08x zapOk %u",
        R(W_GPU, 0x213u * 4u), R(W_GPU, 0x93au * 4u), R(W_GPU, 0xf800u * 4u), R(W_GPU, 0xf801u * 4u), R(W_GPU, 0xf802u * 4u),
        R(W_GPU, 0xfc00u * 4u), GpuCoreFenceSlot(0), GpuCoreFenceSlot(1), zapOk);
    SmmuFault(gpuCb, "gpu");
    if (ibGva) ApWalkLog(ibGva, "ib");
    if (targetGva) ApWalkLog(targetGva, "write target");
}
VOID GpuCoreRingState(ULONG *rptr, ULONG *wp, ULONG *rbbm, ULONG *fault)   /* PASSIVE diagnostics */
{
    *rptr = cpReady ? R(W_GPU, RUAN_CP_RB_RPTR * 4u) : 0; *wp = wptr; *rbbm = cpReady ? R(W_GPU, RUAN_RBBM_STATUS * 4u) : 0;
    *fault = cpReady ? R(W_GPU, RUAN_CP_HW_FAULT * 4u) : 0;
}

/* ======================================== core entry points (gpucore.h) ======================================== */
static VOID Unmap(VOID)
{
    unsigned w;
    for (w = 0; w < NWIN; w++) if (va[w]) { MmUnmapIoSpace(va[w], win[w].len); va[w] = NULL; }
}

/* One run of steps 1..maxStep; the caller has done the Arm and 2-minute checks. Lines go to RuanGpuStatus in k (the previous run's
 * lines to RuanGpuStatusLast). armValue: the DWORD to clear (flushed) before the first hardware access, or NULL if the host did. */
NTSTATUS GpuCoreRun(HANDLE k, ULONG maxStep, ULONG s3part, PCWSTR armValue, const char *host)
{
    ULONG w, zero = 0; UCHAR *last; ULONG got = 0; UNICODE_STRING n; BOOLEAN ok;
    key = k; step3Part = s3part;
    /* the previous run's lines -> RuanGpuStatusLast */
    RtlInitUnicodeString(&n, L"RuanGpuStatus");
    last = (UCHAR *)ExAllocatePool2(POOL_FLAG_PAGED, sizeof st + 64, 'UPGR');
    if (key && last && NT_SUCCESS(ZwQueryValueKey(key, &n, KeyValuePartialInformation, last, sizeof st + 64, &got))) {
        PKEY_VALUE_PARTIAL_INFORMATION p = (PKEY_VALUE_PARTIAL_INFORMATION)last;
        SetValue(L"RuanGpuStatusLast", REG_MULTI_SZ, p->Data, p->DataLength);
    }
    if (last) ExFreePool(last);
    stLen = 0; stFull = FALSE;
    Say("ruangpu " DRV_VERSION " start (%s): MaxStep %lu Step3Part %lu (Adreno 710, test only)", host, maxStep, step3Part);
    if (armValue) { SetValue(armValue, REG_DWORD, &zero, sizeof zero); Say("Arm cleared and flushed"); }   /* one shot: no repeat after a reset */
    else Say("Arm cleared and flushed by %s before this run", host);
    for (w = 0; w < NWIN; w++) {
        PHYSICAL_ADDRESS pa; pa.QuadPart = (LONGLONG)win[w].pa;
        va[w] = (PUCHAR)MmMapIoSpaceEx(pa, win[w].len, PAGE_READWRITE | PAGE_NOCACHE);
        if (!va[w]) { Say("map %s %I64x+%lx failed: nothing touched", win[w].name, win[w].pa, win[w].len); Unmap(); return STATUS_SUCCESS; }
    }
    ok = Step1Probe();
    if (ok && maxStep >= 2) ok = Step2Power();
    if (ok && maxStep >= 3) ok = Step3Gmu();
    if (ok && maxStep >= 4) ok = Step4Cp();
    if (ok && maxStep >= 5) ok = Step5Zap();
    Say("run ended: %s (MaxStep %lu); GMU started %d, GX on %d, SMMU written %d", ok ? "all requested steps ok" : "stopped at the first failure",
        maxStep, gmuStarted, gxOn, smmuTouched);
    return ok ? STATUS_SUCCESS : STATUS_UNSUCCESSFUL;
}

/* Undo what the run turned on, only if no SMMU register was written (steps 1-2); then unmap. Safe to call when nothing ran. */
VOID GpuCoreRelease(VOID)
{
    if (va[W_GPUCC]) {
        if (smmuTouched) Say("release: the SMMU/GMU were programmed: nothing powered off, DMA memory kept; reboot to power off");
        else if (owned.cx | owned.smmu_clock | owned.vote_bits | owned.branch_mask | owned.gmu_cfg_valid | owned.hub_cfg_valid) {
            Say("release: reverting (cx %u smmu_clk %u votes %x branches %x rcg %u/%u)", owned.cx, owned.smmu_clock, owned.vote_bits,
                owned.branch_mask, owned.gmu_cfg_valid, owned.hub_cfg_valid);   /* flushed: names the revert if it resets */
            GpuOff();
        }
    }
    Unmap();
}

#ifndef RUANGPU_CORE_ONLY
/* ======================================== KMDF plumbing ======================================== */
NTSTATUS GpuPrepare(WDFDEVICE dev, WDFCMRESLIST raw, WDFCMRESLIST xl)
{
    ULONG maxStep, arm;
    UNREFERENCED_PARAMETER(dev); UNREFERENCED_PARAMETER(raw); UNREFERENCED_PARAMETER(xl);
    if (!NT_SUCCESS(WdfDriverOpenParametersRegistryKey(WdfGetDriver(), KEY_READ | KEY_WRITE, WDF_NO_OBJECT_ATTRIBUTES, &wkey))) wkey = NULL;
    key = wkey ? WdfRegistryWdmGetHandle(wkey) : NULL;
    maxStep = ReadDword(key, L"MaxStep", 0);
    arm = ReadDword(key, L"Arm", 0);
    if (!key || !arm || !maxStep) {   /* registry untouched: RuanGpuStatus keeps the last real run, even one that reset the SoC */
        LOG("start: MaxStep %lu Arm %lu key %p: not armed, nothing touched", maxStep, arm, key);
        return STATUS_SUCCESS;
    }
    /* A boot-time start may come before the SYSTEM hive is writable to disk: the Arm clear would not survive a reset and the run
     * would repeat every boot. Runs only from a device restart at least 2 min after boot; Arm stays set for that [W]. */
    if (KeQueryInterruptTime() < 120ull * 10000000ull) {
        LOG("%s", "armed, but less than 2 min since boot: not run (restart the device later)");
        return STATUS_SUCCESS;
    }
    (void)GpuCoreRun(key, maxStep, ReadDword(key, L"Step3Part", 0), L"Arm", "ruangpu");
    return STATUS_SUCCESS;   /* results are in the status lines; the device stays started so Release runs */
}

NTSTATUS GpuRelease(WDFDEVICE dev, WDFCMRESLIST xl)
{
    UNREFERENCED_PARAMETER(dev); UNREFERENCED_PARAMETER(xl);
    GpuCoreRelease();
    if (wkey) { WdfRegistryClose(wkey); wkey = NULL; key = NULL; }
    return STATUS_SUCCESS;
}

NTSTATUS GpuDeviceAdd(WDFDRIVER drv, PWDFDEVICE_INIT init)
{
    WDF_PNPPOWER_EVENT_CALLBACKS pnp; WDFDEVICE dev;
    UNREFERENCED_PARAMETER(drv);
    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&pnp);
    pnp.EvtDevicePrepareHardware = GpuPrepare;
    pnp.EvtDeviceReleaseHardware = GpuRelease;
    WdfDeviceInitSetPnpPowerEventCallbacks(init, &pnp);
    return WdfDeviceCreate(&init, WDF_NO_OBJECT_ATTRIBUTES, &dev);
}

DRIVER_INITIALIZE DriverEntry;
NTSTATUS DriverEntry(PDRIVER_OBJECT drv, PUNICODE_STRING path)
{
    WDF_DRIVER_CONFIG cfg;
    WDF_DRIVER_CONFIG_INIT(&cfg, GpuDeviceAdd);
    return WdfDriverCreate(drv, path, WDF_NO_OBJECT_ATTRIBUTES, &cfg, WDF_NO_HANDLE);
}
#endif /* !RUANGPU_CORE_ONLY */
