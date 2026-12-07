/*
 * ruantouchbb.c - Redmi Pad Pro 5G (ruan) NT36532 touch screen for Windows ARM64, KMDF lower filter under mshidkmdf.
 *
 * Transport: SPI mode 0 bit-banged on TLMM GPIO 10 (MISO) / 11 (MOSI) / 12 (CLK) / 13 (CS), the way UEFI RuanTest
 * TouchGpi.c (TgBbInit/TgBbXfer, chip id 20 00 04 32 65 03 10 on 2026-12-03) and macOS RuanTouch.c
 * bitbang_fast_transfer do it. No GENI/GPI access at all (GPI register access hangs the bus on ruan).
 * TLMM is mapped from the ACPI Memory32Fixed of \_SB.TCH0 (ACPI\RUAN0001, base 0x0F100000).
 *
 * Protocol, firmware host download and HID: woa-pipa-v2 nt36532spi.c as patched for ruan (touch/ruan), with the
 * ruan differences from hakios.novatek_ruan.h: SWRST_SIF 0x1FB43E, ILM/DLM CRC computed over the image, size+1
 * writes only inside the image, point checksum, 0xFD/0xFE firmware-reset pattern.
 * Firmware: \SystemRoot\System32\drivers\nt36532_boe.bin (INF copies it). Polled every 8 ms; GPIO54 irq not used yet.
 */
#include "ruantouchbb.h"
#include <ntstrsafe.h>

DRIVER_INITIALIZE DriverEntry;
EVT_WDF_DRIVER_DEVICE_ADD NtDeviceAdd;
EVT_WDF_DEVICE_PREPARE_HARDWARE NtPrepare;
EVT_WDF_DEVICE_RELEASE_HARDWARE NtRelease;
EVT_WDF_DEVICE_D0_ENTRY NtD0Entry;
EVT_WDF_DEVICE_D0_EXIT NtD0Exit;
EVT_WDF_TIMER NtPoll;
EVT_WDF_IO_QUEUE_IO_INTERNAL_DEVICE_CONTROL NtIoctl;
static VOID BringUp(PDEV_CTX c);

static VOID SleepMs(ULONG ms)
{
    LARGE_INTEGER t; t.QuadPart = -10000LL * ms;
    KeDelayExecutionThread(KernelMode, FALSE, &t);
}

/* ---------------- bit-banged SPI (UEFI TgBbInit / TgBbXfer) ---------------- */
#define TREG(c, o) ((volatile ULONG *)((c)->tlmm + (o)))
static __forceinline ULONG trd(PDEV_CTX c, ULONG o) { return READ_REGISTER_ULONG(TREG(c, o)); }
static __forceinline VOID twr(PDEV_CTX c, ULONG o, ULONG v) { WRITE_REGISTER_ULONG(TREG(c, o), v); }

static VOID BbInit(PDEV_CTX c)
{
    twr(c, TLMM_IO(PIN_CS), 2);                 /* level first: CS high */
    twr(c, TLMM_CTL(PIN_CS), CTL_OUT_6MA);
    twr(c, TLMM_IO(PIN_CLK), 0);
    twr(c, TLMM_CTL(PIN_CLK), CTL_OUT_6MA);
    twr(c, TLMM_IO(PIN_MOSI), 0);
    twr(c, TLMM_CTL(PIN_MOSI), CTL_OUT_6MA);
    twr(c, TLMM_CTL(PIN_MISO), CTL_IN_6MA);
    if (c->intPull && c->tlmmLen > TLMM_CTL(PIN_INT) + 0xC) twr(c, TLMM_CTL(PIN_INT), CTL_IN_PULLUP);   /* was 0: no pull, line low */
    SleepMs(1);
    LOG("pins ctl10..13 %08lX %08lX %08lX %08lX miso=%lu", trd(c, TLMM_CTL(10)), trd(c, TLMM_CTL(11)),
        trd(c, TLMM_CTL(12)), trd(c, TLMM_CTL(13)), trd(c, TLMM_IO(PIN_MISO)) & 1);
}

/* Mode 0, MSB first; the register accesses pace the clock (~1-3 MHz). Runs at DISPATCH_LEVEL so no thread switch can hold
   CS low: the NT36532 resets itself (0xFD in its event buffer) when a transfer drags on (macOS RuanTouch.c). */
static NTSTATUS BbXfer(PDEV_CTX c, const UCHAR *tx, UCHAR *rx, ULONG len)
{
    volatile ULONG *clk = TREG(c, TLMM_IO(PIN_CLK)), *mosi = TREG(c, TLMM_IO(PIN_MOSI)), *miso = TREG(c, TLMM_IO(PIN_MISO));
    KIRQL old; ULONG i; LONG b; LARGE_INTEGER q0, q1, qf;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    q0 = KeQueryPerformanceCounter(&qf);
    twr(c, TLMM_IO(PIN_CS), 0);
    (VOID)READ_REGISTER_ULONG(clk);
    if (!rx && c->fastDl) {   /* write-only: no read-backs per bit, MOSI written only when it changes; posted writes to
                                 one device stay in order, one read-back per byte bounds the clock rate. The firmware
                                 download is checked by the chip's own CRC, so a bad transfer shows as a failed pass. */
        ULONG last = 3;
        for (i = 0; i < len; i++) {
            UCHAR o = tx[i];
            for (b = 7; b >= 0; b--) {
                ULONG v = ((o >> b) & 1) ? 2 : 0;
                if (v != last) { WRITE_REGISTER_ULONG(mosi, v); last = v; }
                WRITE_REGISTER_ULONG(clk, 2);
                WRITE_REGISTER_ULONG(clk, 0);
            }
            (VOID)READ_REGISTER_ULONG(clk);
        }
        goto done;
    }
    if (c->fastRd) {   /* reads without the MOSI/CLK read-backs: Device-memory accesses to the TLMM stay in program order */
        ULONG last = 3;
        for (i = 0; i < len; i++) {
            UCHAR o = tx ? tx[i] : 0, v = 0;
            for (b = 7; b >= 0; b--) {
                ULONG m = ((o >> b) & 1) ? 2 : 0;
                if (m != last) { WRITE_REGISTER_ULONG(mosi, m); last = m; }
                WRITE_REGISTER_ULONG(clk, 2);
                v = (UCHAR)((v << 1) | (READ_REGISTER_ULONG(miso) & 1));
                WRITE_REGISTER_ULONG(clk, 0);
            }
            if (rx) rx[i] = v;
        }
        goto done;
    }
    for (i = 0; i < len; i++) {
        UCHAR o = tx ? tx[i] : 0, v = 0;
        for (b = 7; b >= 0; b--) {
            WRITE_REGISTER_ULONG(mosi, ((o >> b) & 1) ? 2 : 0);
            (VOID)READ_REGISTER_ULONG(mosi);    /* settle before the rising edge */
            WRITE_REGISTER_ULONG(clk, 2);
            (VOID)READ_REGISTER_ULONG(clk);
            v = (UCHAR)((v << 1) | (READ_REGISTER_ULONG(miso) & 1));
            WRITE_REGISTER_ULONG(clk, 0);
        }
        if (rx) rx[i] = v;
    }
done:
    (VOID)READ_REGISTER_ULONG(clk);
    twr(c, TLMM_IO(PIN_CS), 2);
    q1 = KeQueryPerformanceCounter(NULL);
    {   /* stall check: chip-select low time ("the NT36532 resets itself when a transfer drags on") */
        ULONG us = (ULONG)((q1.QuadPart - q0.QuadPart) * 1000000 / qf.QuadPart);
        if (len <= MAX_RD + 2) { if (us > c->csMaxUs) c->csMaxUs = us; if (us > 1000) c->csLong++; }
    }
    KeLowerIrql(old);
    KeStallExecutionProcessor(5);
    return STATUS_SUCCESS;
}

