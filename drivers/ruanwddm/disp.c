/*
 * disp.c - MDSS DPU scanout, VidPN mode management, VSync timer, EDID and Backlight for ruanwddm.
 * SPDX-License-Identifier: MIT.
 */
#include <ntddk.h>
#include <initguid.h>
#include <dispmprt.h>
#include <ntstrsafe.h>
#include "disp.h"

/* MDSS offsets verified on SM7435 (ruan-live.dts + UEFI DpuScale.c) */
#define MDSS_PA_DEFAULT   0x0AE00000ULL
#define MDSS_LEN_DEFAULT  0x00100000UL
#define MDP_VIG0          0x05000u
#define SSPP_SRC_SIZE     0x00u
#define SSPP_SRC0_ADDR    0x14u
#define SSPP_SRC_YSTRIDE0 0x24u
#define MDP_CTL0          0x16000u
#define CTL_FLUSH         0x18u
#define MDP_INTF1         0x36000u
#define INTF_FRAME_COUNT  0xACu

#define PANEL_HTOTAL      1660u
#define PANEL_VTOTAL      5516u
#define VSYNC_PERIOD_100NS 166667LL   /* 60.0 Hz */

#define IOCTL_RUANBL_GET  0x80012000u
#define IOCTL_RUANBL_SET  0x80012004u

static const D3DDDIFORMAT gFormats[] = { D3DDDIFMT_A8R8G8B8, D3DDDIFMT_X8R8G8B8 };

/* ---------------- EDID 1.4 (DISPLAY\RUA7435, 1600x2560 @ 60 Hz, 163 x 261 mm) ---------------- */
static VOID BuildPanelEdid(UCHAR *e)
{
    static const UCHAR tpl[128] = {
        0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00,
        0x4A, 0xA1, 0x35, 0x74, 0x00, 0x00, 0x00, 0x00, 0x01, 0x22, 0x01, 0x04,
        0xA0, 0x10, 0x1A, 0x78, 0x06,
        0xEE, 0x91, 0xA3, 0x54, 0x4C, 0x99, 0x26, 0x0F, 0x50, 0x54,
        0x00, 0x00, 0x00,
        0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,
        0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,
        0x9B, 0xD6, 0x40, 0x3C, 0x60, 0x00, 0x8C, 0xAB, 0x1E, 0x0A, 0xA2, 0x00, 0xA3, 0x05, 0x01, 0x00, 0x00, 0x1E,
        0x00, 0x00, 0x00, 0xFC, 0x00, 'r', 'u', 'a', 'n', ' ', 'p', 'a', 'n', 'e', 'l', 0x0A, 0x20, 0x20,
        0x00, 0x00, 0x00, 0x10, 0x00, 0,0,0,0,0,0,0,0,0,0,0,0,0,
        0x00, 0x00, 0x00, 0x10, 0x00, 0,0,0,0,0,0,0,0,0,0,0,0,0,
        0x00, 0x00
    };
    UCHAR sum = 0;
    ULONG i;
    RtlCopyMemory(e, tpl, 128);
    for (i = 0; i < 127; i++) sum = (UCHAR)(sum + e[i]);
    e[127] = (UCHAR)(0x100u - sum);
}

/* ---------------- MDSS DPU scanout helpers ---------------- */
static ULONG MdssRd(RUAN_DISP *d, ULONG off)
{
    return READ_REGISTER_ULONG((volatile ULONG *)(d->mdssVa + off));
}
static VOID MdssWr(RUAN_DISP *d, ULONG off, ULONG val)
{
    WRITE_REGISTER_ULONG((volatile ULONG *)(d->mdssVa + off), val);
}

static VOID MdpScanPhysical(RUAN_DISP *d, ULONG hwPa, ULONG pitch)
{
    ULONG y0;
    if (!d->mdpLive || !d->mdssVa) return;
    y0 = MdssRd(d, MDP_VIG0 + SSPP_SRC_YSTRIDE0);
    if ((y0 & 0xFFFFu) != pitch)
        MdssWr(d, MDP_VIG0 + SSPP_SRC_YSTRIDE0, (y0 & 0xFFFF0000u) | (pitch & 0xFFFFu));
    MdssWr(d, MDP_VIG0 + SSPP_SRC0_ADDR, hwPa);
    __dsb(_ARM64_BARRIER_SY);
    MdssWr(d, MDP_CTL0 + CTL_FLUSH, 1u);   /* BIT0 = VIG0 */
    d->scanHwPa = hwPa;
    d->scanPitch = pitch;
}

/* ---------------- VSync 60 Hz high-res timer ---------------- */
static BOOLEAN VsyncNotifySync(PVOID ctx)
{
    RUAN_DISP *d = (RUAN_DISP *)ctx;
    DXGKARGCB_NOTIFY_INTERRUPT_DATA n;
    if (d->stopping || !d->vsyncOn) return FALSE;
    RtlZeroMemory(&n, sizeof n);
    n.InterruptType = DXGK_INTERRUPT_CRTC_VSYNC;
    n.Flags.ValidPhysicalAdapterMask = 1;
    n.CrtcVsync.VidPnTargetId = 0;
    n.CrtcVsync.PhysicalAddress = d->vsyncReportPa;
    n.CrtcVsync.PhysicalAdapterMask = 1;
    d->dx.DxgkCbNotifyInterrupt(d->dx.DeviceHandle, &n);
    return TRUE;
}

