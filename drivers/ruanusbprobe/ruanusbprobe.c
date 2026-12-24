/*
 * ruanusbprobe.c - READ-ONLY USB state probe for ruan (SM7435) under Windows (KMDF, Root\RuanUsbProbe).
 * On device start: a system thread samples, once per second for 60 s, the xHCI operational registers (USBCMD, USBSTS, PORTSC1/2),
 * the dwc3 globals and the Qualcomm qscratch glue, decoded, one line per sample into
 * HKLM\SYSTEM\CurrentControlSet\Services\ruanusbprobe\Parameters\Log (REG_MULTI_SZ, flushed per line).
 * Rules: three 4 KiB pages mapped (0x0A600000 xHCI cap/op, 0x0A60C000 dwc3 globals, 0x0A6F8000 qscratch), 32-bit reads only,
 * NO register writes anywhere. Offsets: xHCI 1.1 spec (op = cap + CAPLENGTH, PORTSC n = op + 0x400 + 0x10*(n-1)); dwc3 core.h
 * (GCTL 0xC110, GSTS 0xC118, GDBGLTSSM 0xC164, GUSB2PHYCFG 0xC200, GUSB3PIPECTL 0xC2C0); dwc3-qcom.c qscratch at 0xA6F8800
 * (HS_PHY_CTRL +0x10, SS_PHY_CTRL +0x30, PWR_EVNT_IRQ_STAT +0x58).
 */
#include <ntddk.h>
#include <wdf.h>
#include <ntstrsafe.h>
#include <stdarg.h>

enum {P_XHCI, P_DWC3, P_QSCR, P_EUD, P_PHY, NPAGE};
/* v2 (windows/ session): + EUD mode_mgr2 0x088E2000 (EUD_EN2 bit 0; phy-msm-snps-hs.c reads it unconditionally) and the SNPS femto
 * HS PHY 0x088E3000 (offsets from phy-msm-snps-hs.c). Still read-only. */
static const ULONGLONG pagePa[NPAGE] = {0x0A600000ull, 0x0A60C000ull, 0x0A6F8000ull, 0x088E2000ull, 0x088E3000ull};
static PUCHAR va[NPAGE];
#define RD(p, off) READ_REGISTER_ULONG((volatile ULONG *)(va[p] + (off)))   /* off is 4-aligned: never an unaligned access */

#define LOG_CHARS 80000u
static WCHAR logBuf[LOG_CHARS];
static ULONG logLen;
static WDFKEY wkey;
static HANDLE key;
static KEVENT stopEv;
static PKTHREAD thread;
static ULONG fixPhy;   /* Parameters\\FixPhy DWORD: 0 = read-only probe (default), 1 = fix + 60 s samples, 2 = fix only */

static VOID Say(const char *fmt, ...)
{
    char a[600]; va_list ap; ULONG i; UNICODE_STRING n;
    va_start(ap, fmt); RtlStringCchVPrintfA(a, sizeof a, fmt, ap); va_end(ap);
    DbgPrintEx(DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL, "ruanusbprobe: %s\n", a);
    if (!key || logLen + sizeof a + 2 >= LOG_CHARS) return;
    for (i = 0; a[i]; i++) logBuf[logLen++] = (WCHAR)(UCHAR)a[i];
    logBuf[logLen++] = 0; logBuf[logLen] = 0;   /* MULTI_SZ terminator */
    RtlInitUnicodeString(&n, L"Log");
    ZwSetValueKey(key, &n, 0, REG_MULTI_SZ, logBuf, (logLen + 1) * sizeof(WCHAR));
    ZwFlushKey(key);   /* a SoC reset keeps every line up to the read that killed it */
}

static VOID PortLine(const char *name, ULONG v, char *o, size_t cb)
{   /* xHCI PORTSC: CCS 0, PED 1, OCA 3, PR 4, PLS 8:5, PP 9, speed 13:10, CSC 17, PEC 18, PRC 21, PLC 22, CEC 23, CAS 24 */
    RtlStringCbPrintfA(o, cb, "%s %08x ccs%u ped%u pr%u pls%u pp%u spd%u csc%u prc%u plc%u cec%u cas%u", name, v, v & 1, (v >> 1) & 1,
                       (v >> 4) & 1, (v >> 5) & 0xf, (v >> 9) & 1, (v >> 10) & 0xf, (v >> 17) & 1, (v >> 21) & 1, (v >> 22) & 1,
                       (v >> 23) & 1, (v >> 24) & 1);
}