/* ---------------- Novatek SPI protocol ---------------- */
static NTSTATUS NvtSetPage(PDEV_CTX c, ULONG addr)
{
    UCHAR tx[3] = { 0xFF | 0x80, (UCHAR)((addr >> 15) & 0xFF), (UCHAR)((addr >> 7) & 0xFF) };
    return BbXfer(c, tx, NULL, 3);
}
/* write n bytes at the current page, offset (addr & 0x7F) */
static NTSTATUS NvtWriteRaw(PDEV_CTX c, ULONG addr, const UCHAR *d, ULONG n, UCHAR *scratch)
{
    scratch[0] = (UCHAR)((addr & 0x7F) | 0x80);
    RtlCopyMemory(scratch + 1, d, n);
    return BbXfer(c, scratch, NULL, n + 1);
}
static NTSTATUS NvtWriteAddr(PDEV_CTX c, ULONG addr, UCHAR v)
{
    UCHAR s[2]; NTSTATUS st = NvtSetPage(c, addr);
    return NT_SUCCESS(st) ? NvtWriteRaw(c, addr, &v, 1, s) : st;
}
/* read n bytes at the current page: cmd, dummy, data */
static NTSTATUS NvtReadRaw(PDEV_CTX c, ULONG addr, UCHAR *out, ULONG n)
{
    UCHAR tx[MAX_RD + 2] = { 0 }, rx[MAX_RD + 2] = { 0 }; NTSTATUS st;
    if (n > MAX_RD) return STATUS_INVALID_PARAMETER;
    tx[0] = (UCHAR)(addr & 0x7F);
    st = BbXfer(c, tx, rx, n + 2);
    if (NT_SUCCESS(st)) RtlCopyMemory(out, rx + 2, n);
    return st;
}
static NTSTATUS NvtRead(PDEV_CTX c, ULONG addr, UCHAR *out, ULONG n)
{
    NTSTATUS st = NvtSetPage(c, addr);
    return NT_SUCCESS(st) ? NvtReadRaw(c, addr, out, n) : st;
}

static BOOLEAN IdOk(const UCHAR *b) { return b[3] == 0x32 && b[4] == 0x65 && b[5] == 0x03; }

/* raw trim read (log only), then always engine reset + bootloader reset (SWRST_SIF) + read again: the order macOS
   nvt_identify uses before every proven host download on ruan */
static BOOLEAN Identify(PDEV_CTX c)
{
    UCHAR b[8] = { 0 };
    NvtRead(c, NVT_TRIM, b, 7);
    LOG("chip id: %02X %02X %02X %02X %02X %02X %02X", b[0], b[1], b[2], b[3], b[4], b[5], b[6]);
    NvtWriteAddr(c, NVT_ENG_RST, 0x5A);
    SleepMs(11);
    NvtWriteAddr(c, NVT_SWRST_SIF, 0x69);
    SleepMs(5);
    RtlZeroMemory(b, sizeof(b));
    NvtRead(c, NVT_TRIM, b, 7);
    LOG("chip id after reset: %02X %02X %02X %02X %02X %02X %02X", b[0], b[1], b[2], b[3], b[4], b[5], b[6]);
    return IdOk(b);
}

/* ---------------- firmware host download ---------------- */
typedef struct { ULONG bin, sram, size, crc; } BINMAP;
#define MAX_PART 32

static ULONG W32(const UCHAR *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((ULONG)p[3] << 24); }

/* CRC32 (poly 0x04C11DB7, MSB first, LE words, len+4 rounded) over ILM/DLM, as hakios.novatek_ruan.h nvt_crc32 */
static ULONG Crc32(const UCHAR *d, ULONG len, ULONG avail)
{
    ULONG cr = 0xFFFFFFFFu, words = (len + 4) / 4, i, b, j;
    for (i = 0; i < words; i++) {
        ULONG w = 0;
        for (b = 0; b < 4; b++) if (i * 4 + b < avail) w |= (ULONG)d[i * 4 + b] << (8 * b);
        cr ^= w;
        for (j = 0; j < 32; j++) cr = (cr & 0x80000000u) ? (cr << 1) ^ 0x04C11DB7u : (cr << 1);
    }
    return cr;
}

/* nvt_bin_header_parser */
static ULONG ParseHeader(const UCHAR *fw, ULONG fwsize, BINMAP *m, BOOLEAN *cascade)
{
    ULONG end = W32(fw), pos, info = 0, ovly = 0, parts, list, ilmdlm = 2;
    BOOLEAN findHdr = FALSE;
    if (end < 0x30 || end > fwsize) return 0;
    *cascade = (fw[0x20] & 0x02) ? TRUE : FALSE;
    if (*cascade) { for (pos = 0x30; pos < end / 2; pos += 0x10) info++; info++; }
    else { for (pos = 0x30; pos < end; pos += 0x10) info++; }
    if (fw[0x28] & 0x10) ovly = fw[0x28] & 0x0F;
    parts = ilmdlm + ovly + info;
    LOG("fw header: end=0x%lX cascade=%d info=%lu ovly=%lu partitions=%lu", end, *cascade, info, ovly, parts);
    if (parts > MAX_PART) return 0;
    for (list = 0; list < parts; list++) {
        if (list < ilmdlm) {
            m[list].bin = W32(&fw[list * 12]); m[list].sram = W32(&fw[4 + list * 12]);
            m[list].size = W32(&fw[8 + list * 12]);
            if ((ULONGLONG)m[list].bin + m[list].size > fwsize) { LOG("partition %lu out of range", list); return 0; }
            m[list].crc = Crc32(fw + m[list].bin, m[list].size, fwsize - m[list].bin);
            continue;
        } else if (list < ilmdlm + info) {
            if (!findHdr) pos = 0x30 + 0x10 * (list - ilmdlm);
            else if (*cascade) pos = end - 0x10;
        } else {
            pos = m[1].bin + 0x10 * (list - ilmdlm - info);
        }
        if ((ULONGLONG)pos + 16 > fwsize) { LOG("partition %lu header out of range", list); return 0; }
        m[list].sram = W32(&fw[pos]); m[list].size = W32(&fw[pos + 4]);
        m[list].bin = W32(&fw[pos + 8]); m[list].crc = W32(&fw[pos + 12]);
        if (list < ilmdlm + info && m[list].bin < end && m[list].size != 0) findHdr = TRUE;
        if ((ULONGLONG)m[list].bin + m[list].size > fwsize) { LOG("partition %lu out of range", list); return 0; }
    }
    return parts;
}

