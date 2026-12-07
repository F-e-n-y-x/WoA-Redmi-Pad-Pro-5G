/*
 * ruanbatt.c - Redmi Pad Pro 5G (ruan, SM7435) battery miniclass for Windows ARM64 (KMDF + battc).
 *
 * Reads the PM7250B (SPMI SID 8) fuel gauge and charger status READ-ONLY through the apps (EE 0) observer channel
 * of the SPMI PMIC arbiter v7, the way macOS RuanBattery.c does (proven on device 2026-11-27/30: channels CHGR 389,
 * USB 392, QG 401; "vbat 4230 mV from qg, ibat -143 mA"). Charging is never touched: the ADSP (charger_pd, pmic_glink)
 * owns it, including PD/QC fast charging; the battery part only reports.
 * One write path since 1.0.0.5: the USB-C VBUS boost (OTG) for host mode, research/usb-dock.md §6. Only DCDC (PPID 0x811)
 * 0x40 b0, 0x53 b1 clear and 0x52 raised to 02, through that one APID's write channel (one 4 KiB page mapped, nothing
 * else reachable), only when the arbiter says EE 0 owns it. Policy in otg.h; \\.\RuanUsbPower IOCTL (admin only).
 * ACPI: \_SB.BAT0, _HID RUAN0002, Memory32Fixed arbiter core 0x0C400000/0x3000 + observer 0x0C440000/0x8000.
 * Status line for debugging: HKLM\SYSTEM\CurrentControlSet\Enum\ACPI\RUAN0002\0\Device Parameters\RuanBattStatus.
 */
#include <ntifs.h>   /* ntddk.h + RtlCreateAcl/SeExports for the admin check */
#include <wdf.h>
#include <batclass.h>
#include <ntstrsafe.h>
#include "soc.h"
#include "otg.h"

#define LOG(fmt, ...) DbgPrintEx(DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL, "ruanbatt: " fmt "\n", __VA_ARGS__)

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
#define ARB_CNFG_PHYS   0x0C42D000ull    /* + 4*apid bits 2:0: the EE allowed to write the APID (UEFI ctl7: DCDC 498 -> 0) */
#define ARB_CHNL_PHYS   0x0C500000ull    /* read/write channels, 0x1000 per APID (spmi-pmic-arb.c pmic_arb_offset_v7) */
#define CHN_WDATA0      0x10             /* CMD 0x00 (opcode 0 = ext write), STATUS 0x08 as the observer */

/* PM7250B peripherals (PPID = SID 8 << 8 | peripheral); register offsets from the ruan kernel smb5-reg.h / qg-reg.h */
enum { P_CHGR, P_DCDC, P_USB, P_QG, P_SDAM, P_TYPEC, P_COUNT };
static const USHORT g_ppid[P_COUNT] = { 0x810, 0x811, 0x813, 0x848, 0x8B1, 0x815 };   /* SDAM 0xB100 = qg-sdam (diagnostic) */

#define DESIGN_MWH      38700u   /* 10000 mAh x 3.87 V nominal: the tablet's spec, not a measurement */
#define POLL_MS         10000
#define BATT_TAG        1
#define OTG_MS          1000

/* \\.\RuanUsbPower (symbolic link to this FDO), METHOD_BUFFERED, both admin only (checked per call, see CallerIsAdmin).
   GET: out RUAN_USBPWR. SET: in ULONG mode 0 off / 1 on / 2 auto, out RUAN_USBPWR. SET 1 with a source on the port:
   STATUS_DEVICE_BUSY. No write access (DCDC not owned by EE 0, no mapping): STATUS_DEVICE_NOT_READY. */
#define IOCTL_RUANUSB_GET CTL_CODE(0x8002, 0x800, METHOD_BUFFERED, FILE_ANY_ACCESS)   /* 0x80022000 */
#define IOCTL_RUANUSB_SET CTL_CODE(0x8002, 0x801, METHOD_BUFFERED, FILE_ANY_ACCESS)   /* 0x80022004 */
typedef struct {
    ULONG size;          /* sizeof = 108 */
    ULONG mode;          /* 0 manual off, 1 manual on, 2 auto */
    ULONG boost;         /* DCDC 0x40 b0 */
    ULONG source;        /* Rp seen on CC (TYPEC 0x06 [6:0]): dock, charger or PC */
    ULONG usbin;         /* USBIN 0x10 b4: VBUS present (our own 5 V while boost = 1) */
    ULONG cc;            /* TYPEC 0x0B: b0 attached, b1 orientation (CC2). Sink-only port: an OTG adapter never attaches */
    ULONG fault;         /* DCDC 0x10 [2:0]: otg-fail, oc-disable-sw, oc-hiccup */
    ULONG retries;       /* of 3; gave up = bit 8 */
    ULONG flags;         /* b0 write path ready, b1 registers read */
    ULONG raw1;          /* DCDC 40 | 10 << 8 | 52 << 16 | 53 << 24 */
    ULONG raw2;          /* TYPEC 06 | 0b << 8 | 44 << 16 | USBIN 10 << 24 */
    CHAR  last[64];      /* last decision */
} RUAN_USBPWR;

typedef struct { BOOLEAN ok; OTG_REGS r; UCHAR cl, cfg, cc, mcfg; } OTG_SNAP;

typedef struct {
    BOOLEAN ok;                /* gauge voltage read */
    ULONG mv, pct, chg, socReg, fv;
    LONG ma;                   /* + charging, - discharging (Qualcomm's sign negated) */
    BOOLEAN usb, charging, full;
    UCHAR apsd, icl, sdam[6];  /* sdam: valid, soc, temp lo/hi, rbat lo/hi (QG SDAM 0x46..0x4B, read-only diagnostic) */
} SAMPLE;