static VOID VsyncTimerCb(PEX_TIMER timer, PVOID ctx)
{
    RUAN_DISP *d = (RUAN_DISP *)ctx;
    BOOLEAN r = FALSE;
    UNREFERENCED_PARAMETER(timer);
    if (d->stopping || !d->vsyncOn) return;
    d->lastVsyncTime = (LONGLONG)KeQueryInterruptTime();
    InterlockedIncrement(&d->vsyncTicks);
    if (d->dx.DxgkCbSynchronizeExecution(d->dx.DeviceHandle, VsyncNotifySync, d, 0, &r) == STATUS_SUCCESS && r) {
        d->dx.DxgkCbQueueDpc(d->dx.DeviceHandle);
    }
}

VOID DispControlVsync(RUAN_DISP *d, BOOLEAN enable)
{
    static LONG logs;
    KIRQL irql;
    if (!d->vsyncTimer) return;
    if (InterlockedIncrement(&logs) <= 8) Say("disp: ControlVsync en=%d", enable);
    KeAcquireSpinLock(&d->vsyncLock, &irql);
    d->vsyncOn = enable;
    if (enable && !d->stopping) {
        d->lastVsyncTime = (LONGLONG)KeQueryInterruptTime();
        ExSetTimer(d->vsyncTimer, -VSYNC_PERIOD_100NS, VSYNC_PERIOD_100NS, NULL);
    } else {
        ExCancelTimer(d->vsyncTimer, NULL);
    }
    KeReleaseSpinLock(&d->vsyncLock, irql);
}

/* ---------------- Init / Stop / Release ---------------- */
VOID DispInit(RUAN_DISP *d, PDEVICE_OBJECT pdo, const DXGKRNL_INTERFACE *dx,
              PHYSICAL_ADDRESS mdssPa, ULONG mdssLen,
              PUCHAR vramVa, PHYSICAL_ADDRESS vramPa, SIZE_T vramLen, ULONG vramGva)
{
    NTSTATUS st;
    PHYSICAL_ADDRESS fbPa;
    d->pdo = pdo;
    d->dx = *dx;
    d->vramVa = vramVa;
    d->vramPa = vramPa;
    d->vramLen = vramLen;
    d->vramGva = vramGva;
    d->visible = TRUE;
    d->blLevel = 100;
    BuildPanelEdid(d->edid);
    KeInitializeSpinLock(&d->vsyncLock);

    RtlZeroMemory(&d->post, sizeof d->post);
    st = d->dx.DxgkCbAcquirePostDisplayOwnership(d->dx.DeviceHandle, &d->post);
    d->isInternal = NT_SUCCESS(st) && d->post.Width != 0;
    if (!d->isInternal) {
        d->post.Width = RUAN_FB_W;
        d->post.Height = RUAN_FB_H;
        d->post.Pitch = RUAN_FB_PITCH;
        d->post.ColorFormat = D3DDDIFMT_X8R8G8B8;
        d->post.PhysicAddress.QuadPart = (LONGLONG)RUAN_FB_BASE;
        d->post.TargetId = 0;
        d->post.AcpiId = 0;
    }
    d->curWidth = d->post.Width;
    d->curHeight = d->post.Height;
    d->curPitch = d->post.Pitch;
    d->curFmt = d->post.ColorFormat;
    d->curRot = D3DKMDT_VPPR_IDENTITY;
    d->vsyncReportPa = d->post.PhysicAddress;
    d->scanHwPa = d->post.PhysicAddress.LowPart ? d->post.PhysicAddress.LowPart : (ULONG)RUAN_FB_BASE;
    d->scanPitch = d->post.Pitch;

    fbPa = d->post.PhysicAddress.QuadPart ? d->post.PhysicAddress : (PHYSICAL_ADDRESS){ .QuadPart = (LONGLONG)RUAN_FB_BASE };
    d->gopVa = (PUCHAR)MmMapIoSpaceEx(fbPa, (SIZE_T)d->post.Height * d->post.Pitch, PAGE_READWRITE | PAGE_WRITECOMBINE);

    d->mdssPa.QuadPart = mdssPa.QuadPart ? mdssPa.QuadPart : (LONGLONG)MDSS_PA_DEFAULT;
    d->mdssLen = mdssLen ? mdssLen : MDSS_LEN_DEFAULT;
    d->mdssVa = (volatile UCHAR *)MmMapIoSpaceEx(d->mdssPa, d->mdssLen, PAGE_READWRITE | PAGE_NOCACHE);
    if (d->mdssVa) {
        ULONG sz = MdssRd(d, MDP_VIG0 + SSPP_SRC_SIZE);
        ULONG addr = MdssRd(d, MDP_VIG0 + SSPP_SRC0_ADDR);
        ULONG ys = MdssRd(d, MDP_VIG0 + SSPP_SRC_YSTRIDE0);
        ULONG fc = MdssRd(d, MDP_INTF1 + INTF_FRAME_COUNT);
        d->mdpLive = (sz == ((RUAN_FB_H << 16) | RUAN_FB_W)) &&
                     (addr == (ULONG)RUAN_FB_BASE || (addr >= 0xC0000000u && addr < 0xE0000000u));
        Say("disp: MDSS %I64x->%p VIG0 src=%08lx addr=%08lx ystride=%08lx fc=%lu mdpLive=%d internal=%d gop=%p",
            d->mdssPa.QuadPart, d->mdssVa, sz, addr, ys, fc, d->mdpLive, d->isInternal, d->gopVa);
    }

    d->vsyncTimer = ExAllocateTimer(VsyncTimerCb, d, EX_TIMER_HIGH_RESOLUTION);
    Say("disp: init ok (%ux%u pitch %u fmt %u post %I64x internal=%d hrTimer=%p)",
        d->curWidth, d->curHeight, d->curPitch, (UINT)d->curFmt, d->post.PhysicAddress.QuadPart, d->isInternal, d->vsyncTimer);
}