static VOID SetCrcBank(PDEV_CTX c, ULONG des, ULONG sram, ULONG lenA, ULONG size, ULONG gck, ULONG crc)
{
    UCHAR s[8], d[4];
    NvtSetPage(c, des);
    d[0] = (UCHAR)sram; d[1] = (UCHAR)(sram >> 8); d[2] = (UCHAR)(sram >> 16); NvtWriteRaw(c, des, d, 3, s);
    d[0] = (UCHAR)size; d[1] = (UCHAR)(size >> 8); d[2] = (UCHAR)(size >> 16); NvtWriteRaw(c, lenA, d, 3, s);
    d[0] = (UCHAR)crc; d[1] = (UCHAR)(crc >> 8); d[2] = (UCHAR)(crc >> 16); d[3] = (UCHAR)(crc >> 24); NvtWriteRaw(c, gck, d, 4, s);
}

static NTSTATUS WriteSram(PDEV_CTX c, const UCHAR *fw, ULONG sram, ULONG size, ULONG bin, UCHAR *scratch)
{
    NTSTATUS st = STATUS_SUCCESS;
    while (size) {
        ULONG n = size < NVT_CHUNK ? size : NVT_CHUNK;
        st = NvtSetPage(c, sram);
        if (NT_SUCCESS(st)) st = NvtWriteRaw(c, sram, fw + bin, n, scratch);
        if (!NT_SUCCESS(st)) return st;
        sram += n; bin += n; size -= n;
    }
    return st;
}

static NTSTATUS CheckResetState(PDEV_CTX c, UCHAR want, ULONG tries)
{
    UCHAR b[6] = { 0 }; ULONG i;
    for (i = 0; i < tries; i++) {
        NvtRead(c, EVENT_BUF_ADDR | EV_RESET_COMPLETE, b, 5);
        if (b[0] >= want && b[0] <= RESET_STATE_MAX) { LOG("reset state 0x%02X (want >= 0x%02X) after %lu", b[0], want, i); return STATUS_SUCCESS; }
        SleepMs(10);
    }
    LOG("reset state timeout: %02X %02X %02X %02X %02X (want 0x%02X)", b[0], b[1], b[2], b[3], b[4], want);
    return STATUS_IO_TIMEOUT;
}

static NTSTATUS Download(PDEV_CTX c, const UCHAR *fw, ULONG fwsize)
{
    BINMAP m[MAX_PART] = { 0 }; BOOLEAN casc; ULONG parts, i, tries; NTSTATUS st = STATUS_UNSUCCESSFUL;
    UCHAR *scratch; UCHAR b[8] = { 0 };
    LARGE_INTEGER t0, t1, f;
    parts = ParseHeader(fw, fwsize, m, &casc);
    if (!parts) return STATUS_INVALID_IMAGE_FORMAT;
    scratch = (UCHAR *)ExAllocatePool2(POOL_FLAG_NON_PAGED, NVT_CHUNK + 8, 'BBNR');
    if (!scratch) return STATUS_INSUFFICIENT_RESOURCES;
    for (tries = 0; tries < 3; tries++) {
        t0 = KeQueryPerformanceCounter(&f);
        NvtWriteAddr(c, NVT_SWRST_SIF, 0x69);          /* bootloader reset */
        SleepMs(5);
        SetCrcBank(c, ILM_DES_ADDR, m[0].sram, ILM_LENGTH_ADDR, m[0].size, G_ILM_CHECKSUM_ADDR, m[0].crc);
        SetCrcBank(c, DLM_DES_ADDR, m[1].sram, DLM_LENGTH_ADDR, m[1].size, G_DLM_CHECKSUM_ADDR, m[1].crc);
        if (casc) NvtWriteAddr(c, TX_AUTO_COPY_EN, 0x56);
        for (i = 0, st = STATUS_SUCCESS; i < parts && NT_SUCCESS(st); i++) {
            /* the vendor writes size+1 bytes when the image has them */
            ULONG n = (ULONGLONG)m[i].bin + m[i].size + 1 <= fwsize ? m[i].size + 1 : m[i].size;
            if (m[i].size) st = WriteSram(c, fw, m[i].sram, n, m[i].bin, scratch);
        }
        if (!NT_SUCCESS(st)) { LOG("write firmware failed %08X", st); continue; }
        if (casc) {
            for (i = 0; i < 200; i++) { NvtRead(c, TX_AUTO_COPY_EN, b, 1); if (b[0] == 0) break; SleepMs(1); }
            LOG("auto copy wait i=%lu val=%02X", i, b[0]);
        }
        /* nvt_fw_crc_enable + nvt_boot_ready */
        NvtSetPage(c, EVENT_BUF_ADDR);
        {   /* clear fw reset status: macOS (no 0xFD drop-outs) clears 7 bytes at +0x60, the 1-byte clear dropped out ~1.3 s after boot */
            UCHAR z[16] = { 0 }; NvtWriteRaw(c, EV_RESET_COMPLETE, z, c->clearLen, scratch);
        }
        if (c->hostCmd) { b[0] = (UCHAR)c->hostCmd; NvtWriteRaw(c, EV_HOST_CMD, b, 1, scratch); }   /* 0xAE: fw crc check on */
        NvtWriteAddr(c, BOOT_RDY_ADDR, 1);
        SleepMs(5);
        t1 = KeQueryPerformanceCounter(NULL);
        c->dlMs = (ULONG)((t1.QuadPart - t0.QuadPart) * 1000 / f.QuadPart); c->dlTries = tries + 1;
        LOG("download pass %lu took %lu ms", tries, c->dlMs);
        st = CheckResetState(c, RESET_STATE_INIT, 10);
        if (NT_SUCCESS(st)) break;
        {   /* nvt_read_bld_hw_crc */
            UCHAR g[4], r[4];
            NvtRead(c, BLD_ILM_DLM_CRC_ADDR, b, 1);
            NvtRead(c, G_ILM_CHECKSUM_ADDR, g, 4); NvtRead(c, R_ILM_CHECKSUM_ADDR, r, 4);
            LOG("crc flag=%02X ilm bin=%08lX golden=%08lX result=%08lX", b[0], m[0].crc, W32(g), W32(r));
            NvtRead(c, G_DLM_CHECKSUM_ADDR, g, 4); NvtRead(c, R_DLM_CHECKSUM_ADDR, r, 4);
            LOG("dlm bin=%08lX golden=%08lX result=%08lX", m[1].crc, W32(g), W32(r));
        }
    }
    ExFreePool(scratch);
    return st;
}