typedef struct _DEV_CTX {
    PUCHAR core, obs;
    BOOLEAN found[P_COUNT];
    USHORT apid[P_COUNT];
    WDFWAITLOCK lock;          /* SPMI observer */
    WDFWAITLOCK clsLock;       /* battc handle; separate: battc calls back into Sample() from inside BatteryClassIoctl */
    PVOID cls;                 /* battc handle */
    WDFTIMER poll;
    volatile BOOLEAN polling;
    ULONG lastState, lastPct;
    unsigned pct, polls;       /* smoothed percent (> 100 = not seeded), written only by BtPoll */
    int ocv;                   /* running OCV average, mV */
    /* USB-C boost; everything below is under lock */
    PUCHAR wr;                 /* DCDC APID write channel page, NULL = no write path */
    WDFTIMER otgTimer;
    OTG_ST otg;
    OTG_SNAP snap;
    SAMPLE last;               /* last BtPoll sample, for Publish */
    const char *why;
    ULONG decisions;
    PCALLBACK_OBJECT quietObj; PVOID quietReg;   /* \Callback\RuanSpmiQuiet */
    volatile BOOLEAN quiet, quietPolling;        /* quiet: set under lock, SpmiRead/OtgWrite refuse while set */
} DEV_CTX, *PDEV_CTX;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(DEV_CTX, GetCtx)

DRIVER_INITIALIZE DriverEntry;
EVT_WDF_DRIVER_DEVICE_ADD BtDeviceAdd;
EVT_WDF_DEVICE_PREPARE_HARDWARE BtPrepare;
EVT_WDF_DEVICE_RELEASE_HARDWARE BtRelease;
EVT_WDF_DEVICE_D0_ENTRY BtD0Entry;
EVT_WDF_DEVICE_D0_EXIT BtD0Exit;
EVT_WDFDEVICE_WDM_IRP_PREPROCESS BtIoctl;
EVT_WDF_TIMER BtPoll;
EVT_WDF_TIMER OtgTick;
BCLASS_QUERY_TAG_CALLBACK BtQueryTag;
BCLASS_QUERY_INFORMATION_CALLBACK BtQueryInfo;
BCLASS_QUERY_STATUS_CALLBACK BtQueryStatus;
BCLASS_SET_STATUS_NOTIFY_CALLBACK BtSetNotify;
BCLASS_DISABLE_STATUS_NOTIFY_CALLBACK BtDisableNotify;
BCLASS_SET_INFORMATION_CALLBACK BtSetInfo;

/* ---------------- SPMI observer reads (macOS RuanBattery.c spmi_read) ---------------- */
static BOOLEAN SpmiRead(PDEV_CTX c, int p, UCHAR reg, UCHAR *out, ULONG n)
{
    volatile ULONG *ch; ULONG st = 0, d, i, t;
    if (!c->obs || !c->found[p] || n == 0 || n > 4 || c->quiet) return FALSE;
    ch = (volatile ULONG *)(c->obs + 0x20u * c->apid[p]);
    WRITE_REGISTER_ULONG(ch + OBS_CMD / 4, CMD_READ | (ULONG)reg << 4 | (n - 1));
    for (t = 0; t < 2000 && !((st = READ_REGISTER_ULONG(ch + OBS_STATUS / 4)) & 1); t++) KeStallExecutionProcessor(1);
    if ((st & 3) != 1) return FALSE;   /* bit0 done, bit1 failure */
    d = READ_REGISTER_ULONG(ch + OBS_DATA0 / 4);
    for (i = 0; i < n; i++) out[i] = (UCHAR)(d >> (8 * i));
    return TRUE;
}

static VOID Sample(PDEV_CTX c, SAMPLE *s)
{
    UCHAR b[2], type = 0, sub = 0, v;
    RtlZeroMemory(s, sizeof(*s));     /* usb FALSE: "on AC" only from a successful USBIN read, never assumed */
    WdfWaitLockAcquire(c->lock, NULL);
    if (SpmiRead(c, P_USB, 0x10, &v, 1)) s->usb = (v & 0x10) != 0;            /* USB_INT_RT_STS b4 USBIN_PLUGIN */
    if (SpmiRead(c, P_DCDC, 0x40, &v, 1) && (v & 1)) s->usb = FALSE;          /* OTG boost on (host mode): we source VBUS, no charging */
    SpmiRead(c, P_USB, 0x08, &s->apsd, 1);                                       /* APSD_RESULT_STATUS (SDP/DCP/QC..) */
    SpmiRead(c, P_DCDC, 0x07, &s->icl, 1);                                       /* ICL_STATUS, 50 mA/LSB */
    if (SpmiRead(c, P_CHGR, 0x70, &v, 1)) s->fv = 3600 + 10u * v;               /* FLOAT_VOLTAGE_CFG, pm8150b params */
    SpmiRead(c, P_SDAM, 0x46, s->sdam, 4);
    SpmiRead(c, P_SDAM, 0x4A, s->sdam + 4, 2);
    if (SpmiRead(c, P_CHGR, 0x06, &v, 1)) {                                      /* BATTERY_CHARGER_STATUS_1 [2:0] */
        s->chg = v & 7;
        s->charging = s->usb && s->chg >= 1 && s->chg <= 4;                      /* trickle/pre/fullon/taper */
        s->full = s->usb && s->chg == 5;                                         /* terminate */
    }
    if (SpmiRead(c, P_QG, 0x04, &type, 1) && type == 0x0D && SpmiRead(c, P_QG, 0xC0, b, 2)) {
        ULONG mv = (ULONG)(((ULONGLONG)(b[0] | b[1] << 8) * 194637ull) / 1000000ull);   /* LAST_ADC_V, 194.637 uV/LSB */
        if (mv >= 3000 && mv <= 4600) { s->ok = TRUE; s->mv = mv; }
        if (SpmiRead(c, P_QG, 0x05, &sub, 1) && SpmiRead(c, P_QG, 0xC2, b, 2)) {   /* LAST_ADC_I, + = discharge */
            SHORT raw = (SHORT)(b[0] | b[1] << 8);
            if (raw != (SHORT)0x8000) s->ma = (LONG)(-(LONGLONG)raw * (sub == 3 ? 152588 : 305176) / 1000000);
        }
        if (SpmiRead(c, P_QG, 0xBF, &v, 1)) s->socReg = v;                       /* QG_SOC_MONOTONIC: diagnostic only, see soc.h */
    }
    WdfWaitLockRelease(c->lock);
    if (!s->ok) return;
    /* smoothed value from BtPoll; before the first poll (battc may ask from PrepareHardware on) the raw estimate */
    s->pct = c->pct <= 100 ? c->pct : (s->full ? 100 : SocFromOcv(SocOcv((int)s->mv, (int)s->ma)));
}

