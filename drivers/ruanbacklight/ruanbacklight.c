/*
 * ruanbacklight.c - Redmi Pad Pro 5G (ruan, SM7435) panel brightness for Windows ARM64 (KMDF).
 *
 * The backlight is a Silergy SY7758 at I2C 0x2E on QUP0 SE1 (GENI, 0x00984000), not PMIC WLED (disabled in the DT) and not a
 * DSI DCS command. Port of macOS RuanBacklight.cpp (sy7758 + polled GENI FIFO I2C, proven on device): the bootloader leaves
 * the engine clocked with I2C firmware and its SCL timing; we check the clocks (GCC CBCR bit 31, read-only) and the firmware
 * protocol before the first SE access, set FIFO mode + byte packing as macOS does, then only:
 *   reads  SY7758 0x03 DEV_ID, 0x10/0x11 BRT_L/BRT_H, 0x01 DEV_CTL
 *   writes SY7758 0x10/0x11 (12-bit level) and, once, DEV_CTL bits 2:1 = 2 (brightness from the I2C register instead of the
 *          panel PWM the bootloader left; without it the level registers change nothing on screen, macOS comment).
 * Nothing at load: the SE and the chip are first touched by the first IOCTL.
 * Two SY7758s (Android probe 2026-12-03: i2c@984000 SE1 and i2c@990000 SE4, both 0x2E, both bound to sy7758, one
 * panel0-backlight; identical DT nodes): GET uses chip 1 only; every SET (and the one DEV_CTL mode write) goes to chip 1, then
 * is mirrored to chip 2 (Mirror). Chip 2 problems are only reported (se4= in the status), never fail the SET.
 *
 * Windows interface: BasicDisplay has no brightness interface (no DXGK_BRIGHTNESS_INTERFACE, not an ACPI-bound adapter, so
 * monitor.sys never evaluates _BCL/_BCM), so the Windows slider cannot be served. Instead \\.\RuanBacklight (admin/SYSTEM only):
 *   IOCTL_RUANBL_GET  out: ULONG percent, ULONG chip level
 *   IOCTL_RUANBL_SET  in:  ULONG percent 0..100 -> chip level 16..1600 (macOS cap; never fully dark); 0xFFFFFFFF = level 0 (power key off)
 * ACPI: \_SB.BKL0, _HID RUAN0004, Memory32Fixed SE 0x00984000/0x4000, GCC pages 0x00127000/0x1000 and 0x00133000/0x1000,
 *       SE4 0x00990000/0x4000 (optional: without it chip 1 only). GCC_QUPV3_WRAP0_S4_CLK CBCR 0x274DC (gcc-parrot.c).
 * Status: HKLM\SYSTEM\CurrentControlSet\Enum\ACPI\RUAN0004\0\Device Parameters\RuanBacklightStatus.
 */
#include <ntddk.h>
#include <wdf.h>
#include <ntstrsafe.h>

#define LOG(fmt, ...) DbgPrintEx(DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL, "ruanbacklight: " fmt "\n", __VA_ARGS__)

#define IOCTL_RUANBL_GET CTL_CODE(0x8001, 0x800, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_RUANBL_SET CTL_CODE(0x8001, 0x801, METHOD_BUFFERED, FILE_ANY_ACCESS)

#define SE_PHYS         0x00984000ull
#define SE_LEN          0x4000u
#define GCC_A_PHYS      0x00127000ull    /* CBCR 0x27140 wrap0 S1, 0x27004 / 0x27008 wrap0 M/S AHB */
#define GCC_B_PHYS      0x00133000ull    /* CBCR 0x33000 wrap0 core */
#define CLK_OFF         (1u << 31)

#define SE4_PHYS        0x00990000ull    /* QUP0 SE4: second SY7758 */
#define SY_ADDR         0x2E
#define SY_DEV_CTL      0x01
#define SY_DEV_ID       0x03
#define SY_BRT_L        0x10
#define SY_BRT_H        0x11
#define LVL_MIN         16u              /* macOS min_level: never fully dark, no way back */
#define RUANBL_OFF      0xFFFFFFFFu      /* SET value: level 0 = backlight dark (power key); a later SET percent restores */
#define LVL_CAP         1600u            /* macOS s_hw_max: chip level at 100 % (chip max 4095) */
#define MSG_LEN         96