VOID DispStop(RUAN_DISP *d)
{
    if (d->stopping && !d->mdssVa && !d->gopVa && !d->vsyncTimer) return;
    d->stopping = TRUE;
    DispControlVsync(d, FALSE);
    if (d->vsyncTimer) {
        ExDeleteTimer(d->vsyncTimer, TRUE, TRUE, NULL);
        d->vsyncTimer = NULL;
    }
    if (d->mdpLive && d->post.PhysicAddress.LowPart) {
        if (d->gopVa) {
            RtlZeroMemory(d->gopVa, (SIZE_T)d->post.Height * d->post.Pitch);
            __dsb(_ARM64_BARRIER_SY);
        }
        MdpScanPhysical(d, d->post.PhysicAddress.LowPart, d->post.Pitch);
    }
    if (d->mdssVa) { MmUnmapIoSpace((PVOID)d->mdssVa, d->mdssLen); d->mdssVa = NULL; }
    if (d->gopVa) { MmUnmapIoSpace(d->gopVa, (SIZE_T)d->post.Height * d->post.Pitch); d->gopVa = NULL; }
    Say("disp: stopped (flips %ld fail %ld vsyncTicks %ld)", d->flips, d->flipFail, d->vsyncTicks);
}

NTSTATUS DispReleaseOwnership(RUAN_DISP *d, D3DDDI_VIDEO_PRESENT_TARGET_ID targetId, DXGK_DISPLAY_INFORMATION *di)
{
    UNREFERENCED_PARAMETER(targetId);
    if (d->gopVa) {
        RtlZeroMemory(d->gopVa, (SIZE_T)d->post.Height * d->post.Pitch);
        __dsb(_ARM64_BARRIER_SY);
    }
    if (d->mdpLive && d->post.PhysicAddress.LowPart) {
        MdpScanPhysical(d, d->post.PhysicAddress.LowPart, d->post.Pitch);
    }
    *di = d->post;
    return STATUS_SUCCESS;
}

/* ---------------- Brightness over \\.\RuanBacklight ---------------- */
static NTSTATUS BlIoctl(ULONG code, PVOID inBuf, ULONG inLen, PVOID outBuf, ULONG outLen)
{
    DECLARE_CONST_UNICODE_STRING(name, L"\\??\\RuanBacklight");
    PFILE_OBJECT file = NULL;
    PDEVICE_OBJECT dev = NULL;
    KEVENT ev;
    IO_STATUS_BLOCK iosb;
    PIRP irp;
    NTSTATUS st = IoGetDeviceObjectPointer((PUNICODE_STRING)&name, FILE_READ_DATA | FILE_WRITE_DATA, &file, &dev);
    if (!NT_SUCCESS(st)) return st;
    RtlZeroMemory(&iosb, sizeof iosb);
    KeInitializeEvent(&ev, NotificationEvent, FALSE);
    irp = IoBuildDeviceIoControlRequest(code, dev, inBuf, inLen, outBuf, outLen, FALSE, &ev, &iosb);
    if (!irp) { ObDereferenceObject(file); return STATUS_INSUFFICIENT_RESOURCES; }
    st = IoCallDriver(dev, irp);
    if (st == STATUS_PENDING) {
        LARGE_INTEGER to;
        to.QuadPart = -10LL * 1000 * 1000;
        if (KeWaitForSingleObject(&ev, Executive, KernelMode, FALSE, &to) == STATUS_TIMEOUT) {
            KIRQL oldIrql;
            KeRaiseIrql(APC_LEVEL, &oldIrql);
            if (!KeReadStateEvent(&ev)) IoCancelIrp(irp);
            KeLowerIrql(oldIrql);
            KeWaitForSingleObject(&ev, Executive, KernelMode, FALSE, NULL);
        }
        st = iosb.Status;
    }
    ObDereferenceObject(file);
    return st;
}

static VOID BlRefNoop(PVOID ctx) { UNREFERENCED_PARAMETER(ctx); }
static NTSTATUS BlGetPossible(PVOID ctx, ULONG sz, PUCHAR cnt, PUCHAR lvls)
{
    ULONG i, c = sz < 101 ? sz : 101;
    UNREFERENCED_PARAMETER(ctx);
    for (i = 0; i < c; i++) lvls[i] = (UCHAR)i;
    *cnt = (UCHAR)c;
    return STATUS_SUCCESS;
}
static NTSTATUS BlSet(PVOID ctx, UCHAR pct)
{
    RUAN_DISP *d = (RUAN_DISP *)ctx;
    ULONG p = pct > 100 ? 100 : pct;
    NTSTATUS st = BlIoctl(IOCTL_RUANBL_SET, &p, sizeof p, NULL, 0);
    if (NT_SUCCESS(st)) { d->blLevel = (UCHAR)p; d->blRead = TRUE; }
    return st;
}
static NTSTATUS BlGet(PVOID ctx, PUCHAR pct)
{
    RUAN_DISP *d = (RUAN_DISP *)ctx;
    if (!d->blRead) {
        ULONG out[2] = { 0, 0 };
        if (NT_SUCCESS(BlIoctl(IOCTL_RUANBL_GET, NULL, 0, out, sizeof out))) {
            d->blLevel = (UCHAR)(out[0] > 100 ? 100 : out[0]);
            d->blRead = TRUE;
        }
    }
    *pct = d->blLevel;
    return STATUS_SUCCESS;
}

