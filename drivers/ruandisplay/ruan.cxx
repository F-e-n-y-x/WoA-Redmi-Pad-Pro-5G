/*
 * ruan.cxx: the ruan-specific parts of ruandisplay (Microsoft KMDOD sample, MS-PL, see LICENSE-MSPL.txt).
 *  - RuanBuildEdid: the DSI panel has no EDID; a synthesized one gives Windows a stable monitor ID (DISPLAY\RUA7435)
 *    and the physical size 163 x 261 mm (DT qcom,mdss-pan-physical-*-dimension 0x65d/0xa2e, 0.1 mm units).
 *  - Brightness: DXGK_BRIGHTNESS_INTERFACE v1. dxgkrnl / monitor.sys call it for the Settings and Quick Settings slider,
 *    WmiMonitorBrightness and the brightness keys. Each SET goes as IOCTL_RUANBL_SET to ruanbacklight
 *    (\\.\RuanBacklight, SY7758 over QUP0 SE1/SE4): one writer on the I2C engine, no I2C code here.
 * Design and the dxgkrnl rules behind it: windows/research/brightness-native.md.
 */
#include "bdd.hxx"

#pragma code_seg("PAGE")

static const BYTE C_RuanEdid[EDID_V1_BLOCK_SIZE] = {
    0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00,     // header
    0x4A, 0xA1,                                         // manufacturer "RUA"
    0x35, 0x74,                                         // product 0x7435 (SM7435) -> DISPLAY\RUA7435
    0x00, 0x00, 0x00, 0x00, 0x01, 0x22,                 // serial 0, week 1, 2024
    0x01, 0x04,                                         // EDID 1.4
    0xA0, 0x10, 0x1A, 0x78, 0x06,                       // digital 8 bpc, 16 x 26 cm, gamma 2.2, sRGB + preferred = native
    0xEE, 0x91, 0xA3, 0x54, 0x4C, 0x99, 0x26, 0x0F, 0x50, 0x54,   // sRGB chromaticity
    0x00, 0x00, 0x00,                                   // no established timings
    0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,     // no standard timings
    0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,
    // DTD 1600x2560 @ 60 Hz: htotal 1660 (DT porches 30/10/20), vtotal 5516 (DT vfp 2784 does not fit 6 bits:
    // vfp 10, sync 2, the rest back porch), 549.39 MHz; image 163 x 261 mm
    0x9B, 0xD6, 0x40, 0x3C, 0x60, 0x00, 0x8C, 0xAB, 0x1E, 0x0A, 0xA2, 0x00, 0xA3, 0x05, 0x01, 0x00, 0x00, 0x1E,
    0x00, 0x00, 0x00, 0xFC, 0x00, 'r', 'u', 'a', 'n', ' ', 'p', 'a', 'n', 'e', 'l', 0x0A, 0x20, 0x20,  // name
    0x00, 0x00, 0x00, 0x10, 0x00, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,                               // dummy
    0x00, 0x00, 0x00, 0x10, 0x00, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,                               // dummy
    0x00,                                               // no extensions
    0x00,                                               // checksum, set below
};

VOID RuanBuildEdid(_Out_writes_bytes_(EDID_V1_BLOCK_SIZE) BYTE* pEdid)
{
    PAGED_CODE();
    BYTE Sum = 0;
    RtlCopyMemory(pEdid, C_RuanEdid, EDID_V1_BLOCK_SIZE);
    for (UINT i = 0; i < EDID_V1_BLOCK_SIZE - 1; ++i)
    {
        Sum = (BYTE)(Sum + pEdid[i]);
    }
    pEdid[EDID_V1_BLOCK_SIZE - 1] = (BYTE)(0x100 - Sum);
}

// ruanbacklight's control interface (research/buttons-backlight.md §2): GET -> {percent, chip level}, SET <- percent 0..100
#define IOCTL_RUANBL_GET 0x80012000
#define IOCTL_RUANBL_SET 0x80012004