/* ---------------- USB-C boost (OTG): the driver's only PMIC writes ---------------- */
/* Exactly the UEFI-proven bit changes on DCDC (usb-dock.md §2, qcom_usb_vbus-regulator.c); anything else is refused.
   The channel page belongs to the DCDC APID only, so no other peripheral is reachable from here. Caller holds lock. */
static BOOLEAN OtgWrite(PDEV_CTX c, UCHAR reg, UCHAR old, UCHAR val)
{
    volatile ULONG *ch = (volatile ULONG *)c->wr; ULONG st = 0, t; UCHAR back = 0;
    BOOLEAN allowed = (reg == 0x40 && ((old ^ val) & 0xFE) == 0) ||           /* CMD_OTG: OTG_EN b0 only */
                      (reg == 0x53 && val == (UCHAR)(old & ~2u)) ||          /* OTG_CFG: clear EN_SRC_CFG b1 (software control) */
                      (reg == 0x52 && val == 0x02 && (old & 7) < 2);         /* current limit: raise to 1.5 A, never above */
    if (!ch || !allowed || c->quiet) { LOG("otg: write %02X %02X->%02X refused (quiet %u)", reg, old, val, c->quiet); return FALSE; }
    WRITE_REGISTER_ULONG(ch + CHN_WDATA0 / 4, val);
    WRITE_REGISTER_ULONG(ch + OBS_CMD / 4, (ULONG)reg << 4);                 /* opcode 0 = ext register write, 1 byte */
    for (t = 0; t < 2000 && !((st = READ_REGISTER_ULONG(ch + OBS_STATUS / 4)) & 1); t++) KeStallExecutionProcessor(1);
    if ((st & 0xF) != 1) { LOG("otg: write %02X status %lX (b1 failed, b2 denied, b3 dropped)", reg, st); return FALSE; }
    if (!SpmiRead(c, P_DCDC, reg, &back, 1) || back != val) { LOG("otg: write %02X=%02X read back %02X", reg, val, back); return FALSE; }
    return TRUE;
}

static BOOLEAN OtgBoost(PDEV_CTX c, BOOLEAN on)
{
    UCHAR v;
    if (on) {
        if (SpmiRead(c, P_DCDC, 0x52, &v, 1) && (v & 7) < 2 && !OtgWrite(c, 0x52, v, 0x02)) return FALSE;
        if (!SpmiRead(c, P_DCDC, 0x53, &v, 1) || ((v & 2) && !OtgWrite(c, 0x53, v, (UCHAR)(v & ~2u)))) return FALSE;
    }
    if (!SpmiRead(c, P_DCDC, 0x40, &v, 1)) return FALSE;
    if ((v & 1) == (on ? 1 : 0)) return TRUE;
    return OtgWrite(c, 0x40, v, on ? (UCHAR)(v | 1) : (UCHAR)(v & ~1u));
}

static VOID OtgSnap(PDEV_CTX c, OTG_SNAP *o)
{
    RtlZeroMemory(o, sizeof(*o));
    o->ok = SpmiRead(c, P_DCDC, 0x40, &o->r.cmd, 1) && SpmiRead(c, P_DCDC, 0x10, &o->r.rt, 1) &&
            SpmiRead(c, P_TYPEC, 0x06, &o->r.snk, 1) && SpmiRead(c, P_USB, 0x10, &o->r.usbin, 1);
    SpmiRead(c, P_DCDC, 0x52, &o->cl, 1); SpmiRead(c, P_DCDC, 0x53, &o->cfg, 1);      /* status only */
    SpmiRead(c, P_TYPEC, 0x0B, &o->cc, 1); SpmiRead(c, P_TYPEC, 0x44, &o->mcfg, 1);
}

static VOID OtgNote(PDEV_CTX c, const char *why, const OTG_SNAP *o)
{
    c->why = why; c->decisions++;
    LOG("otg: %s (mode %u 40=%02X 10=%02X t06=%02X t0b=%02X u10=%02X retry %u)", why, c->otg.mode, o->r.cmd, o->r.rt, o->r.snk, o->cc,
        o->r.usbin, c->otg.retries);
}

static VOID OtgSaveAuto(ULONG on)
{
    WDFKEY key; DECLARE_CONST_UNICODE_STRING(name, L"OtgAuto");
    if (!NT_SUCCESS(WdfDriverOpenParametersRegistryKey(WdfGetDriver(), KEY_SET_VALUE, WDF_NO_OBJECT_ATTRIBUTES, &key))) return;
    WdfRegistryAssignULong(key, &name, on);
    WdfRegistryClose(key);
}

static ULONG OtgLoadAuto(VOID)
{
    WDFKEY key; ULONG v = 1; DECLARE_CONST_UNICODE_STRING(name, L"OtgAuto");   /* default 1 */
    if (NT_SUCCESS(WdfDriverOpenParametersRegistryKey(WdfGetDriver(), KEY_READ, WDF_NO_OBJECT_ATTRIBUTES, &key))) {
        if (!NT_SUCCESS(WdfRegistryQueryULong(key, &name, &v))) v = 1;
        WdfRegistryClose(key);
    }
    return v != 0;
}

static ULONG PowerState(const SAMPLE *s)
{
    if (!s->ok) return 0;   /* gauge unreadable: capacity "unknown", no AC claim */
    return (s->usb ? BATTERY_POWER_ON_LINE : 0) | (s->charging ? BATTERY_CHARGING : 0) |
           (!s->usb ? BATTERY_DISCHARGING : 0);
}

