/*
 * ruanbuttons.c - Redmi Pad Pro 5G (ruan, SM7435) power / volume keys for Windows ARM64, KMDF lower filter under mshidkmdf.
 *
 * Keys (macOS RuanButtons.c, proven on device 2026-11-13: archive/logs/2026-11-13-ios-8cores-buttons.log):
 *   power       PMK8350 PON_HLOS (SID 0, 0x1300) RT_STS 0x10 bit 7 (KPDPWR_N)
 *   volume down same register, bit 6 (RESIN_N)
 *   volume up   PM6450 GPIO1 (SID 1, 0x8800) RT_STS 0x10 bit 0 = pin level, pulled up, low while held
 * All READ-ONLY through the apps (EE 0) observer channels of the SPMI arbiter v7, the same access as ruanbatt.c.
 * The only thing written is the observer's read command word. Nothing is ever written to a PMIC.
 * Reported as HID: Consumer Volume Increment/Decrement (0x0C:0xE9/0xEA) and Generic Desktop System Power Down (0x01:0x81),
 * which Windows handles natively (volume flyout, power-button action).
 * ACPI: \_SB.BTN0, _HID RUAN0003, no _CRS (see BnPrepare). Status: ...\Enum\ACPI\RUAN0003\0\Device Parameters\RuanButtonsStatus.
 */
#include <ntddk.h>
#include <wdf.h>
#include <hidport.h>
#include <ntstrsafe.h>

#define LOG(fmt, ...) DbgPrintEx(DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL, "ruanbuttons: " fmt "\n", __VA_ARGS__)

#define ARB_CORE_PHYS   0x0C400000ull
#define ARB_CORE_LEN    0x3000u
#define ARB_OBS_PHYS    0x0C440000ull
#define ARB_OBS_LEN     0x8000u          /* EE 0 only: 0x20 per APID, APIDs < 1024 */
#define ARB_VERSION     0x000
#define ARB_FEATURES    0x004
#define ARB_CHANNEL(n)  (0x2000u + 4u * (n))
#define OBS_CMD         0x00
#define OBS_STATUS      0x08
#define OBS_DATA0       0x18
#define CMD_READ        (1u << 27)

enum { P_PON, P_VUP, P_SDAM, P_COUNT };
static const USHORT g_ppid[P_COUNT] = { 0x013, 0x188, 0x071 };   /* + PMK8350 SDAM 2 (dual-boot flag byte 0x66, read only) */   /* SID << 8 | peripheral: PMK8350 PON_HLOS, PM6450 GPIO1 */
enum { K_PWR, K_VUP, K_VDN, K_COUNT };
static const char *g_kname[K_COUNT] = { "power", "volume up", "volume down" };

#define REG_TYPE        0x04
#define REG_SUBTYPE     0x05
#define REG_RT_STS      0x10
#define PON_KPDPWR      0x80
#define PON_RESIN       0x40
#define GPIO_MODE       0x40             /* [1:0] 0 = input */
#define GPIO_PULL       0x42             /* [2:0] 0..3 = pull-up */
#define GPIO_EN         0x46             /* [7] enabled */
#define PWR_LOCKOUT_MS  500              /* default; Device Parameters PowerLockoutMs overrides (0 = off) */
#define POLL_MS         16               /* lands on the 15.6 ms tick: ~31 ms; shortest press seen on device 85 ms */

#define RID_CONSUMER    1
#define RID_SYSTEM      2