static NTSTATUS LoadFile(PCWSTR path, UCHAR **buf, ULONG *len)
{
    UNICODE_STRING us; OBJECT_ATTRIBUTES oa; IO_STATUS_BLOCK io; HANDLE h; NTSTATUS st;
    FILE_STANDARD_INFORMATION fsi;
    RtlInitUnicodeString(&us, path);
    InitializeObjectAttributes(&oa, &us, OBJ_KERNEL_HANDLE | OBJ_CASE_INSENSITIVE, NULL, NULL);
    st = ZwCreateFile(&h, GENERIC_READ | SYNCHRONIZE, &oa, &io, NULL, FILE_ATTRIBUTE_NORMAL, FILE_SHARE_READ,
                      FILE_OPEN, FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE, NULL, 0);
    if (!NT_SUCCESS(st)) return st;
    st = ZwQueryInformationFile(h, &io, &fsi, sizeof(fsi), FileStandardInformation);
    if (NT_SUCCESS(st) && (fsi.EndOfFile.QuadPart < 0x1000 || fsi.EndOfFile.QuadPart > 0x100000)) st = STATUS_INVALID_IMAGE_FORMAT;
    if (NT_SUCCESS(st)) {
        *len = fsi.EndOfFile.LowPart;
        *buf = (UCHAR *)ExAllocatePool2(POOL_FLAG_PAGED, *len, 'WFBB');
        if (!*buf) st = STATUS_INSUFFICIENT_RESOURCES;
        else {
            st = ZwReadFile(h, NULL, NULL, NULL, &io, *buf, *len, NULL, NULL);
            if (!NT_SUCCESS(st)) { ExFreePool(*buf); *buf = NULL; }
        }
    }
    ZwClose(h);
    return st;
}

/* ---------------- HID multi-touch (mshidkmdf shim; we are its lower filter) ----------------
 * Parallel-mode touch screen, 10 contacts per report, controller-native portrait coordinates (16-bit, about 10x the
 * 1600x2560 panel; BringUp sets the real range from fw info). */
#define MAX_CONTACTS 10
#define RID_TOUCH    1
#define RID_MAXCOUNT 2
#define LX 15999
#define LY 25599
#define PX 1629     /* 0.01 cm: n83 panel 162.9 x 260.6 mm */
#define PY 2606
static USHORT g_lx = LX, g_ly = LY;
#pragma pack(push, 1)
typedef struct { UCHAR tip; UCHAR cid; USHORT x; USHORT y; } CONTACT;
typedef struct { UCHAR rid; CONTACT c[MAX_CONTACTS]; USHORT scan; UCHAR count; } TOUCH_REPORT;
#pragma pack(pop)

#define FINGER_COLL \
    0x05,0x0D, 0x09,0x22, 0xA1,0x02, \
      0x09,0x42, 0x15,0x00, 0x25,0x01, 0x75,0x01, 0x95,0x01, 0x81,0x02, \
      0x95,0x07, 0x81,0x03, \
      0x09,0x51, 0x75,0x08, 0x95,0x01, 0x25,0x0F, 0x81,0x02, \
      0x05,0x01, 0x75,0x10, 0x55,0x0E, 0x65,0x11, \
      0x09,0x30, 0x26,(LX & 0xFF),(LX >> 8), 0x46,(PX & 0xFF),(PX >> 8), 0x81,0x02, \
      0x09,0x31, 0x26,(LY & 0xFF),(LY >> 8), 0x46,(PY & 0xFF),(PY >> 8), 0x81,0x02, \
      0x55,0x00, 0x65,0x00, 0x35,0x00, 0x45,0x00, \
    0xC0
static UCHAR g_ReportDesc[] = {   /* not const: SetLogicalMax patches X/Y maxima */
    0x05,0x0D, 0x09,0x04, 0xA1,0x01, 0x85,RID_TOUCH,
    FINGER_COLL, FINGER_COLL, FINGER_COLL, FINGER_COLL, FINGER_COLL,
    FINGER_COLL, FINGER_COLL, FINGER_COLL, FINGER_COLL, FINGER_COLL,
    0x05,0x0D, 0x55,0x0C, 0x66,0x01,0x10, 0x47,0xFF,0xFF,0x00,0x00, 0x27,0xFF,0xFF,0x00,0x00,
    0x75,0x10, 0x95,0x01, 0x09,0x56, 0x81,0x02,                     /* scan time (100 us) */
    0x55,0x00, 0x66,0x00,0x00, 0x45,0x00,
    0x09,0x54, 0x15,0x00, 0x25,0x7F, 0x75,0x08, 0x95,0x01, 0x81,0x02, /* contact count */
    0x85,RID_MAXCOUNT, 0x09,0x55, 0x25,MAX_CONTACTS, 0x75,0x08, 0x95,0x01, 0xB1,0x02, /* contact count max */
    0xC0
};
/* Rewrite every X (0x09,0x30) / Y (0x09,0x31) logical maximum (0x26,lo,hi) to the controller's real range. */
static VOID SetLogicalMax(USHORT lx, USHORT ly)
{
    ULONG i;
    for (i = 0; i + 4 < sizeof(g_ReportDesc); i++) {
        if (g_ReportDesc[i] != 0x09 || g_ReportDesc[i + 2] != 0x26) continue;
        if (g_ReportDesc[i + 1] == 0x30) { g_ReportDesc[i + 3] = (UCHAR)lx; g_ReportDesc[i + 4] = (UCHAR)(lx >> 8); }
        if (g_ReportDesc[i + 1] == 0x31) { g_ReportDesc[i + 3] = (UCHAR)ly; g_ReportDesc[i + 4] = (UCHAR)(ly >> 8); }
    }
    g_lx = lx; g_ly = ly;
}
static const HID_DESCRIPTOR g_HidDesc = {
    sizeof(HID_DESCRIPTOR), 0x21, 0x0100, 0x00, 0x01, { { 0x22, sizeof(g_ReportDesc) } }
};