static VOID Publish(WDFDEVICE dev)
{
    static const char *chg[8] = { "inhibit", "trickle", "pre", "fullon", "taper", "done", "pause", "disabled" };
    static const char *mode[3] = { "manual", "manual-on", "auto" };   /* manual = keep what it is (load with OtgAuto=0, or SET off) */
    PDEV_CTX c = GetCtx(dev); SAMPLE sm, *s = &sm; OTG_SNAP o; OTG_ST t; const char *why; ULONG n; int ocv; BOOLEAN w;
    WCHAR line[512]; size_t len; WDFKEY key; UNICODE_STRING name, val;
    WdfWaitLockAcquire(c->lock, NULL);
    sm = c->last; ocv = c->ocv; o = c->snap; t = c->otg; why = c->why; n = c->decisions; w = c->wr != NULL;
    WdfWaitLockRelease(c->lock);
    RtlStringCchPrintfW(line, ARRAYSIZE(line), L"vbat=%lumV ibat=%ldmA ocv=%dmV pct=%lu est=%u usb=%d chg=%S apsd=0x%02X icl=%lumA fv=%lumV "
        L"socreg=%lu sdam=v%u/soc%u/t%u/rbat%u",
        s->mv, s->ma, ocv, s->pct, s->ok ? SocFromOcv(ocv) : 0, s->usb, chg[s->chg & 7], s->apsd, (ULONG)s->icl * 50, s->fv,
        s->socReg, s->sdam[0], s->sdam[1], s->sdam[2] | s->sdam[3] << 8, s->sdam[4] | s->sdam[5] << 8);
    /* otg= is the boost (DCDC 40 b0); rp/usbin/cc as read; last= the latest decision (n = count since load) */
    if (NT_SUCCESS(RtlStringCchLengthW(line, ARRAYSIZE(line), &len)))
        RtlStringCchPrintfW(line + len, ARRAYSIZE(line) - len, L" | otg=%S mode=%S rp=%u usbin=%u cc=%u/%u fault=%u retry=%u%S "
            L"regs=40:%02X,10:%02X,52:%02X,53:%02X,t06:%02X,t0b:%02X,t44:%02X,u10:%02X n=%lu last=\"%S\"",
            !w ? "nowrite" : !o.ok ? "unread" : (o.r.cmd & 1) ? "on" : "off", mode[t.mode % 3], OtgRp(&o.r), (o.r.usbin >> 4) & 1,
            o.cc & 1, (o.cc >> 1) & 1, o.r.rt & 7, t.retries, t.gaveUp ? "(gave up)" : "",
            o.r.cmd, o.r.rt, o.cl, o.cfg, o.r.snk, o.cc, o.mcfg, o.r.usbin, n, why ? why : "-");
    if (!NT_SUCCESS(WdfDeviceOpenRegistryKey(dev, PLUGPLAY_REGKEY_DEVICE, KEY_SET_VALUE, WDF_NO_OBJECT_ATTRIBUTES, &key))) return;
    RtlInitUnicodeString(&name, L"RuanBattStatus");
    RtlInitUnicodeString(&val, line);
    WdfRegistryAssignUnicodeString(key, &name, &val);
    WdfRegistryClose(key);
}

/* ---------------- battc miniclass callbacks ---------------- */
NTSTATUS BtQueryTag(PVOID ctx, PULONG tag) { UNREFERENCED_PARAMETER(ctx); *tag = BATT_TAG; return STATUS_SUCCESS; }

NTSTATUS BtQueryStatus(PVOID ctx, ULONG tag, PBATTERY_STATUS bs)
{
    PDEV_CTX c = (PDEV_CTX)ctx; SAMPLE s;
    if (tag != BATT_TAG) return STATUS_NO_SUCH_DEVICE;
    Sample(c, &s);
    bs->PowerState = PowerState(&s);
    if (!s.ok) {
        bs->Capacity = BATTERY_UNKNOWN_CAPACITY; bs->Voltage = BATTERY_UNKNOWN_VOLTAGE; bs->Rate = BATTERY_UNKNOWN_RATE;
        return STATUS_SUCCESS;
    }
    bs->Capacity = DESIGN_MWH * s.pct / 100;
    bs->Voltage = s.mv;
    bs->Rate = s.ma ? (LONG)((LONGLONG)s.ma * (LONG)s.mv / 1000) : (LONG)BATTERY_UNKNOWN_RATE;   /* mW */
    return STATUS_SUCCESS;
}

static NTSTATUS PutStr(PVOID buf, ULONG len, PULONG ret, PCWSTR str)
{
    ULONG n = (ULONG)(wcslen(str) + 1) * sizeof(WCHAR);
    *ret = n;
    if (len < n) return STATUS_BUFFER_TOO_SMALL;
    RtlCopyMemory(buf, str, n);
    return STATUS_SUCCESS;
}

NTSTATUS BtQueryInfo(PVOID ctx, ULONG tag, BATTERY_QUERY_INFORMATION_LEVEL lvl, LONG atRate, PVOID buf, ULONG len, PULONG ret)
{
    PDEV_CTX c = (PDEV_CTX)ctx;
    UNREFERENCED_PARAMETER(atRate);
    *ret = 0;
    if (tag != BATT_TAG) return STATUS_NO_SUCH_DEVICE;
    switch (lvl) {
    case BatteryInformation: {
        BATTERY_INFORMATION bi;
        RtlZeroMemory(&bi, sizeof(bi));
        bi.Capabilities = BATTERY_SYSTEM_BATTERY;
        bi.Technology = 1;                        /* rechargeable */
        RtlCopyMemory(bi.Chemistry, "LIon", 4);
        bi.DesignedCapacity = DESIGN_MWH;
        bi.FullChargedCapacity = DESIGN_MWH;
        bi.DefaultAlert1 = DESIGN_MWH * 7 / 100;  /* low */
        bi.DefaultAlert2 = DESIGN_MWH * 4 / 100;  /* warning */
        *ret = sizeof(bi);
        if (len < sizeof(bi)) return STATUS_BUFFER_TOO_SMALL;
        RtlCopyMemory(buf, &bi, sizeof(bi));
        return STATUS_SUCCESS;
    }
    case BatteryEstimatedTime: {
        SAMPLE s; ULONG t = BATTERY_UNKNOWN_TIME;
        Sample(c, &s);
        if (s.ok && !s.usb && s.ma < 0) t = (ULONG)((ULONGLONG)(DESIGN_MWH * s.pct / 100) * 3600 / ((ULONGLONG)-s.ma * s.mv / 1000));
        *ret = sizeof(ULONG);
        if (len < sizeof(ULONG)) return STATUS_BUFFER_TOO_SMALL;
        *(PULONG)buf = t;
        return STATUS_SUCCESS;
    }
    case BatteryDeviceName:       return PutStr(buf, len, ret, L"ruan PM7250B battery");
    case BatteryManufactureName:  return PutStr(buf, len, ret, L"Xiaomi");
    case BatteryUniqueID:         return PutStr(buf, len, ret, L"RUAN0002-BAT0");
    case BatterySerialNumber:     return PutStr(buf, len, ret, L"0");
    default:                      return STATUS_INVALID_DEVICE_REQUEST;   /* temperature, granularity, date, ... */
    }
}