// Status value HKLM\SYSTEM\CurrentControlSet\Enum\<instance>\Device Parameters\RuanDisplayStatus, rewritten at start and on
// every SET, e.g. "post=0 fb=B8000000 1600x2560 pitch 6400 fmt 21 child=OTHER; set 40% st=00000000 sets=3"
static PDEVICE_OBJECT g_RuanPdo;
static WCHAR g_RuanStart[96];
static ULONG g_RuanSets;

static VOID RuanStatus(ULONG Percent, NTSTATUS SetStatus)
{
    PAGED_CODE();
    WCHAR Line[160];
    HANDLE Key;
    if (g_RuanPdo == NULL ||
        !NT_SUCCESS(RtlStringCbPrintfW(Line, sizeof(Line), L"%ws; set %lu%% st=%08X sets=%lu", g_RuanStart, Percent,
                                       (ULONG)SetStatus, g_RuanSets)) ||
        !NT_SUCCESS(IoOpenDeviceRegistryKey(g_RuanPdo, PLUGPLAY_REGKEY_DEVICE, KEY_SET_VALUE, &Key)))
    {
        return;
    }
    DECLARE_CONST_UNICODE_STRING(Name, L"RuanDisplayStatus");
    ZwSetValueKey(Key, (PUNICODE_STRING)&Name, 0, REG_SZ, Line, (ULONG)(wcslen(Line) + 1) * sizeof(WCHAR));
    ZwClose(Key);
}

VOID RuanStatusStart(_In_ PDEVICE_OBJECT Pdo, _In_ const DXGK_DISPLAY_INFORMATION* Di, BOOLEAN Post)
{
    PAGED_CODE();
    g_RuanPdo = Pdo;
    RtlStringCbPrintfW(g_RuanStart, sizeof(g_RuanStart), L"post=%u fb=%I64X %ux%u pitch %u fmt %u child=%ws", Post,
                       Di->PhysicAddress.QuadPart, Di->Width, Di->Height, Di->Pitch, (UINT)Di->ColorFormat,
                       Post ? L"INTERNAL" : L"OTHER");
    RuanStatus(0, STATUS_SUCCESS);
}

static UCHAR g_RuanLevel = 100;     // last level set (or read back); what GetBrightness reports
static BOOLEAN g_RuanLevelRead;

// Open \\.\RuanBacklight for each call: no reference is held, so ruanbacklight can stop/restart at any time.
static NTSTATUS RuanBlIoctl(ULONG Code, PVOID In, ULONG InLen, PVOID Out, ULONG OutLen)
{
    PAGED_CODE();
    DECLARE_CONST_UNICODE_STRING(Name, L"\\??\\RuanBacklight");
    PFILE_OBJECT File;
    PDEVICE_OBJECT Dev;
    NTSTATUS Status = IoGetDeviceObjectPointer((PUNICODE_STRING)&Name, FILE_READ_DATA | FILE_WRITE_DATA, &File, &Dev);
    if (!NT_SUCCESS(Status))
    {
        return Status;      // ruanbacklight not installed / not started (yet)
    }
    KEVENT Event;
    IO_STATUS_BLOCK Iosb = {};
    KeInitializeEvent(&Event, NotificationEvent, FALSE);
    PIRP Irp = IoBuildDeviceIoControlRequest(Code, Dev, In, InLen, Out, OutLen, FALSE, &Event, &Iosb);
    if (Irp == NULL)
    {
        Status = STATUS_INSUFFICIENT_RESOURCES;
    }
    else
    {
        Status = IoCallDriver(Dev, Irp);
        if (Status == STATUS_PENDING)
        {
            // ruanbacklight's queue is power-managed: before its D0Entry a request is held, not failed. Bound the wait so
            // dxgkrnl's boot-time SET cannot hang display start; cancel at APC_LEVEL so the threaded IRP cannot be freed under us.
            LARGE_INTEGER Timeout;
            Timeout.QuadPart = -10LL * 1000 * 1000;     // 1 s
            if (KeWaitForSingleObject(&Event, Executive, KernelMode, FALSE, &Timeout) == STATUS_TIMEOUT)
            {
                KIRQL OldIrql;
                KeRaiseIrql(APC_LEVEL, &OldIrql);
                if (!KeReadStateEvent(&Event))
                {
                    IoCancelIrp(Irp);
                }
                KeLowerIrql(OldIrql);
                KeWaitForSingleObject(&Event, Executive, KernelMode, FALSE, NULL);
            }
            Status = Iosb.Status;
        }
    }
    ObDereferenceObject(File);
    return Status;
}