typedef struct _DEV_CTX {
    PUCHAR core, obs;
    BOOLEAN found[P_COUNT];
    USHORT apid[P_COUNT];
    BOOLEAN usable[K_COUNT];   /* its input is what it was taken for */
    BOOLEAN live[K_COUNT];     /* seen released at least once: believed from then on */
    BOOLEAN last[K_COUNT];     /* previous look (two equal looks in a row = a change) */
    BOOLEAN down[K_COUNT];     /* as reported */
    ULONG presses[K_COUNT], fails, dropped;
    ULONG lockoutMs, bounced;  /* power: a press within lockoutMs of the last release is chatter, not a press */
    ULONGLONG pwrRel;          /* interrupt time (100 ns) of the last power release */
    ULONG polls; UCHAR rawPon, rawVup, ponOr, ponAnd;   /* diagnostics (2026-12-05: no press ever counted) */
    BOOLEAN pwrSquelch, pwrRawDown;        /* the current power press is chatter: no report until it is released */
    WDFTIMER poll;
    WDFQUEUE readQ;
    volatile BOOLEAN polling;
    PCALLBACK_OBJECT quietObj; PVOID quietReg;   /* \Callback\RuanSpmiQuiet */
    BOOLEAN quiet, quietPolling;
} DEV_CTX, *PDEV_CTX;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(DEV_CTX, GetCtx)

DRIVER_INITIALIZE DriverEntry;
EVT_WDF_DRIVER_DEVICE_ADD BnDeviceAdd;
EVT_WDF_DEVICE_PREPARE_HARDWARE BnPrepare;
EVT_WDF_DEVICE_RELEASE_HARDWARE BnRelease;
EVT_WDF_DEVICE_D0_ENTRY BnD0Entry;
EVT_WDF_DEVICE_D0_EXIT BnD0Exit;
EVT_WDF_TIMER BnPoll;
EVT_WDF_IO_QUEUE_IO_INTERNAL_DEVICE_CONTROL BnIoctl;

/* ---------------- SPMI observer reads (ruanbatt.c SpmiRead) ---------------- */
static BOOLEAN SpmiRead(PDEV_CTX c, int p, UCHAR reg, UCHAR *out)
{
    volatile ULONG *ch; ULONG st = 0, t;
    if (!c->obs || !c->found[p]) return FALSE;
    ch = (volatile ULONG *)(c->obs + 0x20u * c->apid[p]);
    WRITE_REGISTER_ULONG(ch + OBS_CMD / 4, CMD_READ | (ULONG)reg << 4);   /* 1 byte */
    for (t = 0; t < 2000 && !((st = READ_REGISTER_ULONG(ch + OBS_STATUS / 4)) & 1); t++) KeStallExecutionProcessor(1);
    if ((st & 0xF) != 1) { c->fails++; return FALSE; }   /* bit0 done; failure / denied / dropped */
    *out = (UCHAR)READ_REGISTER_ULONG(ch + OBS_DATA0 / 4);
    return TRUE;
}

static BOOLEAN IsType(PDEV_CTX c, int p, UCHAR type, UCHAR subLo, UCHAR subHi)
{
    UCHAR t = 0, s = 0;
    if (!SpmiRead(c, p, REG_TYPE, &t) || !SpmiRead(c, p, REG_SUBTYPE, &s)) return FALSE;
    LOG("ppid %03X apid %u: type %02X subtype %02X", g_ppid[p], c->apid[p], t, s);
    return t == type && s >= subLo && s <= subHi;
}

/* macOS pon_inputs / pin_input: identify, then trust volume up only if the firmware left it an enabled input with a pull-up */
static VOID Probe(PDEV_CTX c)
{
    ULONG ver, chans, n, p; UCHAR mode = 0xFF, pull = 0xFF, en = 0, sts = 0;
    ver = READ_REGISTER_ULONG((volatile ULONG *)(c->core + ARB_VERSION));
    chans = READ_REGISTER_ULONG((volatile ULONG *)(c->core + ARB_FEATURES)) & 0x7FF;
    if (chans == 0 || chans > 1024) chans = 1024;
    LOG("arbiter version %08lX channels %lu", ver, chans);
    if (ver < 0x70000000u) return;   /* v7 layout only (observer 0x20 per APID) */
    for (n = 0; n < chans; n++) {
        ULONG map = READ_REGISTER_ULONG((volatile ULONG *)(c->core + ARB_CHANNEL(n)));
        for (p = 0; p < P_COUNT; p++)
            if (map && ((map >> 8) & 0xFFF) == g_ppid[p] && !c->found[p]) { c->found[p] = TRUE; c->apid[p] = (USHORT)n; }
    }
    if (IsType(c, P_PON, 0x01, 0x09, 0x09)) c->usable[K_PWR] = c->usable[K_VDN] = TRUE;   /* PON gen3, HLOS half */
    if (IsType(c, P_VUP, 0x10, 0x10, 0x13) && SpmiRead(c, P_VUP, GPIO_MODE, &mode) && SpmiRead(c, P_VUP, GPIO_PULL, &pull) &&
        SpmiRead(c, P_VUP, GPIO_EN, &en) && SpmiRead(c, P_VUP, REG_RT_STS, &sts))
        c->usable[K_VUP] = (mode & 3) == 0 && (pull & 7) < 4 && (en & 0x80);
    LOG("found pon %d vup %d; usable pwr %d vup %d vdn %d (gpio mode %02X pull %02X en %02X sts %02X)", c->found[P_PON],
        c->found[P_VUP], c->usable[K_PWR], c->usable[K_VUP], c->usable[K_VDN], mode, pull, en, sts);
}