NTSTATUS DispQueryInterface(RUAN_DISP *d, PQUERY_INTERFACE qi)
{
    PDXGK_BRIGHTNESS_INTERFACE bi;
    if (!RtlEqualMemory(qi->InterfaceType, &GUID_DEVINTERFACE_BRIGHTNESS, sizeof(GUID)) ||
        qi->Version != DXGK_BRIGHTNESS_INTERFACE_VERSION_1 ||
        qi->Size < sizeof(DXGK_BRIGHTNESS_INTERFACE))
        return STATUS_NOT_SUPPORTED;
    bi = (PDXGK_BRIGHTNESS_INTERFACE)qi->Interface;
    bi->Size = sizeof *bi;
    bi->Version = DXGK_BRIGHTNESS_INTERFACE_VERSION_1;
    bi->Context = d;
    bi->InterfaceReference = BlRefNoop;
    bi->InterfaceDereference = BlRefNoop;
    bi->GetPossibleBrightness = BlGetPossible;
    bi->SetBrightness = BlSet;
    bi->GetBrightness = BlGet;
    return STATUS_SUCCESS;
}

/* ---------------- Child & EDID DDIs ---------------- */
NTSTATUS DispQueryChildRelations(RUAN_DISP *d, PDXGK_CHILD_DESCRIPTOR rel, ULONG size)
{
    ULONG cnt;
    if (!rel || size < 2 * sizeof *rel) return STATUS_BUFFER_TOO_SMALL;
    cnt = (size / sizeof *rel) - 1;
    if (cnt == 0) return STATUS_BUFFER_TOO_SMALL;
    RtlZeroMemory(rel, sizeof *rel);
    rel[0].ChildDeviceType = TypeVideoOutput;
    rel[0].ChildCapabilities.HpdAwareness = HpdAwarenessInterruptible;
    rel[0].ChildCapabilities.Type.VideoOutput.InterfaceTechnology = d->isInternal ? D3DKMDT_VOT_INTERNAL : D3DKMDT_VOT_OTHER;
    rel[0].ChildCapabilities.Type.VideoOutput.MonitorOrientationAwareness = D3DKMDT_MOA_NONE;
    rel[0].ChildCapabilities.Type.VideoOutput.SupportsSdtvModes = FALSE;
    rel[0].AcpiUid = 0;
    rel[0].ChildUid = 0;
    return STATUS_SUCCESS;
}

NTSTATUS DispQueryChildStatus(RUAN_DISP *d, PDXGK_CHILD_STATUS cs)
{
    UNREFERENCED_PARAMETER(d);
    if (!cs || cs->ChildUid != 0) return STATUS_INVALID_PARAMETER;
    if (cs->Type == StatusConnection) {
        cs->HotPlug.Connected = TRUE;
        return STATUS_SUCCESS;
    }
    if (cs->Type == StatusRotation) {
        cs->Rotation.Angle = 0;
        return STATUS_SUCCESS;
    }
    return STATUS_NOT_SUPPORTED;
}

NTSTATUS DispQueryDeviceDescriptor(RUAN_DISP *d, ULONG uid, PDXGK_DEVICE_DESCRIPTOR dd)
{
    ULONG len;
    if (uid != 0 || !dd) return STATUS_INVALID_PARAMETER;
    if (dd->DescriptorOffset != 0) return STATUS_MONITOR_NO_MORE_DESCRIPTOR_DATA;
    len = dd->DescriptorLength < sizeof d->edid ? dd->DescriptorLength : sizeof d->edid;
    RtlCopyMemory(dd->DescriptorBuffer, d->edid, len);
    return STATUS_SUCCESS;
}

/* ---------------- VidPN DDIs ---------------- */
static BOOLEAN ValidFormat(D3DDDIFORMAT f)
{
    ULONG i;
    for (i = 0; i < ARRAYSIZE(gFormats); i++) if (gFormats[i] == f) return TRUE;
    return FALSE;
}

static NTSTATUS AddSourceModes(RUAN_DISP *d, const DXGK_VIDPNSOURCEMODESET_INTERFACE *si, D3DKMDT_HVIDPNSOURCEMODESET sset)
{
    ULONG i;
    for (i = 0; i < ARRAYSIZE(gFormats); i++) {
        D3DKMDT_VIDPN_SOURCE_MODE *m = NULL;
        NTSTATUS st = si->pfnCreateNewModeInfo(sset, &m);
        if (!NT_SUCCESS(st)) return st;
        m->Type = D3DKMDT_RMT_GRAPHICS;
        m->Format.Graphics.PrimSurfSize.cx = d->post.Width;
        m->Format.Graphics.PrimSurfSize.cy = d->post.Height;
        m->Format.Graphics.VisibleRegionSize = m->Format.Graphics.PrimSurfSize;
        m->Format.Graphics.Stride = d->post.Width * 4u;
        m->Format.Graphics.PixelFormat = gFormats[i];
        m->Format.Graphics.ColorBasis = D3DKMDT_CB_SCRGB;
        m->Format.Graphics.PixelValueAccessMode = D3DKMDT_PVAM_DIRECT;
        st = si->pfnAddMode(sset, m);
        if (!NT_SUCCESS(st)) {
            si->pfnReleaseModeInfo(sset, m);
            if (st != STATUS_GRAPHICS_MODE_ALREADY_IN_MODESET) return st;
        }
    }
    return STATUS_SUCCESS;
}