NTSTATUS BtSetNotify(PVOID ctx, ULONG tag, PBATTERY_NOTIFY n)
{
    UNREFERENCED_PARAMETER(ctx); UNREFERENCED_PARAMETER(n);
    return tag == BATT_TAG ? STATUS_SUCCESS : STATUS_NO_SUCH_DEVICE;   /* the 10 s poll notifies on every change */
}
NTSTATUS BtDisableNotify(PVOID ctx) { UNREFERENCED_PARAMETER(ctx); return STATUS_SUCCESS; }
NTSTATUS BtSetInfo(PVOID ctx, ULONG tag, BATTERY_SET_INFORMATION_LEVEL lvl, PVOID buf)
{
    UNREFERENCED_PARAMETER(ctx); UNREFERENCED_PARAMETER(tag); UNREFERENCED_PARAMETER(lvl); UNREFERENCED_PARAMETER(buf);
    return STATUS_NOT_SUPPORTED;   /* charging is the ADSP's: no charge/discharge control from here */
}

/* ---------------- poll: notify battc when power state or percent changes ---------------- */
VOID BtPoll(WDFTIMER t)
{
    WDFDEVICE dev = (WDFDEVICE)WdfTimerGetParentObject(t);
    PDEV_CTX c = GetCtx(dev); SAMPLE s; ULONG ps;
    Sample(c, &s);
    if (s.ok) { SocTrack(&c->pct, &c->ocv, &c->polls, (int)s.mv, (int)s.ma, s.full); s.pct = c->pct; }
    ps = PowerState(&s);
    WdfWaitLockAcquire(c->lock, NULL);
    c->last = s;
    WdfWaitLockRelease(c->lock);
    Publish(dev);
    if (ps != c->lastState || s.pct != c->lastPct) {
        LOG("state %lX pct %lu ocv %d vbat %lu mV ibat %ld mA chg %lu", ps, s.pct, c->ocv, s.mv, s.ma, s.chg);
        c->lastState = ps; c->lastPct = s.pct;
        WdfWaitLockAcquire(c->clsLock, NULL);
        if (c->cls) BatteryClassStatusNotify(c->cls);
        WdfWaitLockRelease(c->clsLock);
    }
    if (c->polling) WdfTimerStart(t, WDF_REL_TIMEOUT_IN_MS(POLL_MS));
}

/* ---------------- USB-C boost: 1 s policy tick + \\.\RuanUsbPower ---------------- */
static const char *OtgApply(PDEV_CTX c, int act, const char *why)
{
    if (act == OTG_SET_ON && !OtgBoost(c, TRUE)) { OtgOnFailed(&c->otg); return "boost on: write FAILED (counts as a retry)"; }
    if (act == OTG_SET_OFF && !OtgBoost(c, FALSE)) return "boost off: write FAILED (tried again next tick)";
    return why;
}

VOID OtgTick(WDFTIMER t)
{
    WDFDEVICE dev = (WDFDEVICE)WdfTimerGetParentObject(t);
    PDEV_CTX c = GetCtx(dev); OTG_SNAP o; const char *why = NULL; int act;
    WdfWaitLockAcquire(c->lock, NULL);
    OtgSnap(c, &o);
    act = (o.ok && c->wr) ? OtgStep(&c->otg, &o.r, &why) : OTG_NONE;   /* unreadable: no decision, no write */
    if (act != OTG_NONE) why = OtgApply(c, act, why);
    if (why) OtgNote(c, why, &o);
    c->snap = o;
    WdfWaitLockRelease(c->lock);
    if (why) Publish(dev);
    if (c->polling) WdfTimerStart(t, WDF_REL_TIMEOUT_IN_MS(OTG_MS));
}

/* Admin only, checked per call so the battery FDO keeps its default security (non-elevated battery readers still work):
   an access check against D:P(A;;GA;;;SY)(A;;GA;;;BA). A UAC-filtered token has BA deny-only and fails it. */
static BOOLEAN CallerIsAdmin(PIRP irp)
{
    ULONG aclBuf[32]; PACL acl = (PACL)aclBuf; SECURITY_DESCRIPTOR sd; SECURITY_SUBJECT_CONTEXT sc;
    GENERIC_MAPPING map = { FILE_GENERIC_READ, FILE_GENERIC_WRITE, FILE_GENERIC_EXECUTE, FILE_ALL_ACCESS };
    ACCESS_MASK granted = 0; NTSTATUS st = STATUS_ACCESS_DENIED; BOOLEAN ok;
    if (irp->RequestorMode == KernelMode) return TRUE;
    if (!NT_SUCCESS(RtlCreateAcl(acl, sizeof(aclBuf), ACL_REVISION)) ||
        !NT_SUCCESS(RtlAddAccessAllowedAce(acl, ACL_REVISION, FILE_ALL_ACCESS, SeExports->SeLocalSystemSid)) ||
        !NT_SUCCESS(RtlAddAccessAllowedAce(acl, ACL_REVISION, FILE_ALL_ACCESS, SeExports->SeAliasAdminsSid)) ||
        !NT_SUCCESS(RtlCreateSecurityDescriptor(&sd, SECURITY_DESCRIPTOR_REVISION)) ||
        !NT_SUCCESS(RtlSetDaclSecurityDescriptor(&sd, TRUE, acl, FALSE)) ||
        !NT_SUCCESS(RtlSetOwnerSecurityDescriptor(&sd, SeExports->SeAliasAdminsSid, FALSE)) ||   /* access checks want owner + group */
        !NT_SUCCESS(RtlSetGroupSecurityDescriptor(&sd, SeExports->SeLocalSystemSid, FALSE))) return FALSE;
    SeCaptureSubjectContext(&sc);
    ok = SeAccessCheck(&sd, &sc, FALSE, FILE_WRITE_DATA, 0, NULL, &map, UserMode, &granted, &st);
    SeReleaseSubjectContext(&sc);
    return ok && NT_SUCCESS(st);
}

