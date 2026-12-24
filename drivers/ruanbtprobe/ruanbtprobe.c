/*
 * ruanbtprobe.c - READ-ONLY Bluetooth UART state probe for ruan (SM7435) under Windows (KMDF, Root\RuanBtProbe).
 * On device start, 3 samples 1 s apart into HKLM\...\Services\ruanbtprobe\Parameters\Log (REG_MULTI_SZ, flushed per line):
 * GCC QUP1 votes + SE5 CBCR/RCG, TLMM gpio14-17 (CTS/RTS/TX/RX), gpio35 BT_EN, gpio61 SW_CTRL, and the SE5 GENI registers.
 * SE5 is read only when its CBCR says CLK_OFF = 0 (an unclocked SE read can reset the SoC). NO register writes.
 * Addresses: research/bluetooth.md (gcc-parrot.c offsets, GCC base 0x100000; TLMM 0x0F100000 + 0x1000 * n; SE5 0x0A94000).
 */
#include <ntddk.h>
#include <wdf.h>
#include <ntstrsafe.h>
#include <stdarg.h>

enum { P_GCC_SE, P_GCC_VOTE, P_G14, P_G15, P_G16, P_G17, P_G35, P_G61, P_SE5, NPAGE };
static const ULONGLONG pagePa[NPAGE] = { 0x00128000ull, 0x00162000ull, 0x0F10E000ull, 0x0F10F000ull, 0x0F110000ull, 0x0F111000ull,
                                         0x0F123000ull, 0x0F13D000ull, 0x00A94000ull };
static PUCHAR va[NPAGE];
#define RD(p, off) READ_REGISTER_ULONG((volatile ULONG *)(va[p] + (off)))
#define LOG_CHARS 16000u
static WCHAR logBuf[LOG_CHARS];
static ULONG logLen;
static WDFKEY wkey;
static HANDLE key;

static VOID Say(const char *fmt, ...)
{
    char a[400]; va_list ap; ULONG i; UNICODE_STRING n;
    va_start(ap, fmt); RtlStringCchVPrintfA(a, sizeof a, fmt, ap); va_end(ap);
    if (!key || logLen + sizeof a + 2 >= LOG_CHARS) return;
    for (i = 0; a[i]; i++) logBuf[logLen++] = (WCHAR)(UCHAR)a[i];
    logBuf[logLen++] = 0; logBuf[logLen] = 0;
    RtlInitUnicodeString(&n, L"Log");
    ZwSetValueKey(key, &n, 0, REG_MULTI_SZ, logBuf, (logLen + 1) * sizeof(WCHAR));
    ZwFlushKey(key);   /* a SoC reset keeps every line up to the read that killed it */
}

static VOID Sample(ULONG t)
{
    ULONG cbcr = RD(P_GCC_SE, 0x610), vote = RD(P_GCC_VOTE, 0x008);
    Say("t%u gcc vote %08x (2x%u core%u mahb%u sahb%u s5%u) se5 cbcr %08x clk_off%u en%u rcg cmd %08x cfg %08x", t, vote,
        (vote >> 18) & 1, (vote >> 19) & 1, (vote >> 20) & 1, (vote >> 21) & 1, (vote >> 27) & 1, cbcr, cbcr >> 31, cbcr & 1,
        RD(P_GCC_SE, 0x618), RD(P_GCC_SE, 0x61C));
    Say("t%u tlmm cts14 %08x/%u rts15 %08x/%u tx16 %08x/%u rx17 %08x/%u bt_en35 %08x io %08x sw_ctrl61 io %08x", t,
        RD(P_G14, 0), RD(P_G14, 4) & 1, RD(P_G15, 0), RD(P_G15, 4) & 1, RD(P_G16, 0), RD(P_G16, 4) & 1, RD(P_G17, 0), RD(P_G17, 4) & 1,
        RD(P_G35, 0), RD(P_G35, 4), RD(P_G61, 4));
    if (cbcr >> 31) { Say("t%u se5 clock OFF: SE5 registers not read", t); return; }
    Say("t%u se5 fw_rev %08x status %08x m_clk %08x s_clk %08x dma_mode %08x m_irq %08x s_irq %08x tx_fifo %08x rx_fifo %08x"
        " m_irq_en %08x s_irq_en %08x", t, RD(P_SE5, 0x68), RD(P_SE5, 0x40), RD(P_SE5, 0x48), RD(P_SE5, 0x4C), RD(P_SE5, 0x258),
        RD(P_SE5, 0x610), RD(P_SE5, 0x640), RD(P_SE5, 0x800), RD(P_SE5, 0x804), RD(P_SE5, 0x614), RD(P_SE5, 0x644));
}