/* ---------------- HID: two top-level collections, one report each ---------------- */
static const UCHAR g_ReportDesc[] = {
    0x05,0x0C, 0x09,0x01, 0xA1,0x01, 0x85,RID_CONSUMER,           /* Consumer Control */
      0x15,0x00, 0x25,0x01, 0x75,0x01, 0x95,0x02,
      0x09,0xE9, 0x09,0xEA, 0x81,0x02,                            /* Volume Increment, Volume Decrement */
      0x95,0x06, 0x81,0x03,
    0xC0,
    0x05,0x01, 0x09,0x80, 0xA1,0x01, 0x85,RID_SYSTEM,             /* Generic Desktop: System Control */
      0x15,0x00, 0x25,0x01, 0x75,0x01, 0x95,0x01,
      0x09,0x81, 0x81,0x02,                                       /* System Power Down */
      0x95,0x07, 0x81,0x03,
    0xC0
};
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

VOID BnIoctl(WDFQUEUE q, WDFREQUEST r, size_t outLen, size_t inLen, ULONG code)
{
    PDEV_CTX c = GetCtx(WdfIoQueueGetDevice(q)); NTSTATUS st;
    UNREFERENCED_PARAMETER(outLen); UNREFERENCED_PARAMETER(inLen);
    switch (code) {
    case IOCTL_HID_GET_DEVICE_DESCRIPTOR: st = CopyOut(r, &g_HidDesc, sizeof(g_HidDesc)); break;
    case IOCTL_HID_GET_REPORT_DESCRIPTOR: st = CopyOut(r, g_ReportDesc, sizeof(g_ReportDesc)); break;
    case IOCTL_HID_GET_DEVICE_ATTRIBUTES: {
        HID_DEVICE_ATTRIBUTES a = { sizeof(a), 0x2717 /* Xiaomi */, 0x0003, 0x0001 };
        st = CopyOut(r, &a, sizeof(a)); break; }
    case IOCTL_HID_READ_REPORT:
        st = WdfRequestForwardToIoQueue(r, c->readQ);
        if (NT_SUCCESS(st)) return;
        break;
    case IOCTL_HID_GET_STRING: {
        static const WCHAR name[] = L"ruan Buttons (PMK8350 PON, PM6450 GPIO1)";
        st = CopyOut(r, name, sizeof(name));
        break; }
    case IOCTL_HID_ACTIVATE_DEVICE:
    case IOCTL_HID_DEACTIVATE_DEVICE:
        st = STATUS_SUCCESS; break;
    default:   /* incl. idle notification: no selective suspend, Dx would stop polling */
        st = STATUS_NOT_SUPPORTED; break;
    }
    WdfRequestComplete(r, st);
}