static NTSTATUS CopyOut(WDFREQUEST r, const VOID *src, size_t len)
{
    WDFMEMORY m; size_t cap; NTSTATUS st = WdfRequestRetrieveOutputMemory(r, &m);
    if (!NT_SUCCESS(st)) return st;
    WdfMemoryGetBuffer(m, &cap);
    if (cap < len) return STATUS_INVALID_BUFFER_SIZE;
    st = WdfMemoryCopyFromBuffer(m, 0, (PVOID)src, len);
    if (NT_SUCCESS(st)) WdfRequestSetInformation(r, len);
    return st;
}

VOID NtIoctl(WDFQUEUE q, WDFREQUEST r, size_t outLen, size_t inLen, ULONG code)
{
    PDEV_CTX c = GetCtx(WdfIoQueueGetDevice(q)); NTSTATUS st = STATUS_NOT_SUPPORTED;
    UNREFERENCED_PARAMETER(outLen); UNREFERENCED_PARAMETER(inLen);
    switch (code) {
    case IOCTL_HID_GET_DEVICE_DESCRIPTOR: st = CopyOut(r, &g_HidDesc, sizeof(g_HidDesc)); break;
    case IOCTL_HID_GET_REPORT_DESCRIPTOR: st = CopyOut(r, g_ReportDesc, sizeof(g_ReportDesc)); break;
    case IOCTL_HID_GET_DEVICE_ATTRIBUTES: {
        HID_DEVICE_ATTRIBUTES a = { sizeof(a), 0x0603 /* Novatek */, 0x6532, 0x0002 };
        st = CopyOut(r, &a, sizeof(a)); break; }
    case IOCTL_HID_READ_REPORT:
        st = WdfRequestForwardToIoQueue(r, c->readQ);
        if (NT_SUCCESS(st)) return;
        break;
    case IOCTL_HID_GET_FEATURE: {
        /* via mshidkmdf: METHOD_OUT_DIRECT, report ID in byte 0 of the output buffer */
        WDFMEMORY om; UCHAR *ob; size_t ol;
        st = WdfRequestRetrieveOutputMemory(r, &om);
        if (NT_SUCCESS(st)) {
            ob = (UCHAR *)WdfMemoryGetBuffer(om, &ol);
            if (ol >= 2 && ob[0] == RID_MAXCOUNT) { ob[1] = MAX_CONTACTS; WdfRequestSetInformation(r, 2); st = STATUS_SUCCESS; }
            else st = STATUS_INVALID_PARAMETER;
        }
        break; }
    case IOCTL_HID_GET_STRING: {
        static const WCHAR name[] = L"ruan Touch Screen (NT36532, bit-bang)";
        st = CopyOut(r, name, sizeof(name));
        break; }
    case IOCTL_HID_SET_FEATURE:
    case IOCTL_HID_ACTIVATE_DEVICE:
    case IOCTL_HID_DEACTIVATE_DEVICE:
        st = STATUS_SUCCESS; break;
    case IOCTL_HID_SEND_IDLE_NOTIFICATION_REQUEST:   /* no selective suspend: Dx would stop polling */
    default:
        st = STATUS_NOT_SUPPORTED; break;
    }
    WdfRequestComplete(r, st);
}

static BOOLEAN SendReport(PDEV_CTX c, TOUCH_REPORT *rep)
{
    WDFREQUEST r; NTSTATUS st;
    if (!c->readQ) return FALSE;
    rep->scan = (USHORT)(KeQueryInterruptTime() / 1000);   /* 100 ns -> 100 us units, wraps as HID expects */
    if (!NT_SUCCESS(WdfIoQueueRetrieveNextRequest(c->readQ, &r))) { c->hbDropped++; return FALSE; }   /* nobody reading */
    c->hbReports++;
    st = CopyOut(r, rep, sizeof(*rep));
    if (!NT_SUCCESS(st)) LOG("report delivery failed %08X", st);
    WdfRequestComplete(r, st);
    return NT_SUCCESS(st);
}

/* ...\Enum\ACPI\RUAN0001\0\Device Parameters\RuanTouchStatus, every ~5 s from the poll (passive level) */
static VOID Publish(WDFDEVICE dev, PDEV_CTX c, LONGLONG now)
{
    WCHAR line[800]; WDFKEY key; UNICODE_STRING name, val;
    RtlStringCchPrintfW(line, ARRAYSIZE(line),
        L"fw=%d polls=%lu badsum=%lu idle=%lu touches=%lu reports=%lu dropped=%lu lifts=%lu recoveries=%lu last=%S "
        L"bringups=%lu fails=%lu rst=%02X rstbad=%lu lastreport=%llds raw=%02X %02X %02X %02X %02X %02X fdafter=%lums cfg=poll%lu/cmd%02lX/fd%lu/clr%lu/fast%lu dl=%lums/%lu up=%lums g54=%08lX/%08lX/%08lX cs=max%luus/long%lu/atfd%luus/fastrd%lu intf1=en%lX/cnten%lX/%lX->%lX",
        c->fwOk, c->hbPolls, c->hbSum, c->hbIdle, c->hbTouch, c->hbReports, c->hbDropped, c->hbLift, c->recoveries,
        c->lastCause ? c->lastCause : "none", c->bringups, c->bringupFails, c->lastRst, c->rstBad,
        c->lastReport ? (now - c->lastReport) / 10000000LL : -1LL,
        c->lastRaw[0], c->lastRaw[1], c->lastRaw[2], c->lastRaw[3], c->lastRaw[4], c->lastRaw[5], c->fdAfterMs, c->pollMs, c->hostCmd, c->fdReload, c->clearLen, c->fastDl, c->dlMs, c->dlTries, c->upMs,
        c->tlmm ? trd(c, TLMM_CTL(54)) : 0, c->tlmm ? trd(c, TLMM_IO(54)) : 0, c->tlmm ? trd(c, TLMM_CTL(54) + 8) : 0,
        c->csMaxUs, c->csLong, c->fdCsMaxUs, c->fastRd, c->intf1En, c->intf1CntEn, c->intf1C0, c->intf1C1);
    if (!NT_SUCCESS(WdfDeviceOpenRegistryKey(dev, PLUGPLAY_REGKEY_DEVICE, KEY_SET_VALUE, WDF_NO_OBJECT_ATTRIBUTES, &key))) return;
    RtlInitUnicodeString(&name, L"RuanTouchStatus");
    RtlInitUnicodeString(&val, line);
    WdfRegistryAssignUnicodeString(key, &name, &val);
    WdfRegistryClose(key);
}