static NTSTATUS RuanGetPossibleBrightness(PVOID Context, ULONG BufferSize, PUCHAR LevelCount, PUCHAR BrightnessLevels)
{
    PAGED_CODE();
    UNREFERENCED_PARAMETER(Context);
    UCHAR Count = (UCHAR)(BufferSize < 101 ? BufferSize : 101);
    for (UCHAR i = 0; i < Count; ++i)
    {
        BrightnessLevels[i] = i;    // 0 % is still lit: ruanbacklight maps 0..100 to chip level 16..1600
    }
    *LevelCount = Count;
    return STATUS_SUCCESS;
}

static NTSTATUS RuanSetBrightness(PVOID Context, UCHAR Brightness)
{
    PAGED_CODE();
    UNREFERENCED_PARAMETER(Context);
    ULONG Percent = Brightness > 100 ? 100 : Brightness;
    NTSTATUS Status = RuanBlIoctl(IOCTL_RUANBL_SET, &Percent, sizeof(Percent), NULL, 0);
    g_RuanSets++;
    RuanStatus(Percent, Status);
    // shortcut: a SET that fails (ruanbacklight not started yet at boot, when Windows restores the saved level) is
    // dropped, not retried; the next slider move applies. Upgrade: retry from a work item once \\.\RuanBacklight exists.
    if (NT_SUCCESS(Status))
    {
        g_RuanLevel = (UCHAR)Percent;
        g_RuanLevelRead = TRUE;
    }
    return Status;
}

static NTSTATUS RuanGetBrightness(PVOID Context, PUCHAR Brightness)
{
    PAGED_CODE();
    UNREFERENCED_PARAMETER(Context);
    if (!g_RuanLevelRead)
    {
        ULONG Out[2] = {};          // percent, chip level
        if (NT_SUCCESS(RuanBlIoctl(IOCTL_RUANBL_GET, NULL, 0, Out, sizeof(Out))))
        {
            g_RuanLevel = (UCHAR)(Out[0] > 100 ? 100 : Out[0]);
            g_RuanLevelRead = TRUE;
        }
    }
    *Brightness = g_RuanLevel;
    return STATUS_SUCCESS;
}

#pragma code_seg()   // interface reference callbacks: any IRQL

static VOID RuanIfNoop(PVOID Context)
{
    UNREFERENCED_PARAMETER(Context);
}

#pragma code_seg("PAGE")

NTSTATUS APIENTRY RuanDdiQueryInterface(_In_ CONST PVOID pDeviceContext, _In_ PQUERY_INTERFACE pQueryInterface)
{
    PAGED_CODE();
    // Only v1: v3 and v2 are asked first and refused, then dxgkrnl falls back to v1 (topaz-woa, verified on 22621).
    if (!RtlEqualMemory(pQueryInterface->InterfaceType, &GUID_DEVINTERFACE_BRIGHTNESS, sizeof(GUID)) ||
        pQueryInterface->Version != DXGK_BRIGHTNESS_INTERFACE_VERSION_1 ||
        pQueryInterface->Size < sizeof(DXGK_BRIGHTNESS_INTERFACE))
    {
        return STATUS_NOT_SUPPORTED;
    }
    PDXGK_BRIGHTNESS_INTERFACE Bi = (PDXGK_BRIGHTNESS_INTERFACE)pQueryInterface->Interface;
    Bi->Size = sizeof(*Bi);
    Bi->Version = DXGK_BRIGHTNESS_INTERFACE_VERSION_1;
    Bi->Context = pDeviceContext;
    Bi->InterfaceReference = RuanIfNoop;
    Bi->InterfaceDereference = RuanIfNoop;
    Bi->GetPossibleBrightness = RuanGetPossibleBrightness;
    Bi->SetBrightness = RuanSetBrightness;
    Bi->GetBrightness = RuanGetBrightness;
    return STATUS_SUCCESS;
}