enum {   /* GENI (qcom-geni-se.h, i2c-qcom-geni.c), as RuanBacklight.cpp */
    GENI_STATUS = 0x040, GENI_FW_REVISION_RO = 0x068, GENI_DMA_MODE_EN = 0x258,
    GENI_TX_PACKING_CFG0 = 0x260, GENI_TX_PACKING_CFG1 = 0x264, I2C_TX_TRANS_LEN = 0x26c, I2C_RX_TRANS_LEN = 0x270,
    GENI_RX_PACKING_CFG0 = 0x284, GENI_RX_PACKING_CFG1 = 0x288, GENI_M_CMD0 = 0x600, GENI_M_CMD_CTRL = 0x604,
    GENI_M_IRQ_STATUS = 0x610, GENI_M_IRQ_EN = 0x614, GENI_M_IRQ_CLEAR = 0x618, GENI_TX_FIFO = 0x700, GENI_RX_FIFO = 0x780,
    GENI_RX_FIFO_STATUS = 0x804, SE_IRQ_EN = 0xe1c,
};
#define M_CMD_DONE      (1u << 0)
#define M_CMD_CANCEL    (1u << 4)
#define M_CMD_ABORT     (1u << 5)
#define M_I2C_ERRORS    ((1u << 1) | (1u << 2) | (1u << 3) | (1u << 5) | (1u << 10) | (1u << 12) | (1u << 13))
#define I2C_WRITE       (1u << 27)
#define I2C_READ        (2u << 27)
#define STOP_STRETCH    (1u << 2)
#define PROTO_I2C       3

typedef struct _DEV_CTX {
    PUCHAR se, se4, gccA, gccB;              /* se = chip 1 (SE1), se4 = chip 2 (SE4) */
    BOOLEAN ready, regMode, se4Ready, se4Dead, regMode4;
    UCHAR devId, ctl, devId4, ctl4;
    ULONG level, bootLevel, lastIrq, errors;   /* lastIrq/errors: both chips */
    char status[MSG_LEN], se4m[MSG_LEN];
} DEV_CTX, *PDEV_CTX;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(DEV_CTX, GetCtx)

DRIVER_INITIALIZE DriverEntry;
EVT_WDF_DRIVER_DEVICE_ADD BlDeviceAdd;
EVT_WDF_DEVICE_PREPARE_HARDWARE BlPrepare;
EVT_WDF_DEVICE_RELEASE_HARDWARE BlRelease;
EVT_WDF_IO_QUEUE_IO_DEVICE_CONTROL BlIoctl;

static __forceinline ULONG Rd(PUCHAR se, ULONG o) { return READ_REGISTER_ULONG((volatile ULONG *)(se + o)); }
static __forceinline VOID Wr(PUCHAR se, ULONG o, ULONG v) { WRITE_REGISTER_ULONG((volatile ULONG *)(se + o), v); }

/* ---------------- polled GENI FIFO I2C (RuanBacklight.cpp geni_recover / geni_i2c) ---------------- */
static VOID GeniRecover(PUCHAR se)
{
    int i;
    Wr(se, GENI_M_CMD_CTRL, 1u << 2);   /* cancel, then abort if cancel does not finish */
    for (i = 0; i < 1000 && !(Rd(se, GENI_M_IRQ_STATUS) & M_CMD_CANCEL); i++) KeStallExecutionProcessor(10);
    if (!(Rd(se, GENI_M_IRQ_STATUS) & M_CMD_CANCEL)) {
        Wr(se, GENI_M_CMD_CTRL, 1u << 1);
        for (i = 0; i < 1000 && !(Rd(se, GENI_M_IRQ_STATUS) & M_CMD_ABORT); i++) KeStallExecutionProcessor(10);
    }
    for (i = 0; i < 16 && (Rd(se, GENI_RX_FIFO_STATUS) & 0x01ffffff); i++) (void)Rd(se, GENI_RX_FIFO);
    Wr(se, GENI_M_IRQ_CLEAR, 0xffffffff);
}