/* report tip=0 for every contact still down (before a firmware reload or when polling stops) */
static VOID LiftAll(PDEV_CTX c)
{
    TOUCH_REPORT rep; ULONG k, m = 0;
    RtlZeroMemory(&rep, sizeof(rep)); rep.rid = RID_TOUCH;
    for (k = 0; k < 10; k++)
        if (c->down[k]) { rep.c[m].cid = (UCHAR)k; rep.c[m].x = c->lx[k]; rep.c[m].y = c->ly[k]; m++; c->down[k] = 0; }
    if (m) { rep.count = (UCHAR)m; SendReport(c, &rep); }
}

VOID NtPoll(WDFTIMER t)
{
    WDFDEVICE dev = (WDFDEVICE)WdfTimerGetParentObject(t);
    PDEV_CTX c = GetCtx(dev);
    UCHAR d[POINT_DATA_LEN + 1] = { 0 };
    PCSTR cause = NULL;
    TOUCH_REPORT rep;
    ULONG i, k, n = 0, sum = 0, ff = 1, e77 = 1, wdt = 1;
    LARGE_INTEGER now;
    if (!c->fwOk || !c->tlmm) { LOG("poll: stopped (fwOk=%d tlmm=%p)", c->fwOk, c->tlmm); return; }
    c->hbPolls++;
    if (!NT_SUCCESS(NvtRead(c, EVENT_BUF_ADDR, d, POINT_DATA_LEN))) { c->hbFail++; goto rearm; }
    KeQuerySystemTimePrecise(&now);

    /* Drop-out recovery: the NT36532 is flash-less. After a self-reset the buffer reads 0x77 (ESD) or 0xFD/0xFE
       (watchdog, hakios.novatek_ruan.h). On ruan the 0xFD/0xFE pattern also shows up ~2 s into every idle period
       while the reset-state byte stays 0xA1 (2026-12-03: re-downloading on the pattern alone looped every ~10 s, touch
       dead ~7 s per loop). So the pattern only triggers a re-download when the reset-state byte confirms a reset. */
    for (k = 0; k < 8; k++) if (d[k] != 0x77) e77 = 0;
    for (k = 0; k < 6; k++) if (d[k] != 0xFD && d[k] != 0xFE) wdt = 0;
    RtlCopyMemory(c->lastRaw, d, sizeof(c->lastRaw));
    if (e77 || wdt) c->deadPolls++; else c->deadPolls = 0;
    if (c->deadPolls == 1 && !c->fdCsMaxUs) c->fdCsMaxUs = c->csMaxUs;
    if (c->deadPolls == 1 && !c->fdAfterMs) c->fdAfterMs = (ULONG)((now.QuadPart - c->upAt) / 10000);   /* first FD/77 after bring-up */

    /* Liveness watchdog: read the reset-state byte after ~100 ms of a dead pattern, and every 2 s while no contact is
       reported. After bring-up it is 0xA0..0xAF; a chip that reset or lost its firmware leaves that range. */
    if ((c->deadPolls == DEAD_POLLS) ||
        (now.QuadPart - c->lastWd > WD_CHECK_100NS && now.QuadPart - c->lastReport > WD_CHECK_100NS)) {
        UCHAR r[2] = { 0 };
        c->lastWd = now.QuadPart;
        NvtRead(c, EVENT_BUF_ADDR | EV_RESET_COMPLETE, r, 1);
        c->lastRst = r[0];
        if (r[0] >= RESET_STATE_INIT && r[0] <= RESET_STATE_MAX) c->rstBad = 0; else c->rstBad++;
        if (c->deadPolls >= DEAD_POLLS && c->fdReload) c->rstBad = WD_BAD_CHECKS;   /* FD stays under a finger (user 2026-12-03): reload */
        if (c->rstBad >= WD_BAD_CHECKS && now.QuadPart - c->lastRecover > (c->deadPolls >= DEAD_POLLS ? 20000000LL : WD_GAP_100NS))
            cause = c->deadPolls >= DEAD_POLLS ? (e77 ? "esd0x77" : "wdt0xFD") : "watchdog";
    }
    if (now.QuadPart - c->lastHb > 50000000LL) { c->lastHb = now.QuadPart; Publish(dev, c, now.QuadPart); }
    if (cause) {
        c->lastRecover = now.QuadPart; c->recoveries++; c->lastCause = cause;
        LOG("recover #%lu: %s - re-downloading firmware", c->recoveries, cause);
        LiftAll(c);
        BringUp(c);
        LOG("recover #%lu: %s", c->recoveries, c->fwOk ? "firmware reloaded" : "FAILED (will retry)");
        if (!c->fwOk) { c->fwOk = TRUE; c->deadPolls = 0; c->rstBad = WD_BAD_CHECKS; }   /* keep polling: the watchdog retries */
        Publish(dev, c, now.QuadPart);
        goto rearm;
    }

    /* the vendor's check: low byte of sum(pd[0..63]) + pd[64] is zero. An all-0xFF buffer is the idle state (no
       checksum): treat it as "no contacts" so lifts still go out. */
    for (k = 0; k < 64; k++) { sum += d[k]; if (d[k] != 0xFF) ff = 0; }
    if (((sum + d[64]) & 0xFF) != 0 && !ff) { c->hbSum++; goto rearm; }
    if (ff) c->hbIdle++;

    RtlZeroMemory(&rep, sizeof(rep));
    rep.rid = RID_TOUCH;
    {   /* dedupe IDs; every contact that was down last time and is gone now is reported once with tip=0 */
        UCHAR cur[10] = { 0 };
        for (i = 0; i < 10 && !ff; i++) {
            ULONG p = 6 * i, id = d[p] >> 3, stt = d[p] & 7, cid, x, y;
            if (id == 0 || id > 10) continue;
            cid = id - 1;
            if ((stt != 1 && stt != 2) || cur[cid]) continue;   /* 1 down, 2 move */
            x = (d[p + 1] << 8) | d[p + 2]; y = (d[p + 3] << 8) | d[p + 4];   /* 16-bit "super resolution" coordinates */
            if (x > (ULONG)g_lx + 200 || y > (ULONG)g_ly + 200) continue;   /* junk */
            if (x > g_lx) x = g_lx;
            if (y > g_ly) y = g_ly;
            rep.c[n].tip = 1; rep.c[n].cid = (UCHAR)cid; rep.c[n].x = (USHORT)x; rep.c[n].y = (USHORT)y;
            cur[cid] = 1; c->lx[cid] = (USHORT)x; c->ly[cid] = (USHORT)y;
            n++;
        }
        k = n;
        for (i = 0; i < 10 && k < MAX_CONTACTS; i++) {
            if (c->down[i] && !cur[i]) {
                rep.c[k].tip = 0; rep.c[k].cid = (UCHAR)i; rep.c[k].x = c->lx[i]; rep.c[k].y = c->ly[i];
                k++; c->hbLift++;
            }
        }
        if (k) rep.count = (UCHAR)k;
        /* commit the contact state only when HID took the report: a dropped lift is re-sent next poll (no stuck contact) */
        if (!k || SendReport(c, &rep)) for (i = 0; i < 10; i++) c->down[i] = cur[i];
        if (n) c->lastReport = now.QuadPart;
    }
    if (n) c->hbTouch++;
rearm:
    if (c->polling) WdfTimerStart(t, WDF_REL_TIMEOUT_IN_MS(c->pollMs));
}