static VOID Unmap(VOID)
{
    unsigned p;
    for (p = 0; p < NPAGE; p++) if (va[p]) { MmUnmapIoSpace(va[p], PAGE_SIZE); va[p] = NULL; }
}

NTSTATUS BtPrepare(WDFDEVICE dev, WDFCMRESLIST raw, WDFCMRESLIST xl)
{
    unsigned p; ULONG t; LARGE_INTEGER sec;
    UNREFERENCED_PARAMETER(dev); UNREFERENCED_PARAMETER(raw); UNREFERENCED_PARAMETER(xl);
    if (!NT_SUCCESS(WdfDriverOpenParametersRegistryKey(WdfGetDriver(), KEY_READ | KEY_WRITE, WDF_NO_OBJECT_ATTRIBUTES, &wkey))) wkey = NULL;
    key = wkey ? WdfRegistryWdmGetHandle(wkey) : NULL;
    logLen = 0;
    for (p = 0; p < NPAGE; p++) {
        PHYSICAL_ADDRESS pa; pa.QuadPart = (LONGLONG)pagePa[p];
        va[p] = (PUCHAR)MmMapIoSpaceEx(pa, PAGE_SIZE, PAGE_READWRITE | PAGE_NOCACHE);
        if (!va[p]) { Say("map %I64x failed: nothing read", pagePa[p]); Unmap(); return STATUS_SUCCESS; }
    }
    sec.QuadPart = -10000000ll;
    Say("start (read-only)");
    for (t = 0; t < 3; t++) { Sample(t); KeDelayExecutionThread(KernelMode, FALSE, &sec); }
    Say("done");
    Unmap();
    return STATUS_SUCCESS;
}

NTSTATUS BtRelease(WDFDEVICE dev, WDFCMRESLIST xl)
{
    UNREFERENCED_PARAMETER(dev); UNREFERENCED_PARAMETER(xl);
    Unmap();
    if (wkey) { WdfRegistryClose(wkey); wkey = NULL; key = NULL; }
    return STATUS_SUCCESS;
}

NTSTATUS BtDeviceAdd(WDFDRIVER drv, PWDFDEVICE_INIT init)
{
    WDF_PNPPOWER_EVENT_CALLBACKS pnp; WDFDEVICE dev;
    UNREFERENCED_PARAMETER(drv);
    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&pnp);
    pnp.EvtDevicePrepareHardware = BtPrepare;
    pnp.EvtDeviceReleaseHardware = BtRelease;
    WdfDeviceInitSetPnpPowerEventCallbacks(init, &pnp);
    return WdfDeviceCreate(&init, WDF_NO_OBJECT_ATTRIBUTES, &dev);
}

DRIVER_INITIALIZE DriverEntry;
NTSTATUS DriverEntry(PDRIVER_OBJECT drv, PUNICODE_STRING path)
{
    WDF_DRIVER_CONFIG cfg;
    WDF_DRIVER_CONFIG_INIT(&cfg, BtDeviceAdd);
    return WdfDriverCreate(drv, path, WDF_NO_OBJECT_ATTRIBUTES, &cfg, WDF_NO_HANDLE);
}