/* One I2C command: write n (1..2) bytes or read one byte. 0, or the M_IRQ status that failed (all ones = timeout). */
static ULONG Geni(PDEV_CTX c, PUCHAR se, ULONG op, const UCHAR *tx, ULONG n, UCHAR *rx, ULONG params)
{
    ULONG st = 0, i, word = 0;
    for (i = 0; Rd(se, GENI_STATUS) & 1; i++) {   /* a previous command still running */
        if (i > 200) { GeniRecover(se); break; }
        KeStallExecutionProcessor(50);
    }
    Wr(se, GENI_M_IRQ_CLEAR, 0xffffffff);
    Wr(se, op == I2C_WRITE ? I2C_TX_TRANS_LEN : I2C_RX_TRANS_LEN, op == I2C_WRITE ? n : 1);
    Wr(se, GENI_M_CMD0, op | ((ULONG)SY_ADDR << 9) | params);
    if (op == I2C_WRITE) {
        for (i = 0; i < n; i++) word |= (ULONG)tx[i] << (8 * i);
        Wr(se, GENI_TX_FIFO, word);
    }
    for (i = 0; i < 20000; i++) {                  /* ~20 ms, as macOS */
        st = Rd(se, GENI_M_IRQ_STATUS);
        if (st & M_I2C_ERRORS) break;
        if (st & M_CMD_DONE) {
            if (rx) {
                if (!(Rd(se, GENI_RX_FIFO_STATUS) & 0x01ffffff)) break;
                *rx = (UCHAR)Rd(se, GENI_RX_FIFO);
            }
            Wr(se, GENI_M_IRQ_CLEAR, st);
            return 0;
        }
        KeStallExecutionProcessor(1);
    }
    c->lastIrq = st ? st : 0xffffffffu;
    c->errors++;
    GeniRecover(se);
    return c->lastIrq;
}

static ULONG SyWrite(PDEV_CTX c, PUCHAR se, UCHAR reg, UCHAR v) { UCHAR b[2]; b[0] = reg; b[1] = v; return Geni(c, se, I2C_WRITE, b, 2, NULL, 0); }
static ULONG SyRead(PDEV_CTX c, PUCHAR se, UCHAR reg, UCHAR *v)
{
    ULONG e = Geni(c, se, I2C_WRITE, &reg, 1, NULL, STOP_STRETCH);   /* register address, repeated start */
    return e ? e : Geni(c, se, I2C_READ, NULL, 0, v, 0);
}

static VOID Publish(WDFDEVICE dev, PDEV_CTX c)
{
    WCHAR line[320]; WDFKEY key; UNICODE_STRING name, val;
    RtlStringCchPrintfW(line, ARRAYSIZE(line), L"%S; level=%lu boot=%lu id=%02X ctl=%02X regmode=%d errors=%lu lastirq=%08lX; se4=%S",
        c->status, c->level, c->bootLevel, c->devId, c->ctl, c->regMode, c->errors, c->lastIrq, c->se4m);
    if (!NT_SUCCESS(WdfDeviceOpenRegistryKey(dev, PLUGPLAY_REGKEY_DEVICE, KEY_SET_VALUE, WDF_NO_OBJECT_ATTRIBUTES, &key))) return;
    RtlInitUnicodeString(&name, L"RuanBacklightStatus");
    RtlInitUnicodeString(&val, line);
    WdfRegistryAssignUnicodeString(key, &name, &val);
    WdfRegistryClose(key);
}

#define TELL(m, ...) (RtlStringCchPrintfA((m), MSG_LEN, __VA_ARGS__), LOG("%s", (m)))
#define SAY(c, ...) TELL((c)->status, __VA_ARGS__)

/* FIFO mode, polled (interrupt masked at the GIC), byte packing as Linux I2C; divider and SCL timing stay the bootloader's */
static VOID GeniSetup(PUCHAR se)
{
    Wr(se, GENI_DMA_MODE_EN, Rd(se, GENI_DMA_MODE_EN) & ~1u);
    Wr(se, SE_IRQ_EN, Rd(se, SE_IRQ_EN) | 0xf);
    Wr(se, GENI_M_IRQ_EN, Rd(se, GENI_M_IRQ_EN) | 0x7fc07e7f);
    Wr(se, GENI_TX_PACKING_CFG0, 0x0007f8fe);
    Wr(se, GENI_TX_PACKING_CFG1, 0x000ffefe);
    Wr(se, GENI_RX_PACKING_CFG0, 0x0007f8fe);
    Wr(se, GENI_RX_PACKING_CFG1, 0x000ffefe);
}