static VOID FillSignalInfo(RUAN_DISP *d, D3DKMDT_VIDEO_SIGNAL_INFO *vs)
{
    vs->VideoStandard = D3DKMDT_VSS_OTHER;
    vs->TotalSize.cx = d->post.Width;
    vs->TotalSize.cy = d->post.Height;
    vs->ActiveSize = vs->TotalSize;
    vs->VSyncFreq.Numerator = RUAN_FB_HZ;
    vs->VSyncFreq.Denominator = 1;
    vs->HSyncFreq.Numerator = RUAN_FB_HZ * PANEL_VTOTAL;
    vs->HSyncFreq.Denominator = 1;
    vs->PixelRate = (SIZE_T)PANEL_HTOTAL * PANEL_VTOTAL * RUAN_FB_HZ;
    vs->ScanLineOrdering = D3DDDI_VSSLO_PROGRESSIVE;
}

static NTSTATUS AddTargetModes(RUAN_DISP *d, const DXGK_VIDPNTARGETMODESET_INTERFACE *ti, D3DKMDT_HVIDPNTARGETMODESET tset)
{
    D3DKMDT_VIDPN_TARGET_MODE *m = NULL;
    NTSTATUS st = ti->pfnCreateNewModeInfo(tset, &m);
    if (!NT_SUCCESS(st)) return st;
    FillSignalInfo(d, &m->VideoSignalInfo);
    m->Preference = D3DKMDT_MP_PREFERRED;
    st = ti->pfnAddMode(tset, m);
    if (!NT_SUCCESS(st)) {
        ti->pfnReleaseModeInfo(tset, m);
        if (st != STATUS_GRAPHICS_MODE_ALREADY_IN_MODESET) return st;
    }
    return STATUS_SUCCESS;
}

NTSTATUS DispRecommendMonitorModes(RUAN_DISP *d, const DXGKARG_RECOMMENDMONITORMODES *arg)
{
    D3DKMDT_MONITOR_SOURCE_MODE *m = NULL;
    NTSTATUS st = arg->pMonitorSourceModeSetInterface->pfnCreateNewModeInfo(arg->hMonitorSourceModeSet, &m);
    if (!NT_SUCCESS(st)) return st;
    FillSignalInfo(d, &m->VideoSignalInfo);
    m->Origin = D3DKMDT_MCO_DRIVER;
    m->Preference = D3DKMDT_MP_PREFERRED;
    m->ColorBasis = D3DKMDT_CB_SRGB;
    m->ColorCoeffDynamicRanges.FirstChannel = 8;
    m->ColorCoeffDynamicRanges.SecondChannel = 8;
    m->ColorCoeffDynamicRanges.ThirdChannel = 8;
    m->ColorCoeffDynamicRanges.FourthChannel = 8;
    st = arg->pMonitorSourceModeSetInterface->pfnAddMode(arg->hMonitorSourceModeSet, m);
    if (!NT_SUCCESS(st)) {
        arg->pMonitorSourceModeSetInterface->pfnReleaseModeInfo(arg->hMonitorSourceModeSet, m);
        if (st != STATUS_GRAPHICS_MODE_ALREADY_IN_MODESET) return st;
    }
    return STATUS_SUCCESS;
}

NTSTATUS DispRecommendFunctionalVidPn(RUAN_DISP *d, const DXGKARG_RECOMMENDFUNCTIONALVIDPN *arg)
{
    UNREFERENCED_PARAMETER(d); UNREFERENCED_PARAMETER(arg);
    return STATUS_GRAPHICS_NO_RECOMMENDED_FUNCTIONAL_VIDPN;
}

NTSTATUS DispRecommendVidPnTopology(RUAN_DISP *d, const DXGKARG_RECOMMENDVIDPNTOPOLOGY *arg)
{
    UNREFERENCED_PARAMETER(d); UNREFERENCED_PARAMETER(arg);
    return STATUS_GRAPHICS_NO_RECOMMENDED_FUNCTIONAL_VIDPN;
}