/* Completed inline, never queued or pended (the 1.0.0.2 stop hang was a request nobody completed). */
static NTSTATUS UsbPwrIoctl(WDFDEVICE dev, PIRP irp, ULONG code, ULONG_PTR *info)
{
    PDEV_CTX c = GetCtx(dev); PIO_STACK_LOCATION sl = IoGetCurrentIrpStackLocation(irp);
    RUAN_USBPWR *out = (RUAN_USBPWR *)irp->AssociatedIrp.SystemBuffer; ULONG mode = 0;
    NTSTATUS st = STATUS_SUCCESS; OTG_SNAP o; const char *why = NULL;
    *info = 0;
    if (!CallerIsAdmin(irp)) return STATUS_ACCESS_DENIED;
    if (sl->Parameters.DeviceIoControl.OutputBufferLength < sizeof(RUAN_USBPWR)) return STATUS_BUFFER_TOO_SMALL;
    if (code == IOCTL_RUANUSB_SET) {
        if (sl->Parameters.DeviceIoControl.InputBufferLength < sizeof(ULONG)) return STATUS_INVALID_PARAMETER;
        mode = *(PULONG)out;   /* METHOD_BUFFERED: in and out share the system buffer */
        if (mode > OTG_AUTO) return STATUS_INVALID_PARAMETER;
    }
    WdfWaitLockAcquire(c->lock, NULL);
    OtgSnap(c, &o);
    if (code == IOCTL_RUANUSB_SET) {
        if (!c->wr || !o.ok) st = STATUS_DEVICE_NOT_READY;
        else if (mode == OTG_MANUAL_ON && OtgExternal(&o.r)) { st = STATUS_DEVICE_BUSY; why = "SET on refused: a dock, charger or PC powers the port"; }
        else {
            OTG_ST fresh = { mode };
            fresh.on = (o.r.cmd & 1) && mode != OTG_MANUAL_OFF;
            c->otg = fresh;
            why = mode == OTG_AUTO ? "SET auto" : mode == OTG_MANUAL_ON ? "SET on (manual)" : "SET off (manual)";
            if (mode != OTG_AUTO && !OtgBoost(c, mode == OTG_MANUAL_ON)) {
                c->otg.on = 0; st = STATUS_IO_DEVICE_ERROR;
                why = mode == OTG_MANUAL_ON ? "SET on (manual): write FAILED" : "SET off (manual): write FAILED";
            } else if (mode == OTG_MANUAL_ON) c->otg.on = 1;
        }
        if (why) { OtgSnap(c, &o); OtgNote(c, why, &o); }
    }
    c->snap = o;
    RtlZeroMemory(out, sizeof(*out));
    out->size = sizeof(*out); out->mode = c->otg.mode; out->boost = o.r.cmd & 1; out->source = OtgRp(&o.r);
    out->usbin = (o.r.usbin >> 4) & 1; out->cc = o.cc & 3; out->fault = o.r.rt & 7;
    out->retries = c->otg.retries | (c->otg.gaveUp ? 0x100 : 0);
    out->flags = (c->wr ? 1 : 0) | (o.ok ? 2 : 0);
    out->raw1 = o.r.cmd | (ULONG)o.r.rt << 8 | (ULONG)o.cl << 16 | (ULONG)o.cfg << 24;
    out->raw2 = o.r.snk | (ULONG)o.cc << 8 | (ULONG)o.mcfg << 16 | (ULONG)o.r.usbin << 24;
    RtlStringCchCopyA(out->last, sizeof(out->last), c->why ? c->why : "-");
    WdfWaitLockRelease(c->lock);
    if (code == IOCTL_RUANUSB_SET && st == STATUS_SUCCESS) OtgSaveAuto(mode == OTG_AUTO);
    if (why) Publish(dev);
    *info = sizeof(*out);
    return st;
}

/* ---------------- KMDF plumbing (as the WDK simbatt sample) ---------------- */
/* WDM preprocess, not a WDF queue: battc completes/pends the IRP itself, so a WDFREQUEST around it would never be
   completed and device stop/remove would wait on it forever (2026-12-03: pnputil /restart-device hung on RUAN0002). */
NTSTATUS BtIoctl(WDFDEVICE dev, PIRP irp)
{
    PDEV_CTX c = GetCtx(dev); NTSTATUS st = STATUS_NOT_SUPPORTED;
    ULONG code = IoGetCurrentIrpStackLocation(irp)->Parameters.DeviceIoControl.IoControlCode;
    if (code == IOCTL_RUANUSB_GET || code == IOCTL_RUANUSB_SET) {
        ULONG_PTR info;
        st = UsbPwrIoctl(dev, irp, code, &info);
        irp->IoStatus.Status = st; irp->IoStatus.Information = NT_SUCCESS(st) || st == STATUS_DEVICE_BUSY ? info : 0;
        IoCompleteRequest(irp, IO_NO_INCREMENT);
        return st;
    }
    WdfWaitLockAcquire(c->clsLock, NULL);
    if (c->cls) st = BatteryClassIoctl(c->cls, irp);
    WdfWaitLockRelease(c->clsLock);
    if (st != STATUS_NOT_SUPPORTED) return st;
    IoSkipCurrentIrpStackLocation(irp);   /* not a battery IOCTL: WDF fails it (no queue) */
    return WdfDeviceWdmDispatchPreprocessedIrp(dev, irp);
}