static VOID SendReport(PDEV_CTX c, UCHAR rid)
{
    UCHAR rep[2]; WDFREQUEST r; NTSTATUS st;
    rep[0] = rid;
    rep[1] = rid == RID_CONSUMER ? (UCHAR)(c->down[K_VUP] | c->down[K_VDN] << 1) : (UCHAR)c->down[K_PWR];
    /* shortcut: no pending read = event dropped (a release lost this way leaves the key held until the next change);
       hidclass keeps reads pending, so this needs two changes inside one poll; queue reports if it is ever seen */
    if (!NT_SUCCESS(WdfIoQueueRetrieveNextRequest(c->readQ, &r))) { c->dropped++; return; }
    st = CopyOut(r, rep, sizeof(rep));
    WdfRequestComplete(r, st);
}

static VOID Publish(WDFDEVICE dev, PDEV_CTX c)
{
    WCHAR line[256]; WDFKEY key; UNICODE_STRING name, val;
    RtlStringCchPrintfW(line, ARRAYSIZE(line), L"usable=%d%d%d down=%d%d%d presses pwr=%lu vup=%lu vdn=%lu fails=%lu dropped=%lu bounced=%lu lockout=%lu polls=%lu pon=%02X or=%02X and=%02X vup=%02X live=%d%d%d q=%d",
        c->usable[K_PWR], c->usable[K_VUP], c->usable[K_VDN], c->down[K_PWR], c->down[K_VUP], c->down[K_VDN],
        c->presses[K_PWR], c->presses[K_VUP], c->presses[K_VDN], c->fails, c->dropped, c->bounced, c->lockoutMs, c->polls, c->rawPon, c->ponOr, c->ponAnd, c->rawVup, c->live[K_PWR], c->live[K_VUP], c->live[K_VDN], c->quiet);
    if (!NT_SUCCESS(WdfDeviceOpenRegistryKey(dev, PLUGPLAY_REGKEY_DEVICE, KEY_SET_VALUE, WDF_NO_OBJECT_ATTRIBUTES, &key))) return;
    RtlInitUnicodeString(&name, L"RuanButtonsStatus");
    RtlInitUnicodeString(&val, line);
    WdfRegistryAssignUnicodeString(key, &name, &val);
    WdfRegistryClose(key);
}

/* macOS button_look: a change needs two equal looks; a key read as held before it was ever seen released is not believed */
static BOOLEAN Look(PDEV_CTX c, int k, BOOLEAN pressed)
{
    BOOLEAN steady = pressed == c->last[k];
    c->last[k] = pressed;
    if (!c->usable[k] || !steady) return FALSE;
    if (!c->live[k]) { if (!pressed) { c->live[k] = TRUE; LOG("%s released: believed from here on", g_kname[k]); } return FALSE; }
    if (k == K_PWR) {   /* user 2026-12-05: one power press registers several (chatter, also in Android) */
        ULONGLONG now = KeQueryInterruptTime();
        if (!pressed) { if (c->pwrRawDown) c->pwrRel = now; c->pwrRawDown = FALSE; c->pwrSquelch = FALSE; }   /* a held->released edge restarts the window */
        else c->pwrRawDown = TRUE;
        if (pressed && !c->down[k]) {
            if (c->pwrSquelch) return FALSE;
            if (c->pwrRel && now - c->pwrRel < (ULONGLONG)c->lockoutMs * 10000) {
                c->pwrSquelch = TRUE; c->bounced++; LOG("power press %lu ms after release: chatter, ignored", (ULONG)((now - c->pwrRel) / 10000));
                return FALSE;
            }
        }
    }
    if (pressed == c->down[k]) return FALSE;
    c->down[k] = pressed;
    if (pressed) c->presses[k]++;
    LOG("%s %s", g_kname[k], pressed ? "PRESSED" : "released");
    return TRUE;
}