NTSTATUS DispIsSupportedVidPn(RUAN_DISP *d, DXGKARG_ISSUPPORTEDVIDPN *arg)
{
    const DXGK_VIDPN_INTERFACE *vi = NULL;
    const DXGK_VIDPNTOPOLOGY_INTERFACE *ti = NULL;
    D3DKMDT_HVIDPNTOPOLOGY topo = 0;
    const D3DKMDT_VIDPN_PRESENT_PATH *path = NULL;
    NTSTATUS st;
    UNREFERENCED_PARAMETER(d);

    if (!arg->hDesiredVidPn) { arg->IsVidPnSupported = TRUE; return STATUS_SUCCESS; }
    arg->IsVidPnSupported = FALSE;
    st = d->dx.DxgkCbQueryVidPnInterface(arg->hDesiredVidPn, DXGK_VIDPN_INTERFACE_VERSION_V1, &vi);
    if (!NT_SUCCESS(st)) return st;
    st = vi->pfnGetTopology(arg->hDesiredVidPn, &topo, &ti);
    if (!NT_SUCCESS(st)) return st;
    st = ti->pfnAcquireFirstPathInfo(topo, &path);
    if (st == STATUS_GRAPHICS_DATASET_IS_EMPTY) { arg->IsVidPnSupported = TRUE; return STATUS_SUCCESS; }
    if (!NT_SUCCESS(st)) return st;
    while (path) {
        const D3DKMDT_VIDPN_PRESENT_PATH *next = NULL;
        BOOLEAN ok = (path->VidPnSourceId == 0 && path->VidPnTargetId == 0);
        if (ok && (path->ContentTransformation.Scaling != D3DKMDT_VPPS_IDENTITY &&
                   path->ContentTransformation.Scaling != D3DKMDT_VPPS_UNPINNED))
            ok = FALSE;
        if (ok && (path->ContentTransformation.Rotation != D3DKMDT_VPPR_IDENTITY &&
                   path->ContentTransformation.Rotation != D3DKMDT_VPPR_UNPINNED))
            ok = FALSE;
        if (ok) {
            D3DKMDT_HVIDPNSOURCEMODESET sset = 0;
            const DXGK_VIDPNSOURCEMODESET_INTERFACE *si = NULL;
            const D3DKMDT_VIDPN_SOURCE_MODE *spin = NULL;
            if (NT_SUCCESS(vi->pfnAcquireSourceModeSet(arg->hDesiredVidPn, 0, &sset, &si))) {
                if (NT_SUCCESS(si->pfnAcquirePinnedModeInfo(sset, &spin)) && spin) {
                    if (spin->Type != D3DKMDT_RMT_GRAPHICS ||
                        spin->Format.Graphics.PrimSurfSize.cx != d->post.Width ||
                        spin->Format.Graphics.PrimSurfSize.cy != d->post.Height ||
                        !ValidFormat(spin->Format.Graphics.PixelFormat))
                        ok = FALSE;
                    si->pfnReleaseModeInfo(sset, spin);
                }
                vi->pfnReleaseSourceModeSet(arg->hDesiredVidPn, sset);
            }
        }
        st = ok ? ti->pfnAcquireNextPathInfo(topo, path, &next) : STATUS_GRAPHICS_NO_MORE_ELEMENTS_IN_DATASET;
        ti->pfnReleasePathInfo(topo, path);
        if (!ok) return STATUS_SUCCESS;
        if (st == STATUS_GRAPHICS_NO_MORE_ELEMENTS_IN_DATASET) break;
        if (!NT_SUCCESS(st)) return st;
        path = next;
    }
    arg->IsVidPnSupported = TRUE;
    return STATUS_SUCCESS;
}

NTSTATUS DispEnumVidPnCofuncModality(RUAN_DISP *d, const DXGKARG_ENUMVIDPNCOFUNCMODALITY *arg)
{
    const DXGK_VIDPN_INTERFACE *vi = NULL;
    const DXGK_VIDPNTOPOLOGY_INTERFACE *ti = NULL;
    D3DKMDT_HVIDPNTOPOLOGY topo = 0;
    const D3DKMDT_VIDPN_PRESENT_PATH *path = NULL;
    NTSTATUS st;

    st = d->dx.DxgkCbQueryVidPnInterface(arg->hConstrainingVidPn, DXGK_VIDPN_INTERFACE_VERSION_V1, &vi);
    if (!NT_SUCCESS(st)) return st;
    st = vi->pfnGetTopology(arg->hConstrainingVidPn, &topo, &ti);
    if (!NT_SUCCESS(st)) return st;
    st = ti->pfnAcquireFirstPathInfo(topo, &path);
    if (st == STATUS_GRAPHICS_DATASET_IS_EMPTY) return STATUS_SUCCESS;
    if (!NT_SUCCESS(st)) return st;

    while (path) {
        const D3DKMDT_VIDPN_PRESENT_PATH *next = NULL;
        D3DKMDT_VIDPN_PRESENT_PATH local = *path;
        BOOLEAN mod = FALSE;

        if (!(arg->EnumPivotType == D3DKMDT_EPT_VIDPNSOURCE && arg->EnumPivot.VidPnSourceId == path->VidPnSourceId)) {
            D3DKMDT_HVIDPNSOURCEMODESET sset = 0;
            const DXGK_VIDPNSOURCEMODESET_INTERFACE *si = NULL;
            const D3DKMDT_VIDPN_SOURCE_MODE *pin = NULL;
            st = vi->pfnAcquireSourceModeSet(arg->hConstrainingVidPn, path->VidPnSourceId, &sset, &si);
            if (!NT_SUCCESS(st)) { ti->pfnReleasePathInfo(topo, path); return st; }
            st = si->pfnAcquirePinnedModeInfo(sset, &pin);
            if (NT_SUCCESS(st) && !pin) {
                vi->pfnReleaseSourceModeSet(arg->hConstrainingVidPn, sset);
                sset = 0;
                st = vi->pfnCreateNewSourceModeSet(arg->hConstrainingVidPn, path->VidPnSourceId, &sset, &si);
                if (NT_SUCCESS(st)) st = AddSourceModes(d, si, sset);
                if (NT_SUCCESS(st)) { st = vi->pfnAssignSourceModeSet(arg->hConstrainingVidPn, path->VidPnSourceId, sset); if (NT_SUCCESS(st)) sset = 0; }
            } else if (pin) si->pfnReleaseModeInfo(sset, pin);
            if (sset) vi->pfnReleaseSourceModeSet(arg->hConstrainingVidPn, sset);
            if (!NT_SUCCESS(st)) { ti->pfnReleasePathInfo(topo, path); return st; }
        }
        if (!(arg->EnumPivotType == D3DKMDT_EPT_VIDPNTARGET && arg->EnumPivot.VidPnTargetId == path->VidPnTargetId)) {
            D3DKMDT_HVIDPNTARGETMODESET tset = 0;
            const DXGK_VIDPNTARGETMODESET_INTERFACE *tgi = NULL;
            const D3DKMDT_VIDPN_TARGET_MODE *pin = NULL;
            st = vi->pfnAcquireTargetModeSet(arg->hConstrainingVidPn, path->VidPnTargetId, &tset, &tgi);
            if (!NT_SUCCESS(st)) { ti->pfnReleasePathInfo(topo, path); return st; }
            st = tgi->pfnAcquirePinnedModeInfo(tset, &pin);
            if (NT_SUCCESS(st) && !pin) {
                vi->pfnReleaseTargetModeSet(arg->hConstrainingVidPn, tset);
                tset = 0;
                st = vi->pfnCreateNewTargetModeSet(arg->hConstrainingVidPn, path->VidPnTargetId, &tset, &tgi);
                if (NT_SUCCESS(st)) st = AddTargetModes(d, tgi, tset);
                if (NT_SUCCESS(st)) { st = vi->pfnAssignTargetModeSet(arg->hConstrainingVidPn, path->VidPnTargetId, tset); if (NT_SUCCESS(st)) tset = 0; }
            } else if (pin) tgi->pfnReleaseModeInfo(tset, pin);
            if (tset) vi->pfnReleaseTargetModeSet(arg->hConstrainingVidPn, tset);
            if (!NT_SUCCESS(st)) { ti->pfnReleasePathInfo(topo, path); return st; }
        }
        if (!(arg->EnumPivotType == D3DKMDT_EPT_SCALING && arg->EnumPivot.VidPnSourceId == path->VidPnSourceId &&
              arg->EnumPivot.VidPnTargetId == path->VidPnTargetId) &&
            path->ContentTransformation.Scaling == D3DKMDT_VPPS_UNPINNED) {
            RtlZeroMemory(&local.ContentTransformation.ScalingSupport, sizeof local.ContentTransformation.ScalingSupport);
            local.ContentTransformation.ScalingSupport.Identity = 1;
            mod = TRUE;
        }
        if (!(arg->EnumPivotType == D3DKMDT_EPT_ROTATION && arg->EnumPivot.VidPnSourceId == path->VidPnSourceId &&
              arg->EnumPivot.VidPnTargetId == path->VidPnTargetId) &&
            path->ContentTransformation.Rotation == D3DKMDT_VPPR_UNPINNED) {
            RtlZeroMemory(&local.ContentTransformation.RotationSupport, sizeof local.ContentTransformation.RotationSupport);
            local.ContentTransformation.RotationSupport.Identity = 1;
            local.ContentTransformation.RotationSupport.Offset0 = 1;
            mod = TRUE;
        }
        if (mod) {
            st = ti->pfnUpdatePathSupportInfo(topo, &local);
            if (!NT_SUCCESS(st)) { ti->pfnReleasePathInfo(topo, path); return st; }
        }
        st = ti->pfnAcquireNextPathInfo(topo, path, &next);
        ti->pfnReleasePathInfo(topo, path);
        if (st == STATUS_GRAPHICS_NO_MORE_ELEMENTS_IN_DATASET) return STATUS_SUCCESS;
        if (!NT_SUCCESS(st)) return st;
        path = next;
    }
    return STATUS_SUCCESS;
}