static VOID Probe(PVOID ctx)
{
    ULONG cap, op, hcs1, cmd, sts, p1, p2, i; char s1[160], s2[160]; LARGE_INTEGER sec;
    UNREFERENCED_PARAMETER(ctx);
    sec.QuadPart = -10000000ll;
    Say("start: reading xHCI cap 0x0A600000");
    cap = RD(P_XHCI, 0x0); hcs1 = RD(P_XHCI, 0x4);
    op = cap & 0xff;
    Say("cap %08x (CAPLENGTH %02x HCIVERSION %04x) hcsparams1 %08x (ports %u)", cap, op, cap >> 16, hcs1, hcs1 >> 24);
    if (op != 0x20) { Say("CAPLENGTH %02x != 0x20 expected: stop (no further reads)", op); goto out; }
    if (fixPhy) {
        /* v3: the ONLY write. Femto PHY CFG0 (0x088E3094): clear UTMI_PHY_CMN_CTRL_OVERRIDE_EN (bit 1) and
         * UTMI_PHY_DATAPATH_CTRL_OVERRIDE_EN (bit 0) = msm_hsphy_put_phy_in_non_driving_mode(phy, 0) in phy-msm-snps-hs.c:
         * leaves the PMIC charger-detection "non-driving" state so the dwc3 host can see a device connect. */
        ULONG c0 = RD(P_PHY, 0x94), c1;
        WRITE_REGISTER_ULONG((volatile ULONG *)(va[P_PHY] + 0x94), c0 & ~3ul);
        KeMemoryBarrier();
        c1 = RD(P_PHY, 0x94);
        Say("fixphy: CFG0 %08x -> %08x (utmi0_3c %08x)", c0, c1, RD(P_PHY, 0x3c));
        if (fixPhy == 2) { Say("fixphy mode 2: fix only, no sampling (boot-time USB host fix)"); goto out; }
    }
    for (i = 0; i < 60; i++) {
        cmd = RD(P_XHCI, op + 0x0); sts = RD(P_XHCI, op + 0x4); p1 = RD(P_XHCI, op + 0x400); p2 = RD(P_XHCI, op + 0x410);
        PortLine("p1", p1, s1, sizeof s1); PortLine("p2", p2, s2, sizeof s2);
        Say("t%02u cmd %08x rs%u sts %08x hch%u hse%u pcd%u cnr%u hce%u | %s | %s", i, cmd, cmd & 1, sts, sts & 1, (sts >> 2) & 1,
            (sts >> 4) & 1, (sts >> 11) & 1, (sts >> 12) & 1, s1, s2);
        Say("t%02u gctl %08x gsts %08x dctl %08x devten %08x dsts %08x u2phycfg %08x u3pipectl %08x ltssm %08x | hs_phy %08x ss_phy %08x pwr_evnt %08x", i,
            RD(P_DWC3, 0x110), RD(P_DWC3, 0x118), RD(P_DWC3, 0x704), RD(P_DWC3, 0x708), RD(P_DWC3, 0x70c), RD(P_DWC3, 0x200), RD(P_DWC3, 0x2c0), RD(P_DWC3, 0x164),
            RD(P_QSCR, 0x810), RD(P_QSCR, 0x830), RD(P_QSCR, 0x858));
        Say("t%02u eud_en2 %08x | phy chgdet24 %08x utmi0_3c %08x utmi1_40 %08x utmi5_50 %08x com0_54 %08x com1_58 %08x com2_5c %08x"
            " ctrl1_60 %08x ctrl2_64 %08x chgctl_7c %08x cfg0_94 %08x refclk_a0 %08x pwrdn_a4 %08x", i, RD(P_EUD, 0x0),
            RD(P_PHY, 0x24), RD(P_PHY, 0x3c), RD(P_PHY, 0x40), RD(P_PHY, 0x50), RD(P_PHY, 0x54), RD(P_PHY, 0x58), RD(P_PHY, 0x5c),
            RD(P_PHY, 0x60), RD(P_PHY, 0x64), RD(P_PHY, 0x7c), RD(P_PHY, 0x94), RD(P_PHY, 0xa0), RD(P_PHY, 0xa4));
        if (KeWaitForSingleObject(&stopEv, Executive, KernelMode, FALSE, &sec) == STATUS_SUCCESS) { Say("stopped early (device stop)"); goto out; }
    }
    Say("done: 60 samples");
out:
    PsTerminateSystemThread(STATUS_SUCCESS);
}