VOID BnPoll(WDFTIMER t)
{
    WDFDEVICE dev = (WDFDEVICE)WdfTimerGetParentObject(t);
    PDEV_CTX c = GetCtx(dev); UCHAR v; BOOLEAN cons = FALSE, sys = FALSE;
    if (c->usable[K_PWR] && SpmiRead(c, P_PON, REG_RT_STS, &v)) {
        UCHAR o = c->ponOr, n = c->ponAnd;
        c->rawPon = v; c->ponOr |= v; c->ponAnd = c->polls ? (UCHAR)(c->ponAnd & v) : v;
        if (c->polls && (o != c->ponOr || n != c->ponAnd)) Publish(dev, c);   /* a bit moved for the first time */
        sys = Look(c, K_PWR, (v & PON_KPDPWR) != 0);
        cons = Look(c, K_VDN, (v & PON_RESIN) != 0);
    }
    if (c->usable[K_VUP] && SpmiRead(c, P_VUP, REG_RT_STS, &v)) { c->rawVup = v; cons |= Look(c, K_VUP, !(v & 1)); }
    if (cons) SendReport(c, RID_CONSUMER);
    if (sys) SendReport(c, RID_SYSTEM);
    if (cons || sys || (++c->polls & 127) == 1) Publish(dev, c);
    if (c->polling) WdfTimerStart(t, WDF_REL_TIMEOUT_IN_MS(POLL_MS));
}

/* dual-boot T1 (research/dualboot.md 4): SDAM 2 SIZE + bytes 0x40..0x7F, read once at start -> Device Parameters\Sdam2Dump */
static VOID SdamDump(WDFDEVICE dev, PDEV_CTX c)
{
    WCHAR line[256]; size_t n = 0; UCHAR v; ULONG a; WDFKEY key; UNICODE_STRING name, val;
    line[0] = 0;
    if (!c->found[P_SDAM]) RtlStringCchCopyW(line, ARRAYSIZE(line), L"sdam2 not found");
    else {
        RtlStringCchPrintfW(line, ARRAYSIZE(line), L"apid %u size ", c->apid[P_SDAM]);
        if (SpmiRead(c, P_SDAM, 0x44, &v)) { RtlStringCchLengthW(line, ARRAYSIZE(line), &n); RtlStringCchPrintfW(line + n, ARRAYSIZE(line) - n, L"%02X 40:", v); }
        for (a = 0x40; a < 0x80; a++) {
            RtlStringCchLengthW(line, ARRAYSIZE(line), &n);
            if (SpmiRead(c, P_SDAM, (UCHAR)a, &v)) RtlStringCchPrintfW(line + n, ARRAYSIZE(line) - n, L" %02X", v);
            else RtlStringCchPrintfW(line + n, ARRAYSIZE(line) - n, L" --");
        }
    }
    if (!NT_SUCCESS(WdfDeviceOpenRegistryKey(dev, PLUGPLAY_REGKEY_DEVICE, KEY_SET_VALUE, WDF_NO_OBJECT_ATTRIBUTES, &key))) return;
    RtlInitUnicodeString(&name, L"Sdam2Dump"); RtlInitUnicodeString(&val, line);
    WdfRegistryAssignUnicodeString(key, &name, &val);
    WdfRegistryClose(key);
}

/* ---------------- KMDF plumbing (as ruantouchbb) ---------------- */
NTSTATUS BnPrepare(WDFDEVICE dev, WDFCMRESLIST raw, WDFCMRESLIST xl)
{
    PDEV_CTX c = GetCtx(dev); PHYSICAL_ADDRESS pa;
    UNREFERENCED_PARAMETER(raw); UNREFERENCED_PARAMETER(xl);
    /* shortcut: the arbiter ranges are \_SB.BAT0's ACPI resources (ruanbatt); claiming them twice risks a PnP conflict
       (Code 12), so they are mapped here without a resource. Move both into one "ruan PMIC" device if Verifier objects. */
    pa.QuadPart = ARB_CORE_PHYS; c->core = (PUCHAR)MmMapIoSpaceEx(pa, ARB_CORE_LEN, PAGE_READWRITE | PAGE_NOCACHE);
    pa.QuadPart = ARB_OBS_PHYS;  c->obs = (PUCHAR)MmMapIoSpaceEx(pa, ARB_OBS_LEN, PAGE_READWRITE | PAGE_NOCACHE);
    if (c->core && c->obs) { Probe(c); SdamDump(dev, c); }
    else LOG("arbiter not mapped (core %p obs %p): no buttons", c->core, c->obs);
    {   WDFKEY key; UNICODE_STRING n; ULONG v;
        c->lockoutMs = PWR_LOCKOUT_MS;
        RtlInitUnicodeString(&n, L"PowerLockoutMs");
        if (NT_SUCCESS(WdfDeviceOpenRegistryKey(dev, PLUGPLAY_REGKEY_DEVICE, KEY_QUERY_VALUE, WDF_NO_OBJECT_ATTRIBUTES, &key))) {
            if (NT_SUCCESS(WdfRegistryQueryULong(key, &n, &v)) && v <= 5000) c->lockoutMs = v;
            WdfRegistryClose(key);
        }
    }
    Publish(dev, c);
    return STATUS_SUCCESS;   /* never fail start: a HID device with no presses is harmless */
}