/* RuanBacklight.cpp map_checked_se + ruan_backlight_init, minus the level and mode writes (those wait for a SET). Chip 1 only. */
static BOOLEAN Ready(PDEV_CTX c)
{
    static const struct { int b; ULONG off; } cbcr[] = { {0, 0x140}, {0, 0x004}, {0, 0x008}, {1, 0x000} };
    ULONG i, v, e; UCHAR lo = 0, hi = 0;
    if (c->ready) return TRUE;
    if (!c->se || !c->gccA || !c->gccB) { SAY(c, "resources missing (se %p gcc %p %p)", c->se, c->gccA, c->gccB); return FALSE; }
    for (i = 0; i < ARRAYSIZE(cbcr); i++) {   /* a gated QUP block can bus-fault on access: check every clock first */
        v = READ_REGISTER_ULONG((volatile ULONG *)((cbcr[i].b ? c->gccB : c->gccA) + cbcr[i].off));
        if (v & CLK_OFF) { SAY(c, "QUP0 clock off (GCC %X = %08lX); SE not touched", (cbcr[i].b ? 0x133000 : 0x127000) + cbcr[i].off, v); return FALSE; }
    }
    v = (Rd(c->se, GENI_FW_REVISION_RO) >> 8) & 0xff;
    if (v != PROTO_I2C) { SAY(c, "SE protocol %lu, not I2C; SE not touched", v); return FALSE; }
    GeniSetup(c->se);
    e = SyRead(c, c->se, SY_DEV_ID, &c->devId);
    if (!e) e = SyRead(c, c->se, SY_BRT_L, &lo);
    if (!e) e = SyRead(c, c->se, SY_BRT_H, &hi);
    if (!e) e = SyRead(c, c->se, SY_DEV_CTL, &c->ctl);
    if (e) { SAY(c, "SY7758 read failed (m_irq %08lX)", e); return FALSE; }
    c->bootLevel = c->level = lo | (ULONG)(hi & 0x0f) << 8;
    c->regMode = ((c->ctl >> 1) & 3) == 2;
    c->ready = TRUE;
    SAY(c, "SY7758 ok");
    return TRUE;
}

/* Level + read back, then (once per chip) DEV_CTL mode = I2C register. 0 = ok; the reason goes to m. */
static ULONG SetLevel(PDEV_CTX c, PUCHAR se, ULONG hw, BOOLEAN *regMode, UCHAR *ctlNow, char *m)
{
    ULONG e; UCHAR lo = 0, hi = 0, ctl = 0;
    e = SyWrite(c, se, SY_BRT_L, (UCHAR)(hw & 0xff));            /* low then high, as sy7758.c */
    if (!e) e = SyWrite(c, se, SY_BRT_H, (UCHAR)((hw >> 8) & 0x0f));
    if (!e) e = SyRead(c, se, SY_BRT_L, &lo);                     /* read back: success means the chip holds the level */
    if (!e) e = SyRead(c, se, SY_BRT_H, &hi);
    if (e) { TELL(m, "level write failed (m_irq %08lX)", e); return e; }
    if ((lo | (ULONG)(hi & 0x0f) << 8) != hw) { c->errors++; TELL(m, "level read back %u, wanted %lu", lo | (hi & 0x0f) << 8, hw); return 1; }
    if (se == c->se) c->level = hw;   /* chip 1 holds it, even if its DEV_CTL step below fails */
    if (!*regMode) {   /* level in place first, then brightness source = I2C register (Linux sy7758_init), other bits kept */
        e = SyRead(c, se, SY_DEV_CTL, &ctl);
        if (!e) e = SyWrite(c, se, SY_DEV_CTL, (UCHAR)((ctl & ~0x06u) | (2u << 1)));
        if (!e) e = SyRead(c, se, SY_DEV_CTL, ctlNow);
        if (e || ((*ctlNow >> 1) & 3) != 2) { TELL(m, "DEV_CTL %02X -> %02X failed (m_irq %08lX)", ctl, *ctlNow, e); return e ? e : 1; }
        *regMode = TRUE;
        TELL(m, "register mode on (DEV_CTL %02X -> %02X)", ctl, *ctlNow);
    }
    return 0;
}

/* Chip 2 (QUP0 SE4, 0x990000, same address 0x2E; Android binds both to sy7758 for one panel0-backlight): mirror of chip 1's
 * writes. Checked on the first SET; if its clock is off, the SE is not I2C or the chip does not answer at init, it is never
 * touched again. Its result never changes the IOCTL status. Only 0x2E is addressed (SE4 also carries the ocp2131 bias at 0x3E). */