NTSTATUS BtPrepare(WDFDEVICE dev, WDFCMRESLIST raw, WDFCMRESLIST xl)
{
    PDEV_CTX c = GetCtx(dev); ULONG i, n, ver, chans; BATTERY_MINIPORT_INFO_V1_1 bi; NTSTATUS st;
    volatile ULONG *cnfg = NULL; PHYSICAL_ADDRESS pa;
    UNREFERENCED_PARAMETER(raw);
    for (i = 0; i < WdfCmResourceListGetCount(xl); i++) {
        PCM_PARTIAL_RESOURCE_DESCRIPTOR d = WdfCmResourceListGetDescriptor(xl, i);
        ULONGLONG base;
        if (d->Type != CmResourceTypeMemory) continue;
        base = (ULONGLONG)d->u.Memory.Start.QuadPart;
        if (base == ARB_CORE_PHYS && d->u.Memory.Length >= ARB_CORE_LEN && !c->core)
            c->core = (PUCHAR)MmMapIoSpaceEx(d->u.Memory.Start, ARB_CORE_LEN, PAGE_READWRITE | PAGE_NOCACHE);
        else if (base == ARB_OBS_PHYS && d->u.Memory.Length >= ARB_OBS_LEN && !c->obs)
            c->obs = (PUCHAR)MmMapIoSpaceEx(d->u.Memory.Start, ARB_OBS_LEN, PAGE_READWRITE | PAGE_NOCACHE);
        else LOG("mem %I64X len %lX is not ours - ignored", base, d->u.Memory.Length);
    }
    if (c->core && c->obs) {
        ver = READ_REGISTER_ULONG((volatile ULONG *)(c->core + ARB_VERSION));
        chans = READ_REGISTER_ULONG((volatile ULONG *)(c->core + ARB_FEATURES)) & 0x7FF;
        if (chans == 0 || chans > 1024) chans = 1024;
        LOG("arbiter version %08lX channels %lu", ver, chans);
        if (ver >= 0x70000000u && ver < 0x80000000u) {   /* v7 layout only (observer 0x20 per APID); else stay "unknown" */
            pa.QuadPart = (LONGLONG)ARB_CNFG_PHYS;          /* owner table, read only (not in _CRS, like ruanbuttons' ranges) */
            cnfg = (volatile ULONG *)MmMapIoSpaceEx(pa, PAGE_SIZE, PAGE_READONLY | PAGE_NOCACHE);
            for (n = 0; n < chans; n++) {
                ULONG map = READ_REGISTER_ULONG((volatile ULONG *)(c->core + ARB_CHANNEL(n))), p;
                for (p = 0; p < P_COUNT; p++)
                    if (map && ((map >> 8) & 0xFFF) == g_ppid[p] &&
                        (!c->found[p] || (p == P_DCDC && cnfg && (READ_REGISTER_ULONG(cnfg + n) & 7) == 0))) {   /* DCDC: prefer EE 0's */
                        c->found[p] = TRUE; c->apid[p] = (USHORT)n;
                    }
            }
            /* boost write path: only the DCDC APID's own channel page, only if EE 0 owns it */
            if (c->found[P_DCDC] && cnfg && (READ_REGISTER_ULONG(cnfg + c->apid[P_DCDC]) & 7) == 0) {
                pa.QuadPart = (LONGLONG)(ARB_CHNL_PHYS + 0x1000ull * c->apid[P_DCDC]);
                c->wr = (PUCHAR)MmMapIoSpaceEx(pa, PAGE_SIZE, PAGE_READWRITE | PAGE_NOCACHE);
            }
            LOG("otg: dcdc apid %u owner %ld -> write path %s", c->apid[P_DCDC],
                (c->found[P_DCDC] && cnfg) ? (LONG)(READ_REGISTER_ULONG(cnfg + c->apid[P_DCDC]) & 7) : -1L, c->wr ? "mapped" : "none");
            if (cnfg) MmUnmapIoSpace((PVOID)cnfg, PAGE_SIZE);
        }
        LOG("apid chgr %d:%u dcdc %d:%u usb %d:%u qg %d:%u typec %d:%u", c->found[P_CHGR], c->apid[P_CHGR], c->found[P_DCDC], c->apid[P_DCDC],
            c->found[P_USB], c->apid[P_USB], c->found[P_QG], c->apid[P_QG], c->found[P_TYPEC], c->apid[P_TYPEC]);
    } else LOG("arbiter not mapped (core %p obs %p): battery reported as unknown", c->core, c->obs);

    RtlZeroMemory(&bi, sizeof(bi));
    bi.MajorVersion = BATTERY_CLASS_MAJOR_VERSION;
    bi.MinorVersion = BATTERY_CLASS_MINOR_VERSION_1;
    bi.Context = c;
    bi.QueryTag = BtQueryTag;
    bi.QueryInformation = BtQueryInfo;
    bi.SetInformation = BtSetInfo;
    bi.QueryStatus = BtQueryStatus;
    bi.SetStatusNotify = BtSetNotify;
    bi.DisableStatusNotify = BtDisableNotify;
    bi.Pdo = WdfDeviceWdmGetPhysicalDevice(dev);
    bi.Fdo = WdfDeviceWdmGetDeviceObject(dev);
    WdfWaitLockAcquire(c->clsLock, NULL);
    st = BatteryClassInitializeDevice((PBATTERY_MINIPORT_INFO)&bi, &c->cls);
    WdfWaitLockRelease(c->clsLock);
    LOG("BatteryClassInitializeDevice -> %08X", st);
    return st;
}