NTSTATUS BnRelease(WDFDEVICE dev, WDFCMRESLIST xl)
{
    PDEV_CTX c = GetCtx(dev); UNREFERENCED_PARAMETER(xl);
    if (c->core) { MmUnmapIoSpace(c->core, ARB_CORE_LEN); c->core = NULL; }
    if (c->obs) { MmUnmapIoSpace(c->obs, ARB_OBS_LEN); c->obs = NULL; }
    return STATUS_SUCCESS;
}

/* ---------------- \Callback\RuanSpmiQuiet (spec: windows/research/gpu-ruanwddm-plan.md): gpucore's zap asks for no SPMI traffic
   during its SCM calls (SPMI during a PAS call reset the SoC on macOS). Argument1 1 = quiet (ack: set our bit in *(LONG *)Argument2),
   0 = resume. Registered in D0Entry, removed in D0Exit. ---------------- */
static PCALLBACK_OBJECT QuietRegister(PVOID ctx, PCALLBACK_FUNCTION fn, PVOID *reg)
{
    UNICODE_STRING n; OBJECT_ATTRIBUTES oa; PCALLBACK_OBJECT o = NULL;
    RtlInitUnicodeString(&n, L"\\Callback\\RuanSpmiQuiet");
    InitializeObjectAttributes(&oa, &n, OBJ_CASE_INSENSITIVE | OBJ_PERMANENT | OBJ_KERNEL_HANDLE, NULL, NULL);
    *reg = NULL;
    if (!NT_SUCCESS(ExCreateCallback(&o, &oa, TRUE, TRUE))) return NULL;
    if (!(*reg = ExRegisterCallback(o, fn, ctx))) { ObDereferenceObject(o); return NULL; }
    return o;   /* our reference, dropped after ExUnregisterCallback */
}
static VOID QuietUnregister(PCALLBACK_OBJECT *o, PVOID *reg)
{
    if (*reg) ExUnregisterCallback(*reg);   /* waits for a callback in progress */
    if (*o) ObDereferenceObject(*o);
    *reg = NULL; *o = NULL;
}
static VOID BnQuiet(PVOID ctx, PVOID on, PVOID bits)   /* SPMI is only read by BnPoll (and Probe at start) */
{
    PDEV_CTX c = (PDEV_CTX)ctx;
    if (on) {
        if (!c->quiet) { c->quiet = TRUE; c->quietPolling = c->polling; c->polling = FALSE; WdfTimerStop(c->poll, TRUE); }
        if (bits) InterlockedOr((LONG *)bits, 2);   /* ruanbuttons = bit 1 */
    } else if (c->quiet) {
        c->quiet = FALSE;
        if (c->quietPolling) { c->polling = TRUE; WdfTimerStart(c->poll, WDF_REL_TIMEOUT_IN_MS(50)); }
    }
}