static VOID Mirror(PDEV_CTX c, ULONG hw)
{
    ULONG v, e;
    if (c->se4Dead) return;
    if (!c->se4Ready) {
        c->se4Dead = TRUE;
        if (!c->se4) { TELL(c->se4m, "not in _CRS, chip 1 only"); return; }
        v = READ_REGISTER_ULONG((volatile ULONG *)(c->gccA + 0x4dc));   /* GCC_QUPV3_WRAP0_S4_CLK; AHB/core checked in Ready */
        if (v & CLK_OFF) { TELL(c->se4m, "clock off (GCC 1274DC = %08lX); not touched", v); return; }
        v = (Rd(c->se4, GENI_FW_REVISION_RO) >> 8) & 0xff;
        if (v != PROTO_I2C) { TELL(c->se4m, "protocol %lu, not I2C; not touched", v); return; }
        GeniSetup(c->se4);
        e = SyRead(c, c->se4, SY_DEV_ID, &c->devId4);
        if (!e) e = SyRead(c, c->se4, SY_DEV_CTL, &c->ctl4);
        if (e) { TELL(c->se4m, "no answer (m_irq %08lX); chip 1 only", e); return; }
        c->regMode4 = ((c->ctl4 >> 1) & 3) == 2;
        c->se4Dead = FALSE;
        c->se4Ready = TRUE;
    }
    if (!SetLevel(c, c->se4, hw, &c->regMode4, &c->ctl4, c->se4m))
        TELL(c->se4m, "ok level=%lu id=%02X ctl=%02X regmode=%d", hw, c->devId4, c->ctl4, c->regMode4);
}

static NTSTATUS SetPercent(PDEV_CTX c, ULONG pct)
{
    ULONG hw = LVL_MIN + (LVL_CAP - LVL_MIN) * (pct > 100 ? 100 : pct) / 100;
    if (SetLevel(c, c->se, hw, &c->regMode, &c->ctl, c->status)) return STATUS_IO_DEVICE_ERROR;
    Mirror(c, hw);
    return STATUS_SUCCESS;
}

/* Sequential queue: one IOCTL at a time, so no lock around the engine. */
VOID BlIoctl(WDFQUEUE q, WDFREQUEST r, size_t outLen, size_t inLen, ULONG code)
{
    WDFDEVICE dev = WdfIoQueueGetDevice(q); PDEV_CTX c = GetCtx(dev); NTSTATUS st; PULONG buf; size_t info = 0;
    UNREFERENCED_PARAMETER(outLen); UNREFERENCED_PARAMETER(inLen);
    if (code != IOCTL_RUANBL_GET && code != IOCTL_RUANBL_SET) { WdfRequestComplete(r, STATUS_INVALID_DEVICE_REQUEST); return; }
    if (!Ready(c)) { Publish(dev, c); WdfRequestComplete(r, STATUS_DEVICE_NOT_READY); return; }
    if (code == IOCTL_RUANBL_SET) {
        st = WdfRequestRetrieveInputBuffer(r, sizeof(ULONG), (PVOID *)&buf, NULL);
        if (NT_SUCCESS(st) && *buf == RUANBL_OFF) {   /* power key screen-off only (Ruan Fixes); the slider keeps LVL_MIN */
            st = SetLevel(c, c->se, 0, &c->regMode, &c->ctl, c->status) ? STATUS_IO_DEVICE_ERROR : STATUS_SUCCESS;
            if (NT_SUCCESS(st)) Mirror(c, 0);
        } else if (NT_SUCCESS(st)) st = *buf <= 100 ? SetPercent(c, *buf) : STATUS_INVALID_PARAMETER;
    } else {
        st = WdfRequestRetrieveOutputBuffer(r, 2 * sizeof(ULONG), (PVOID *)&buf, NULL);
        if (NT_SUCCESS(st)) {
            ULONG l = c->level < LVL_MIN ? LVL_MIN : c->level > LVL_CAP ? LVL_CAP : c->level;
            buf[0] = (l - LVL_MIN) * 100 / (LVL_CAP - LVL_MIN);
            buf[1] = c->level;
            info = 2 * sizeof(ULONG);
        }
    }
    Publish(dev, c);
    WdfRequestCompleteWithInformation(r, st, info);
}