/* Full controller bring-up: pins, chip id, firmware download, reset state, FW info. Used at D0 entry and by the
   drop-out recovery in NtPoll (passive level: file I/O and sleeps). Sets c->fwOk on success. */
static VOID BringUp(PDEV_CTX c)
{
    static const PCWSTR fwPath = L"\\SystemRoot\\System32\\drivers\\nt36532_boe.bin";  /* panel n83_35_02_0a BOE */
    UCHAR b[40] = { 0 }, *fw = NULL; ULONG len = 0; NTSTATUS st;
    LARGE_INTEGER u0 = KeQueryPerformanceCounter(NULL), uf;
    c->fwOk = FALSE;
    c->bringups++; c->bringupFails++;   /* undone below on success */
    BbInit(c);
    if (!Identify(c)) { LOG("no NT36532 answer - stop"); return; }
    st = LoadFile(fwPath, &fw, &len);
    LOG("firmware %ws st=%08X len=%lu", fwPath, st, len);
    if (!NT_SUCCESS(st)) return;
    st = Download(c, fw, len);
    ExFreePool(fw);
    LOG("download -> %08X", st);
    if (!NT_SUCCESS(st)) return;
    c->fwOk = TRUE;

    CheckResetState(c, RESET_STATE_REK, 50);
    NvtRead(c, EVENT_BUF_ADDR | EV_FWINFO, b, 38);
    if ((UCHAR)(b[0] + b[1]) == 0xFF) {
        c->absX = (USHORT)((b[4] << 8) | b[5]); c->absY = (USHORT)((b[6] << 8) | b[7]);
        LOG("fw info: ver=%02X x_num=%u y_num=%u abs_x=%u abs_y=%u", b[0], b[2], b[3], c->absX, c->absY);
        /* abs_x/abs_y = coordinate count; HID reads the descriptor after this lower filter's D0 entry */
        if (c->absX >= 1000 && c->absY >= 1000) SetLogicalMax((USHORT)(c->absX - 1), (USHORT)(c->absY - 1));
    } else {
        LOG("fw info invalid (%02X %02X): keeping %u x %u", b[0], b[1], g_lx, g_ly);
    }
    c->deadPolls = 0; c->rstBad = 0; c->bringupFails--;
    { LARGE_INTEGER t; KeQuerySystemTimePrecise(&t); c->upAt = t.QuadPart; c->fdAfterMs = 0; }
    c->csMaxUs = 0; c->csLong = 0; c->fdCsMaxUs = 0;
    c->upMs = (ULONG)((KeQueryPerformanceCounter(&uf).QuadPart - u0.QuadPart) * 1000 / uf.QuadPart);
    RtlZeroMemory(c->down, sizeof(c->down));
}

NTSTATUS DriverEntry(PDRIVER_OBJECT drv, PUNICODE_STRING path)
{
    WDF_DRIVER_CONFIG cfg;
    WDF_DRIVER_CONFIG_INIT(&cfg, NtDeviceAdd);
    return WdfDriverCreate(drv, path, WDF_NO_OBJECT_ATTRIBUTES, &cfg, WDF_NO_HANDLE);
}

NTSTATUS NtDeviceAdd(WDFDRIVER drv, PWDFDEVICE_INIT init)
{
    WDF_PNPPOWER_EVENT_CALLBACKS pnp; WDF_OBJECT_ATTRIBUTES a; WDFDEVICE dev; NTSTATUS st;
    WDF_TIMER_CONFIG tc; WDF_OBJECT_ATTRIBUTES ta; WDF_IO_QUEUE_CONFIG qc; WDFQUEUE q;
    UNREFERENCED_PARAMETER(drv);
    WdfFdoInitSetFilter(init);         /* lower filter below mshidkmdf */
    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&pnp);
    pnp.EvtDevicePrepareHardware = NtPrepare;
    pnp.EvtDeviceReleaseHardware = NtRelease;
    pnp.EvtDeviceD0Entry = NtD0Entry;
    pnp.EvtDeviceD0Exit = NtD0Exit;
    WdfDeviceInitSetPnpPowerEventCallbacks(init, &pnp);
    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&a, DEV_CTX);
    st = WdfDeviceCreate(&init, &a, &dev);
    if (!NT_SUCCESS(st)) return st;
    WDF_TIMER_CONFIG_INIT(&tc, NtPoll);   /* passive timers cannot be periodic: one-shot, re-armed in NtPoll */
    tc.AutomaticSerialization = FALSE;
    WDF_OBJECT_ATTRIBUTES_INIT(&ta);
    ta.ParentObject = dev;
    ta.ExecutionLevel = WdfExecutionLevelPassive;
    st = WdfTimerCreate(&tc, &ta, &GetCtx(dev)->poll);
    if (!NT_SUCCESS(st)) { LOG("poll timer create failed %08X", st); return st; }
    WDF_IO_QUEUE_CONFIG_INIT_DEFAULT_QUEUE(&qc, WdfIoQueueDispatchParallel);
    qc.EvtIoInternalDeviceControl = NtIoctl;
    st = WdfIoQueueCreate(dev, &qc, WDF_NO_OBJECT_ATTRIBUTES, &q);
    if (!NT_SUCCESS(st)) { LOG("default queue st=%08X", st); return st; }
    WDF_IO_QUEUE_CONFIG_INIT(&qc, WdfIoQueueDispatchManual);
    qc.PowerManaged = WdfFalse;
    st = WdfIoQueueCreate(dev, &qc, WDF_NO_OBJECT_ATTRIBUTES, &GetCtx(dev)->readQ);
    if (!NT_SUCCESS(st)) LOG("read queue st=%08X", st);
    return st;
}