static VOID Unmap(VOID)
{
    unsigned p;
    for (p = 0; p < NPAGE; p++) if (va[p]) { MmUnmapIoSpace(va[p], PAGE_SIZE); va[p] = NULL; }
}

NTSTATUS UsbPrepare(WDFDEVICE dev, WDFCMRESLIST raw, WDFCMRESLIST xl)
{
    unsigned p; HANDLE h; NTSTATUS s; OBJECT_ATTRIBUTES oa;
    UNREFERENCED_PARAMETER(dev); UNREFERENCED_PARAMETER(raw); UNREFERENCED_PARAMETER(xl);
    if (!NT_SUCCESS(WdfDriverOpenParametersRegistryKey(WdfGetDriver(), KEY_READ | KEY_WRITE, WDF_NO_OBJECT_ATTRIBUTES, &wkey))) wkey = NULL;
    key = wkey ? WdfRegistryWdmGetHandle(wkey) : NULL;
    fixPhy = 0;
    if (wkey) { DECLARE_CONST_UNICODE_STRING(fp, L"FixPhy"); if (!NT_SUCCESS(WdfRegistryQueryULong(wkey, &fp, &fixPhy))) fixPhy = 0; }
    logLen = 0;
    for (p = 0; p < NPAGE; p++) {
        PHYSICAL_ADDRESS pa; pa.QuadPart = (LONGLONG)pagePa[p];
        va[p] = (PUCHAR)MmMapIoSpaceEx(pa, PAGE_SIZE, PAGE_READWRITE | PAGE_NOCACHE);
        if (!va[p]) { Say("map %I64x failed: nothing read", pagePa[p]); Unmap(); return STATUS_SUCCESS; }
    }
    KeInitializeEvent(&stopEv, NotificationEvent, FALSE);
    InitializeObjectAttributes(&oa, NULL, OBJ_KERNEL_HANDLE, NULL, NULL);
    s = PsCreateSystemThread(&h, THREAD_ALL_ACCESS, &oa, NULL, NULL, Probe, NULL);
    if (!NT_SUCCESS(s)) { Say("thread create failed %08lX", s); Unmap(); return STATUS_SUCCESS; }
    ObReferenceObjectByHandle(h, THREAD_ALL_ACCESS, *PsThreadType, KernelMode, (PVOID *)&thread, NULL);
    ZwClose(h);
    return STATUS_SUCCESS;
}

NTSTATUS UsbRelease(WDFDEVICE dev, WDFCMRESLIST xl)
{
    UNREFERENCED_PARAMETER(dev); UNREFERENCED_PARAMETER(xl);
    if (thread) {
        KeSetEvent(&stopEv, 0, FALSE);
        KeWaitForSingleObject(thread, Executive, KernelMode, FALSE, NULL);
        ObDereferenceObject(thread); thread = NULL;
    }
    Unmap();
    if (wkey) { WdfRegistryClose(wkey); wkey = NULL; key = NULL; }
    return STATUS_SUCCESS;
}

NTSTATUS UsbDeviceAdd(WDFDRIVER drv, PWDFDEVICE_INIT init)
{
    WDF_PNPPOWER_EVENT_CALLBACKS pnp; WDFDEVICE dev;
    UNREFERENCED_PARAMETER(drv);
    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&pnp);
    pnp.EvtDevicePrepareHardware = UsbPrepare;
    pnp.EvtDeviceReleaseHardware = UsbRelease;
    WdfDeviceInitSetPnpPowerEventCallbacks(init, &pnp);
    return WdfDeviceCreate(&init, WDF_NO_OBJECT_ATTRIBUTES, &dev);
}

DRIVER_INITIALIZE DriverEntry;
NTSTATUS DriverEntry(PDRIVER_OBJECT drv, PUNICODE_STRING path)
{
    WDF_DRIVER_CONFIG cfg;
    WDF_DRIVER_CONFIG_INIT(&cfg, UsbDeviceAdd);
    return WdfDriverCreate(drv, path, WDF_NO_OBJECT_ATTRIBUTES, &cfg, WDF_NO_HANDLE);
}
