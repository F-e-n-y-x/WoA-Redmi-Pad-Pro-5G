/*
 * disp.h - Display, VidPN, VSync, Brightness and MDSS DPU scanout for ruanwddm (Adreno 710).
 * SPDX-License-Identifier: MIT.
 */
#pragma once
#include <ntddk.h>
#include <dispmprt.h>

#define RUAN_FB_BASE       0xB8000000ULL
#define RUAN_FB_W          1600u
#define RUAN_FB_H          2560u
#define RUAN_FB_PITCH      (RUAN_FB_W * 4u)
#define RUAN_FB_BYTES      ((SIZE_T)RUAN_FB_PITCH * RUAN_FB_H)
#define RUAN_FB_HZ         60u

typedef struct {
    PDEVICE_OBJECT pdo;
    DXGKRNL_INTERFACE dx;
    DXGK_DISPLAY_INFORMATION post;
    BOOLEAN isInternal;
    BOOLEAN visible;
    BOOLEAN mdpLive;
    BOOLEAN vsyncOn;
    BOOLEAN stopping;

    volatile UCHAR *mdssVa;
    PHYSICAL_ADDRESS mdssPa;
    ULONG mdssLen;

    PUCHAR gopVa;
    PUCHAR vramVa;
    PHYSICAL_ADDRESS vramPa;
    SIZE_T vramLen;
    ULONG vramGva;

    PHYSICAL_ADDRESS vsyncReportPa;   /* last PrimaryAddress passed to SetVidPnSourceAddress */
    ULONG scanHwPa;                   /* physical PA currently scanned by VIG0 (0xB8000000 or 0xC0000000+) */
    ULONG scanPitch;
    ULONG curWidth, curHeight, curPitch;
    D3DDDIFORMAT curFmt;
    D3DKMDT_VIDPN_PRESENT_PATH_ROTATION curRot;

    PEX_TIMER vsyncTimer;
    KSPIN_LOCK vsyncLock;
    LONGLONG lastVsyncTime;
    LONG flips, flipFail, vsyncTicks;

    UCHAR blLevel;
    BOOLEAN blRead;
    UCHAR edid[128];
} RUAN_DISP;

VOID Say(const char *fmt, ...);

VOID DispInit(RUAN_DISP *d, PDEVICE_OBJECT pdo, const DXGKRNL_INTERFACE *dx,
              PHYSICAL_ADDRESS mdssPa, ULONG mdssLen,
              PUCHAR vramVa, PHYSICAL_ADDRESS vramPa, SIZE_T vramLen, ULONG vramGva);
VOID DispStop(RUAN_DISP *d);
NTSTATUS DispReleaseOwnership(RUAN_DISP *d, D3DDDI_VIDEO_PRESENT_TARGET_ID targetId, DXGK_DISPLAY_INFORMATION *di);

NTSTATUS DispQueryChildRelations(RUAN_DISP *d, PDXGK_CHILD_DESCRIPTOR rel, ULONG size);
NTSTATUS DispQueryChildStatus(RUAN_DISP *d, PDXGK_CHILD_STATUS cs);
NTSTATUS DispQueryDeviceDescriptor(RUAN_DISP *d, ULONG uid, PDXGK_DEVICE_DESCRIPTOR dd);
NTSTATUS DispQueryInterface(RUAN_DISP *d, PQUERY_INTERFACE qi);

NTSTATUS DispIsSupportedVidPn(RUAN_DISP *d, DXGKARG_ISSUPPORTEDVIDPN *arg);
NTSTATUS DispRecommendFunctionalVidPn(RUAN_DISP *d, const DXGKARG_RECOMMENDFUNCTIONALVIDPN *arg);
NTSTATUS DispRecommendVidPnTopology(RUAN_DISP *d, const DXGKARG_RECOMMENDVIDPNTOPOLOGY *arg);
NTSTATUS DispRecommendMonitorModes(RUAN_DISP *d, const DXGKARG_RECOMMENDMONITORMODES *arg);
NTSTATUS DispEnumVidPnCofuncModality(RUAN_DISP *d, const DXGKARG_ENUMVIDPNCOFUNCMODALITY *arg);
NTSTATUS DispSetVidPnSourceVisibility(RUAN_DISP *d, const DXGKARG_SETVIDPNSOURCEVISIBILITY *arg);
NTSTATUS DispCommitVidPn(RUAN_DISP *d, const DXGKARG_COMMITVIDPN *arg);
NTSTATUS DispUpdateActiveVidPnPresentPath(RUAN_DISP *d, const DXGKARG_UPDATEACTIVEVIDPNPRESENTPATH *arg);
NTSTATUS DispQueryVidPnHWCapability(RUAN_DISP *d, DXGKARG_QUERYVIDPNHWCAPABILITY *arg);
NTSTATUS DispSetVidPnSourceAddress(RUAN_DISP *d, const DXGKARG_SETVIDPNSOURCEADDRESS *arg);
NTSTATUS DispGetScanLine(RUAN_DISP *d, DXGKARG_GETSCANLINE *arg);
VOID DispControlVsync(RUAN_DISP *d, BOOLEAN enable);

NTSTATUS DispSystemDisplayEnable(RUAN_DISP *d, D3DDDI_VIDEO_PRESENT_TARGET_ID targetId,
                                 PDXGKARG_SYSTEM_DISPLAY_ENABLE_FLAGS flags,
                                 UINT *w, UINT *h, D3DDDIFORMAT *fmt);
VOID DispSystemDisplayWrite(RUAN_DISP *d, PVOID src, UINT w, UINT h, UINT stride, UINT x, UINT y);