NTSTATUS NtPrepare(WDFDEVICE dev, WDFCMRESLIST raw, WDFCMRESLIST xl)
{
    PDEV_CTX c = GetCtx(dev); ULONG i;
    UNREFERENCED_PARAMETER(raw);
    for (i = 0; i < WdfCmResourceListGetCount(xl) && !c->tlmm; i++) {
        PCM_PARTIAL_RESOURCE_DESCRIPTOR r = WdfCmResourceListGetDescriptor(xl, i);
        if (r->Type != CmResourceTypeMemory) continue;
        if ((ULONGLONG)r->u.Memory.Start.QuadPart != TLMM_PHYS || r->u.Memory.Length < TLMM_MIN_LEN) {
            LOG("mem %I64X len %lX is not the ruan TLMM (0x0F100000, >= 0x%X) - not touching it", r->u.Memory.Start.QuadPart, r->u.Memory.Length, TLMM_MIN_LEN);
            return STATUS_SUCCESS;
        }
        c->tlmmLen = r->u.Memory.Length;
        c->tlmm = (PUCHAR)MmMapIoSpaceEx(r->u.Memory.Start, c->tlmmLen, PAGE_READWRITE | PAGE_NOCACHE);
        LOG("TLMM %I64X len %lX mapped=%p", r->u.Memory.Start.QuadPart, c->tlmmLen, c->tlmm);
    }
    return STATUS_SUCCESS;
}

static VOID StopPolling(PDEV_CTX c)
{
    c->polling = FALSE;
    if (c->poll) WdfTimerStop(c->poll, TRUE);
    if (c->timerRes) { ExSetTimerResolution(0, FALSE); c->timerRes = FALSE; }
}

NTSTATUS NtRelease(WDFDEVICE dev, WDFCMRESLIST xl)
{
    PDEV_CTX c = GetCtx(dev); UNREFERENCED_PARAMETER(xl);
    StopPolling(c);
    if (c->tlmm) { MmUnmapIoSpace(c->tlmm, c->tlmmLen); c->tlmm = NULL; }
    return STATUS_SUCCESS;
}

NTSTATUS NtD0Exit(WDFDEVICE dev, WDF_POWER_DEVICE_STATE target)
{
    PDEV_CTX c = GetCtx(dev);
    LOG("D0 exit -> D%d (polling stops)", (int)target - 1);
    StopPolling(c);
    LiftAll(c);
    return STATUS_SUCCESS;
}

NTSTATUS NtD0Entry(WDFDEVICE dev, WDF_POWER_DEVICE_STATE prev)
{
    PDEV_CTX c = GetCtx(dev);
    LOG("D0 entry (from D%d)", (int)prev - 1);
    if (!c->tlmm) return STATUS_SUCCESS;
    {   /* experiment knobs, Device Parameters DWORDs; defaults = the tested behaviour */
        WDFKEY key; UNICODE_STRING n; ULONG v;
        c->pollMs = POLL_MS; c->hostCmd = 0xAE; c->fdReload = 1; c->clearLen = 7; c->fastDl = 1; c->intPull = 1; c->fastRd = 1; c->dpuProbe = 0;   /* FastRd: reads with CS low ~2.2 ms killed the fw (0xFD) ~1.3 s after boot; ~1.1 ms keeps it alive */   /* FastDl: 2.7 s download, chip CRC passes first try (6.7 s without) */
        if (NT_SUCCESS(WdfDeviceOpenRegistryKey(dev, PLUGPLAY_REGKEY_DEVICE, KEY_READ, WDF_NO_OBJECT_ATTRIBUTES, &key))) {
            RtlInitUnicodeString(&n, L"PollMs");   if (NT_SUCCESS(WdfRegistryQueryULong(key, &n, &v)) && v >= 1 && v <= 100) c->pollMs = v;
            RtlInitUnicodeString(&n, L"HostCmd");  if (NT_SUCCESS(WdfRegistryQueryULong(key, &n, &v)) && v <= 0xFF) c->hostCmd = v;
            RtlInitUnicodeString(&n, L"FdReload"); if (NT_SUCCESS(WdfRegistryQueryULong(key, &n, &v))) c->fdReload = v;
            RtlInitUnicodeString(&n, L"FastRd");   if (NT_SUCCESS(WdfRegistryQueryULong(key, &n, &v))) c->fastRd = v;
            RtlInitUnicodeString(&n, L"DpuProbe"); if (NT_SUCCESS(WdfRegistryQueryULong(key, &n, &v))) c->dpuProbe = v;
            RtlInitUnicodeString(&n, L"IntPull");  if (NT_SUCCESS(WdfRegistryQueryULong(key, &n, &v))) c->intPull = v;
            RtlInitUnicodeString(&n, L"FastDl");   if (NT_SUCCESS(WdfRegistryQueryULong(key, &n, &v))) c->fastDl = v;
            RtlInitUnicodeString(&n, L"ClearLen"); if (NT_SUCCESS(WdfRegistryQueryULong(key, &n, &v)) && v >= 1 && v <= 16) c->clearLen = v;
            WdfRegistryClose(key);
        }
    }
    if (c->dpuProbe) {   /* read-only: INTF1 (0x0AE36000) timing engine 0x6C, frame count enable 0xA8, frame count 0xAC x2 */
        PHYSICAL_ADDRESS pa; volatile ULONG *r; pa.QuadPart = 0x0AE36000;
        r = (volatile ULONG *)MmMapIoSpaceEx(pa, 0x1000, PAGE_READWRITE | PAGE_NOCACHE);
        if (r) {
            c->intf1En = READ_REGISTER_ULONG(r + 0x6C / 4); c->intf1CntEn = READ_REGISTER_ULONG(r + 0xA8 / 4);
            c->intf1C0 = READ_REGISTER_ULONG(r + 0xAC / 4); SleepMs(100); c->intf1C1 = READ_REGISTER_ULONG(r + 0xAC / 4);
            MmUnmapIoSpace((PVOID)r, 0x1000);
        }
    }
    BringUp(c);                        /* never fail start during bring-up */
    if (!c->fwOk) { c->fwOk = TRUE; c->rstBad = WD_BAD_CHECKS; c->lastCause = "startfail"; }   /* poll anyway: the watchdog retries */
    /* shortcut: a relative 8 ms timer rounds up to the 15.6 ms tick; ask for 1 ms ticks while polling. Use the GPIO54 irq later. */
    ExSetTimerResolution(10000, TRUE);
    c->timerRes = TRUE;
    c->polling = TRUE;
    WdfTimerStart(c->poll, WDF_REL_TIMEOUT_IN_MS(50));
    LOG("polling every %u ms", POLL_MS);
    return STATUS_SUCCESS;
}