/* ---------------- KMDF plumbing ---------------- */
NTSTATUS BlPrepare(WDFDEVICE dev, WDFCMRESLIST raw, WDFCMRESLIST xl)
{
    PDEV_CTX c = GetCtx(dev); ULONG i;
    UNREFERENCED_PARAMETER(raw);
    for (i = 0; i < WdfCmResourceListGetCount(xl); i++) {
        PCM_PARTIAL_RESOURCE_DESCRIPTOR d = WdfCmResourceListGetDescriptor(xl, i);
        ULONGLONG base;
        if (d->Type != CmResourceTypeMemory) continue;
        base = (ULONGLONG)d->u.Memory.Start.QuadPart;
        if (base == SE_PHYS && d->u.Memory.Length >= SE_LEN && !c->se)
            c->se = (PUCHAR)MmMapIoSpaceEx(d->u.Memory.Start, SE_LEN, PAGE_READWRITE | PAGE_NOCACHE);
        else if (base == SE4_PHYS && d->u.Memory.Length >= SE_LEN && !c->se4)
            c->se4 = (PUCHAR)MmMapIoSpaceEx(d->u.Memory.Start, SE_LEN, PAGE_READWRITE | PAGE_NOCACHE);
        else if (base == GCC_A_PHYS && d->u.Memory.Length >= PAGE_SIZE && !c->gccA)
            c->gccA = (PUCHAR)MmMapIoSpaceEx(d->u.Memory.Start, PAGE_SIZE, PAGE_READONLY | PAGE_NOCACHE);
        else if (base == GCC_B_PHYS && d->u.Memory.Length >= PAGE_SIZE && !c->gccB)
            c->gccB = (PUCHAR)MmMapIoSpaceEx(d->u.Memory.Start, PAGE_SIZE, PAGE_READONLY | PAGE_NOCACHE);
        else LOG("mem %I64X len %lX is not ours - ignored", base, d->u.Memory.Length);
    }
    RtlStringCchCopyA(c->status, sizeof(c->status), "loaded, chip not touched yet");
    RtlStringCchCopyA(c->se4m, sizeof(c->se4m), "not touched yet (first SET)");
    LOG("se %p se4 %p gcc %p %p", c->se, c->se4, c->gccA, c->gccB);
    return STATUS_SUCCESS;   /* missing resources show up as DEVICE_NOT_READY on the IOCTLs */
}

NTSTATUS BlRelease(WDFDEVICE dev, WDFCMRESLIST xl)
{
    PDEV_CTX c = GetCtx(dev); UNREFERENCED_PARAMETER(xl);
    if (c->se) { MmUnmapIoSpace(c->se, SE_LEN); c->se = NULL; }
    if (c->gccA) { MmUnmapIoSpace(c->gccA, PAGE_SIZE); c->gccA = NULL; }
    if (c->gccB) { MmUnmapIoSpace(c->gccB, PAGE_SIZE); c->gccB = NULL; }
    if (c->se4) { MmUnmapIoSpace(c->se4, SE_LEN); c->se4 = NULL; }
    c->ready = c->se4Ready = c->se4Dead = FALSE;
    return STATUS_SUCCESS;
}

NTSTATUS BlDeviceAdd(WDFDRIVER drv, PWDFDEVICE_INIT init)
{
    WDF_PNPPOWER_EVENT_CALLBACKS pnp; WDF_OBJECT_ATTRIBUTES a; WDFDEVICE dev; NTSTATUS st; WDF_IO_QUEUE_CONFIG qc;
    DECLARE_CONST_UNICODE_STRING(link, L"\\DosDevices\\RuanBacklight");
    UNREFERENCED_PARAMETER(drv);
    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&pnp);
    pnp.EvtDevicePrepareHardware = BlPrepare;
    pnp.EvtDeviceReleaseHardware = BlRelease;
    WdfDeviceInitSetPnpPowerEventCallbacks(init, &pnp);
    WdfDeviceInitSetDeviceType(init, FILE_DEVICE_UNKNOWN);
    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&a, DEV_CTX);
    st = WdfDeviceCreate(&init, &a, &dev);
    if (!NT_SUCCESS(st)) return st;
    st = WdfDeviceCreateSymbolicLink(dev, &link);   /* access: the INF's Security (SYSTEM + Administrators) */
    if (!NT_SUCCESS(st)) return st;
    WDF_IO_QUEUE_CONFIG_INIT_DEFAULT_QUEUE(&qc, WdfIoQueueDispatchSequential);
    qc.EvtIoDeviceControl = BlIoctl;
    return WdfIoQueueCreate(dev, &qc, WDF_NO_OBJECT_ATTRIBUTES, WDF_NO_HANDLE);
}

NTSTATUS DriverEntry(PDRIVER_OBJECT drv, PUNICODE_STRING path)
{
    WDF_DRIVER_CONFIG cfg;
    WDF_DRIVER_CONFIG_INIT(&cfg, BlDeviceAdd);
    return WdfDriverCreate(drv, path, WDF_NO_OBJECT_ATTRIBUTES, &cfg, WDF_NO_HANDLE);
}