NTSTATUS BtRelease(WDFDEVICE dev, WDFCMRESLIST xl)
{
    PDEV_CTX c = GetCtx(dev); UNREFERENCED_PARAMETER(xl);
    WdfWaitLockAcquire(c->clsLock, NULL);
    if (c->cls) { BatteryClassUnload(c->cls); c->cls = NULL; }
    WdfWaitLockRelease(c->clsLock);
    WdfWaitLockAcquire(c->lock, NULL);   /* an RuanUsbPower IOCTL may be reading right now */
    if (c->wr) { MmUnmapIoSpace(c->wr, PAGE_SIZE); c->wr = NULL; }
    if (c->core) { MmUnmapIoSpace(c->core, ARB_CORE_LEN); c->core = NULL; }
    if (c->obs) { MmUnmapIoSpace(c->obs, ARB_OBS_LEN); c->obs = NULL; }
    WdfWaitLockRelease(c->lock);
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
static VOID BtQuiet(PVOID ctx, PVOID on, PVOID bits)
{
    PDEV_CTX c = (PDEV_CTX)ctx;
    if (on) {
        if (!c->quiet) {
            c->quietPolling = c->polling; c->polling = FALSE;
            WdfTimerStop(c->poll, TRUE); WdfTimerStop(c->otgTimer, TRUE);
            WdfWaitLockAcquire(c->lock, NULL); c->quiet = TRUE; WdfWaitLockRelease(c->lock);   /* every SPMI access holds lock: none after this */
        }
        if (bits) InterlockedOr((LONG *)bits, 1);   /* ruanbatt = bit 0 */
    } else if (c->quiet) {
        c->quiet = FALSE;
        if (c->quietPolling) {
            c->polling = TRUE;
            WdfTimerStart(c->poll, WDF_REL_TIMEOUT_IN_MS(100));
            if (c->wr) WdfTimerStart(c->otgTimer, WDF_REL_TIMEOUT_IN_MS(OTG_MS));
        }
    }
}

NTSTATUS BtD0Entry(WDFDEVICE dev, WDF_POWER_DEVICE_STATE prev)
{
    PDEV_CTX c = GetCtx(dev); OTG_SNAP o; UNREFERENCED_PARAMETER(prev);
    c->lastState = ~0u; c->polling = TRUE;
    WdfWaitLockAcquire(c->lock, NULL);
    OtgSnap(c, &o);
    RtlZeroMemory(&c->otg, sizeof(c->otg));
    c->otg.mode = OtgLoadAuto() ? OTG_AUTO : OTG_MANUAL_OFF;   /* OtgAuto=0: manual, the boot state is kept (supervised if on) */
    c->otg.on = o.ok && (o.r.cmd & 1) && c->otg.mode == OTG_AUTO;   /* manual: only the Rp safety-off acts */
    c->snap = o;
    OtgNote(c, c->otg.mode == OTG_AUTO ? "load: auto" : "load: manual (OtgAuto=0), boot state kept", &o);
    WdfWaitLockRelease(c->lock);
    WdfTimerStart(c->poll, WDF_REL_TIMEOUT_IN_MS(100));
    if (c->wr) WdfTimerStart(c->otgTimer, WDF_REL_TIMEOUT_IN_MS(OTG_MS));   /* no write path: GET still reads, no policy */
    c->quietObj = QuietRegister(c, BtQuiet, &c->quietReg);
    if (!c->quietObj) LOG("RuanSpmiQuiet callback not registered (%s)", "gpucore then needs Start 4 or the script pause");
    return STATUS_SUCCESS;
}

NTSTATUS BtD0Exit(WDFDEVICE dev, WDF_POWER_DEVICE_STATE target)
{
    PDEV_CTX c = GetCtx(dev); UNREFERENCED_PARAMETER(target);
    QuietUnregister(&c->quietObj, &c->quietReg);
    c->quiet = FALSE; c->quietPolling = FALSE;   /* a resume can no longer reach us */
    c->polling = FALSE;
    WdfTimerStop(c->poll, TRUE);
    WdfTimerStop(c->otgTimer, TRUE);   /* the boost stays as it is */
    return STATUS_SUCCESS;
}

NTSTATUS BtDeviceAdd(WDFDRIVER drv, PWDFDEVICE_INIT init)
{
    WDF_PNPPOWER_EVENT_CALLBACKS pnp; WDF_OBJECT_ATTRIBUTES a; WDFDEVICE dev; NTSTATUS st;
    WDF_TIMER_CONFIG tc; PDEV_CTX c;
    DECLARE_CONST_UNICODE_STRING(devName, L"\\Device\\RuanUsbPower");
    DECLARE_CONST_UNICODE_STRING(link, L"\\DosDevices\\RuanUsbPower");
    UNREFERENCED_PARAMETER(drv);
    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&pnp);
    pnp.EvtDevicePrepareHardware = BtPrepare;
    pnp.EvtDeviceReleaseHardware = BtRelease;
    pnp.EvtDeviceD0Entry = BtD0Entry;
    pnp.EvtDeviceD0Exit = BtD0Exit;
    WdfDeviceInitSetPnpPowerEventCallbacks(init, &pnp);
    st = WdfDeviceInitAssignWdmIrpPreprocessCallback(init, BtIoctl, IRP_MJ_DEVICE_CONTROL, NULL, 0);
    if (!NT_SUCCESS(st)) return st;
    st = WdfDeviceInitAssignName(init, &devName);   /* a symbolic link needs a named device object */
    if (!NT_SUCCESS(st)) return st;
    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&a, DEV_CTX);
    st = WdfDeviceCreate(&init, &a, &dev);
    if (!NT_SUCCESS(st)) return st;
    c = GetCtx(dev);
    c->pct = ~0u;   /* not seeded */
    st = WdfWaitLockCreate(WDF_NO_OBJECT_ATTRIBUTES, &c->lock);
    if (NT_SUCCESS(st)) st = WdfWaitLockCreate(WDF_NO_OBJECT_ATTRIBUTES, &c->clsLock);
    if (!NT_SUCCESS(st)) return st;
    WDF_TIMER_CONFIG_INIT(&tc, BtPoll);   /* passive one-shot, re-armed in BtPoll (as ruantouchbb) */
    tc.AutomaticSerialization = FALSE;
    WDF_OBJECT_ATTRIBUTES_INIT(&a);
    a.ParentObject = dev;
    a.ExecutionLevel = WdfExecutionLevelPassive;
    st = WdfTimerCreate(&tc, &a, &c->poll);
    if (!NT_SUCCESS(st)) return st;
    WDF_TIMER_CONFIG_INIT(&tc, OtgTick);
    tc.AutomaticSerialization = FALSE;
    st = WdfTimerCreate(&tc, &a, &c->otgTimer);
    if (!NT_SUCCESS(st)) return st;
    st = WdfDeviceCreateSymbolicLink(dev, &link);   /* \\.\RuanUsbPower; admin check per IOCTL */
    if (!NT_SUCCESS(st)) LOG("RuanUsbPower link failed %08X (battery unaffected)", st);
    return STATUS_SUCCESS;   /* battc registers GUID_DEVICE_BATTERY */
}

NTSTATUS DriverEntry(PDRIVER_OBJECT drv, PUNICODE_STRING path)
{
    WDF_DRIVER_CONFIG cfg;
    WDF_DRIVER_CONFIG_INIT(&cfg, BtDeviceAdd);
    return WdfDriverCreate(drv, path, WDF_NO_OBJECT_ATTRIBUTES, &cfg, WDF_NO_HANDLE);
}