NTSTATUS DispSetVidPnSourceVisibility(RUAN_DISP *d, const DXGKARG_SETVIDPNSOURCEVISIBILITY *arg)
{
    static LONG logs;
    if (arg->VidPnSourceId != 0) return STATUS_INVALID_PARAMETER;
    d->visible = arg->Visible;
    if (InterlockedIncrement(&logs) <= 8) Say("disp: SetVisibility %u", arg->Visible);
    return STATUS_SUCCESS;
}

NTSTATUS DispCommitVidPn(RUAN_DISP *d, const DXGKARG_COMMITVIDPN *arg)
{
    const DXGK_VIDPN_INTERFACE *vi = NULL;
    const DXGK_VIDPNTOPOLOGY_INTERFACE *ti = NULL;
    D3DKMDT_HVIDPNTOPOLOGY topo = 0;
    D3DKMDT_HVIDPNSOURCEMODESET sset = 0;
    const DXGK_VIDPNSOURCEMODESET_INTERFACE *si = NULL;
    const D3DKMDT_VIDPN_SOURCE_MODE *pin = NULL;
    SIZE_T paths = 0;
    NTSTATUS st;

    if (arg->Flags.PathPoweredOff) return STATUS_SUCCESS;
    st = d->dx.DxgkCbQueryVidPnInterface(arg->hFunctionalVidPn, DXGK_VIDPN_INTERFACE_VERSION_V1, &vi);
    if (NT_SUCCESS(st)) st = vi->pfnGetTopology(arg->hFunctionalVidPn, &topo, &ti);
    if (NT_SUCCESS(st)) st = ti->pfnGetNumPaths(topo, &paths);
    if (NT_SUCCESS(st) && paths != 0) {
        st = vi->pfnAcquireSourceModeSet(arg->hFunctionalVidPn, arg->AffectedVidPnSourceId, &sset, &si);
        if (NT_SUCCESS(st)) st = si->pfnAcquirePinnedModeInfo(sset, &pin);
    }
    if (NT_SUCCESS(st) && pin) {
        d->curWidth = pin->Format.Graphics.PrimSurfSize.cx;
        d->curHeight = pin->Format.Graphics.PrimSurfSize.cy;
        d->curPitch = pin->Format.Graphics.Stride;
        d->curFmt = pin->Format.Graphics.PixelFormat;
        Say("disp: CommitVidPn %ux%u pitch %u fmt %u primary %p", d->curWidth, d->curHeight, d->curPitch, (UINT)d->curFmt, arg->hPrimaryAllocation);
    } else if (NT_SUCCESS(st)) {
        Say("disp: CommitVidPn cleared (0 paths)");
    }
    if (pin && si && sset) si->pfnReleaseModeInfo(sset, pin);
    if (sset && vi) vi->pfnReleaseSourceModeSet(arg->hFunctionalVidPn, sset);
    return st;
}