NTSTATUS BnD0Entry(WDFDEVICE dev, WDF_POWER_DEVICE_STATE prev)
{
    PDEV_CTX c = GetCtx(dev); int k; UNREFERENCED_PARAMETER(prev);
    c->quietObj = QuietRegister(c, BnQuiet, &c->quietReg);   /* also when unusable: no polling = quiet, gpucore needs the ack */
    if (!c->usable[K_PWR] && !c->usable[K_VUP]) return STATUS_SUCCESS;
    for (k = 0; k < K_COUNT; k++) c->live[k] = FALSE;   /* re-learn "released" after every power-up */
    c->polling = TRUE;
    WdfTimerStart(c->poll, WDF_REL_TIMEOUT_IN_MS(50));
    return STATUS_SUCCESS;
}

NTSTATUS BnD0Exit(WDFDEVICE dev, WDF_POWER_DEVICE_STATE target)
{
    PDEV_CTX c = GetCtx(dev); UNREFERENCED_PARAMETER(target);
    QuietUnregister(&c->quietObj, &c->quietReg);
    c->quiet = FALSE; c->quietPolling = FALSE;
    c->polling = FALSE;
    WdfTimerStop(c->poll, TRUE);
    if (c->down[K_VUP] || c->down[K_VDN]) { c->down[K_VUP] = c->down[K_VDN] = FALSE; SendReport(c, RID_CONSUMER); }
    if (c->down[K_PWR]) { c->down[K_PWR] = FALSE; SendReport(c, RID_SYSTEM); }
    return STATUS_SUCCESS;
}

NTSTATUS BnDeviceAdd(WDFDRIVER drv, PWDFDEVICE_INIT init)
{
    WDF_PNPPOWER_EVENT_CALLBACKS pnp; WDF_OBJECT_ATTRIBUTES a; WDFDEVICE dev; NTSTATUS st;
    WDF_TIMER_CONFIG tc; WDF_IO_QUEUE_CONFIG qc;
    UNREFERENCED_PARAMETER(drv);
    WdfFdoInitSetFilter(init);         /* lower filter below mshidkmdf */
    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&pnp);
    pnp.EvtDevicePrepareHardware = BnPrepare;
    pnp.EvtDeviceReleaseHardware = BnRelease;
    pnp.EvtDeviceD0Entry = BnD0Entry;
    pnp.EvtDeviceD0Exit = BnD0Exit;
    WdfDeviceInitSetPnpPowerEventCallbacks(init, &pnp);
    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&a, DEV_CTX);
    st = WdfDeviceCreate(&init, &a, &dev);
    if (!NT_SUCCESS(st)) return st;
    WDF_TIMER_CONFIG_INIT(&tc, BnPoll);   /* passive one-shot, re-armed in BnPoll */
    tc.AutomaticSerialization = FALSE;
    WDF_OBJECT_ATTRIBUTES_INIT(&a);
    a.ParentObject = dev;
    a.ExecutionLevel = WdfExecutionLevelPassive;
    st = WdfTimerCreate(&tc, &a, &GetCtx(dev)->poll);
    if (!NT_SUCCESS(st)) return st;
    WDF_IO_QUEUE_CONFIG_INIT_DEFAULT_QUEUE(&qc, WdfIoQueueDispatchParallel);
    qc.EvtIoInternalDeviceControl = BnIoctl;
    st = WdfIoQueueCreate(dev, &qc, WDF_NO_OBJECT_ATTRIBUTES, WDF_NO_HANDLE);
    if (!NT_SUCCESS(st)) return st;
    WDF_IO_QUEUE_CONFIG_INIT(&qc, WdfIoQueueDispatchManual);
    qc.PowerManaged = WdfFalse;
    return WdfIoQueueCreate(dev, &qc, WDF_NO_OBJECT_ATTRIBUTES, &GetCtx(dev)->readQ);
}

NTSTATUS DriverEntry(PDRIVER_OBJECT drv, PUNICODE_STRING path)
{
    WDF_DRIVER_CONFIG cfg;
    WDF_DRIVER_CONFIG_INIT(&cfg, BnDeviceAdd);
    return WdfDriverCreate(drv, path, WDF_NO_OBJECT_ATTRIBUTES, &cfg, WDF_NO_HANDLE);
}