NTSTATUS DispUpdateActiveVidPnPresentPath(RUAN_DISP *d, const DXGKARG_UPDATEACTIVEVIDPNPRESENTPATH *arg)
{
    if (!arg || arg->VidPnPresentPathInfo.VidPnSourceId != 0) return STATUS_INVALID_PARAMETER;
    d->curRot = arg->VidPnPresentPathInfo.ContentTransformation.Rotation;
    return STATUS_SUCCESS;
}

NTSTATUS DispQueryVidPnHWCapability(RUAN_DISP *d, DXGKARG_QUERYVIDPNHWCAPABILITY *arg)
{
    UNREFERENCED_PARAMETER(d);
    if (!arg || arg->SourceId != 0 || arg->TargetId != 0) return STATUS_INVALID_PARAMETER;
    RtlZeroMemory(&arg->VidPnHWCaps, sizeof arg->VidPnHWCaps);
    return STATUS_SUCCESS;
}

NTSTATUS DispSetVidPnSourceAddress(RUAN_DISP *d, const DXGKARG_SETVIDPNSOURCEADDRESS *arg)
{
    static LONG logs;
    ULONG hwPa = 0;
    ULONGLONG addr;
    if (!arg || arg->VidPnSourceId != 0) return STATUS_INVALID_PARAMETER;
    addr = (ULONGLONG)arg->PrimaryAddress.QuadPart;
    d->vsyncReportPa = arg->PrimaryAddress;
    if (InterlockedIncrement(&logs) <= 8)
        Say("disp: SetAddr seg %u addr %I64x", arg->PrimarySegment, addr);
    if (arg->PrimarySegment == 2 && addr >= d->vramGva && addr < (ULONGLONG)d->vramGva + d->vramLen) {
        ULONGLONG off = addr - d->vramGva;
        hwPa = (ULONG)(d->vramPa.QuadPart + off);
        if (d->mdpLive) {
            MdpScanPhysical(d, hwPa, d->curPitch ? d->curPitch : RUAN_FB_PITCH);
        } else if (d->vramVa && d->gopVa) {
            SIZE_T bytes = (SIZE_T)d->post.Height * d->post.Pitch;
            if (off + bytes <= d->vramLen) {
                RtlCopyMemory(d->gopVa, d->vramVa + off, bytes);
                __dsb(_ARM64_BARRIER_SY);
            }
        }
        InterlockedIncrement(&d->flips);
        return STATUS_SUCCESS;
    }
    if (addr == RUAN_FB_BASE && d->mdpLive) {
        MdpScanPhysical(d, (ULONG)RUAN_FB_BASE, RUAN_FB_PITCH);
        InterlockedIncrement(&d->flips);
        return STATUS_SUCCESS;
    }
    InterlockedIncrement(&d->flipFail);
    return STATUS_SUCCESS;
}

NTSTATUS DispGetScanLine(RUAN_DISP *d, DXGKARG_GETSCANLINE *arg)
{
    LONGLONG since = (LONGLONG)KeQueryInterruptTime() - d->lastVsyncTime;
    ULONG line;
    if (since < 0 || since >= VSYNC_PERIOD_100NS) since %= VSYNC_PERIOD_100NS;
    if (since < 0) since = 0;
    line = (ULONG)(since * PANEL_VTOTAL / VSYNC_PERIOD_100NS);
    arg->InVerticalBlank = line >= d->post.Height;
    arg->ScanLine = line;
    return STATUS_SUCCESS;
}

/* ---------------- System Display (Bugcheck BSOD) ---------------- */
NTSTATUS DispSystemDisplayEnable(RUAN_DISP *d, D3DDDI_VIDEO_PRESENT_TARGET_ID targetId,
                                 PDXGKARG_SYSTEM_DISPLAY_ENABLE_FLAGS flags,
                                 UINT *w, UINT *h, D3DDDIFORMAT *fmt)
{
    UNREFERENCED_PARAMETER(targetId); UNREFERENCED_PARAMETER(flags);
    if (d->mdpLive && d->post.PhysicAddress.LowPart) {
        MdpScanPhysical(d, d->post.PhysicAddress.LowPart, d->post.Pitch);
    }
    *w = d->post.Width;
    *h = d->post.Height;
    *fmt = d->post.ColorFormat;
    return STATUS_SUCCESS;
}

VOID DispSystemDisplayWrite(RUAN_DISP *d, PVOID src, UINT w, UINT h, UINT stride, UINT x, UINT y)
{
    UINT row;
    PUCHAR dst = d->gopVa;
    if (!dst || x >= d->post.Width || y >= d->post.Height) return;
    if (x + w > d->post.Width) w = d->post.Width - x;
    if (y + h > d->post.Height) h = d->post.Height - y;
    for (row = 0; row < h; row++) {
        RtlCopyMemory(dst + (SIZE_T)(y + row) * d->post.Pitch + (SIZE_T)x * 4u,
                      (PUCHAR)src + (SIZE_T)row * stride, (SIZE_T)w * 4u);
    }
    __dsb(_ARM64_BARRIER_SY);
}
