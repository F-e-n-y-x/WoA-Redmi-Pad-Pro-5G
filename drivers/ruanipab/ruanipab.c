/*
 * ruanipab.c - Clean MIT KMDF bus driver for Snapdragon X62 / IPAB\QCOM0AD7 (windows/research/modem-ipab-if.md).
 * SPDX-License-Identifier: MIT
 *
 * M4a: Enumerates static child PDO "IPAB\QCOM0AD7", exposes IF1 {b38290e5-...}, IF2 {7aa6bb80-...},
 * and handles internal IOCTL 0x00032800 (40 B idle/wake IRP) so qcmbbnetadapter7280 +
 * qcmbbnetadapterfilter7280 + qcipcrouter can bring up the full QBI/MBIM cellular control plane.
 * M4b will replace the TX/RX stubs behind IF2 with the SM7435 IPA v5.2 + GSI v2.11 engine.
 */
#include <ntddk.h>
#include <wdf.h>
#include <initguid.h>

#define IPAB_TAG 'BAPI'
#define IOCTL_IPAB_WAKE_NOTIFY 0x00032800u
#define IPAB_WAKE_CONTEXT_LEN  0x28u
#define IPAB_MAX_PIPES         4u

DEFINE_GUID(GUID_DEVINTERFACE_RUAN_IPAB,
    0x5255414e, 0x4950, 0x4142, 0x80, 0x01, 0x00, 0x00, 0x00, 0x00, 0x0a, 0xd7);
DEFINE_GUID(GUID_IPAB_IF1,
    0xb38290e5, 0x3cd0, 0x4f9d, 0x99, 0x37, 0xf5, 0xfe, 0x2b, 0x44, 0xd4, 0x7a);
DEFINE_GUID(GUID_IPAB_IF2,
    0x7aa6bb80, 0x923e, 0x4a2b, 0xb2, 0xa6, 0x97, 0x2e, 0x83, 0xbc, 0x00, 0x21);

typedef VOID (*PFN_IPAB_REG_CB)(ULONG Event, PVOID Context);
typedef VOID (*PFN_IPAB_DATA_CB)(PVOID EventData);

typedef struct _IPAB_PIPE {
    ULONG           EpId;       /* +0x00: IPAGetPipeId reads first DWORD */
    ULONG           PipeType;   /* 0 = UL TX, 2 = DL RX */
    BOOLEAN         Connected;
    BOOLEAN         InUse;
    WDFWAITLOCK     Lock;
    WDFWORKITEM     WakeWork;
    PFN_IPAB_REG_CB RegCb;
    PVOID           RegCtx;
    PFN_IPAB_DATA_CB DataCb;
} IPAB_PIPE, *PIPAB_PIPE;

typedef struct _IPAB_PDO_CTX {
    WDFDEVICE  Device;
    WDFQUEUE   WakeQueue;
    IPAB_PIPE  Pipes[IPAB_MAX_PIPES];
} IPAB_PDO_CTX, *PIPAB_PDO_CTX;

WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(IPAB_PDO_CTX, IpabGetPdoCtx)

typedef struct _IPAB_WAKE_WORK_CTX {
    PIPAB_PIPE Pipe;
} IPAB_WAKE_WORK_CTX, *PIPAB_WAKE_WORK_CTX;

WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(IPAB_WAKE_WORK_CTX, IpabGetWorkCtx)

#pragma pack(push, 8)
typedef struct _IPAB_INTERFACE_1 {
    INTERFACE Header;   /* Size = 0x48, Version = 1 */
    VOID      (*Trace0)(VOID);
    NTSTATUS  (*GetIdleWakeInfo)(PVOID Ctx, PVOID Unused, PULONG OutVal);
    NTSTATUS  (*SetD3ColdSupport)(PVOID Ctx, PBOOLEAN OutVal);
    NTSTATUS  (*GetD3ColdCapability)(PVOID Ctx, PBOOLEAN OutVal);
    VOID      (*Trace1)(VOID);
} IPAB_INTERFACE_1;

typedef struct _IPAB_INTERFACE_2 {
    INTERFACE Header;   /* Size = 0xb0, Version = 1 */
    NTSTATUS  (*RegisterClient)(ULONG PipeType, PVOID CbFn, PVOID CbCtx, HANDLE *OutHandle);   /* +0x20 */
    NTSTATUS  (*SetupConnection)(HANDLE Handle, PUCHAR Cfg130);                                /* +0x28 */
    NTSTATUS  (*Connect)(HANDLE Handle);                                                       /* +0x30 */
    NTSTATUS  (*AllocateMemoryBuffer)(HANDLE Handle, ULONG Len, ULONG Count, PVOID *OutVa, PVOID *OutHMem); /* +0x38 */
    NTSTATUS  (*DeallocateMemoryBuffer)(HANDLE Handle, PVOID HMem);                            /* +0x40 */
    NTSTATUS  (*ModifyEndPointSettings)(HANDLE Handle, PVOID Settings);                        /* +0x48 */
    NTSTATUS  (*GetPipeId)(HANDLE Handle, PULONG OutEpId);                                     /* +0x50 */
    NTSTATUS  (*Disconnect)(HANDLE Handle);                                                    /* +0x58 */
    NTSTATUS  (*TransferData)(HANDLE Handle, PVOID Buf, USHORT Len, ULONG Dir, PVOID UserCtx); /* +0x60 */
    NTSTATUS  (*Reserved68)(HANDLE Handle, PVOID Arg);                                         /* +0x68 */
    NTSTATUS  (*GetBamIpaPhysAddr)(PVOID Arg1, PVOID Arg2);                                    /* +0x70 */
    NTSTATUS  (*GetSupportedTransferModes)(PULONG OutModes);                                   /* +0x78 */
    NTSTATUS  (*UpdateXferRsrcIdx)(HANDLE Handle, ULONG Idx);                                  /* +0x80 */
    NTSTATUS  (*GetDoorBellAddress)(HANDLE Handle, PVOID OutAddr);                             /* +0x88 */
    BOOLEAN   (*TryAcquirePipeLock)(HANDLE Handle);                                            /* +0x90 */
    NTSTATUS  (*ReleasePipeLock)(HANDLE Handle);                                               /* +0x98 */
    NTSTATUS  (*QueueWakeWorkItem)(HANDLE Handle);                                             /* +0xa0 */
    BOOLEAN   (*IsPipeStarted)(HANDLE Handle);                                                 /* +0xa8 */
} IPAB_INTERFACE_2;
#pragma pack(pop)

C_ASSERT(sizeof(IPAB_INTERFACE_1) == 0x48);
C_ASSERT(sizeof(IPAB_INTERFACE_2) == 0xb0);

static PIPAB_PDO_CTX gPdoCtx = NULL;

static VOID IpabIfRef(PVOID Ctx) { UNREFERENCED_PARAMETER(Ctx); }
static VOID IpabIfDeref(PVOID Ctx) { UNREFERENCED_PARAMETER(Ctx); }

static VOID IpabIf1Trace(VOID) {}
static NTSTATUS IpabIf1GetIdleWakeInfo(PVOID Ctx, PVOID Unused, PULONG OutVal)
{
    UNREFERENCED_PARAMETER(Ctx);
    UNREFERENCED_PARAMETER(Unused);
    if (OutVal) *OutVal = 6;
    return STATUS_SUCCESS;
}
static NTSTATUS IpabIf1BoolTrue(PVOID Ctx, PBOOLEAN OutVal)
{
    UNREFERENCED_PARAMETER(Ctx);
    if (OutVal) *OutVal = TRUE;
    return STATUS_SUCCESS;
}

static VOID IpabWakeWorkItem(WDFWORKITEM WorkItem)
{
    PIPAB_WAKE_WORK_CTX wc = IpabGetWorkCtx(WorkItem);
    if (wc && wc->Pipe && wc->Pipe->RegCb) {
        wc->Pipe->RegCb(1, wc->Pipe->RegCtx);
    }
}

static NTSTATUS IpabRegisterClient(ULONG PipeType, PVOID CbFn, PVOID CbCtx, HANDLE *OutHandle)
{
    PIPAB_PDO_CTX ctx = gPdoCtx;
    if (!ctx || !OutHandle) return STATUS_INVALID_PARAMETER;
    for (ULONG i = 0; i < IPAB_MAX_PIPES; i++) {
        PIPAB_PIPE p = &ctx->Pipes[i];
        if (!p->InUse) {
            p->InUse = TRUE;
            p->PipeType = PipeType;
            p->EpId = (PipeType == 0) ? 2u : 18u;   /* 1.0.0.12: v5.2 AP endpoints UL 2 / DL 18 (ipam.ko + ipa_data-v5.2.c; research/ipa-config-1751.md). DL 2 tripped ipa_sio.c:1751 */
            p->Connected = FALSE;
            p->RegCb = (PFN_IPAB_REG_CB)CbFn;
            p->RegCtx = CbCtx;
            p->DataCb = NULL;
            *OutHandle = (HANDLE)p;
            return STATUS_SUCCESS;
        }
    }
    return STATUS_INSUFFICIENT_RESOURCES;
}

static NTSTATUS IpabSetupConnection(HANDLE Handle, PUCHAR Cfg130)
{
    PIPAB_PIPE p = (PIPAB_PIPE)Handle;
    if (!p || !Cfg130) return STATUS_INVALID_PARAMETER;
    USHORT ep = *(USHORT UNALIGNED *)(Cfg130 + 0x118);
    if (ep != 0) p->EpId = (ULONG)ep;
    p->DataCb = *(PVOID UNALIGNED *)(Cfg130 + 0x120);
    return STATUS_SUCCESS;
}

static NTSTATUS IpabConnect(HANDLE Handle)
{
    PIPAB_PIPE p = (PIPAB_PIPE)Handle;
    if (!p) return STATUS_INVALID_PARAMETER;
    p->Connected = TRUE;
    return STATUS_SUCCESS;
}

static NTSTATUS IpabDisconnect(HANDLE Handle)
{
    PIPAB_PIPE p = (PIPAB_PIPE)Handle;
    if (!p) return STATUS_INVALID_PARAMETER;
    p->Connected = FALSE;
    return STATUS_SUCCESS;
}

static NTSTATUS IpabAllocMem(HANDLE Handle, ULONG Len, ULONG Count, PVOID *OutVa, PVOID *OutHMem)
{
    UNREFERENCED_PARAMETER(Handle);
    SIZE_T bytes;
    PVOID buf;
    if (!Len || !OutVa || !OutHMem) return STATUS_INVALID_PARAMETER;
    bytes = (SIZE_T)Len * (SIZE_T)(Count ? Count : 1u);
    buf = ExAllocatePool2(POOL_FLAG_NON_PAGED, bytes, IPAB_TAG);
    if (!buf) return STATUS_INSUFFICIENT_RESOURCES;
    *OutVa = buf;
    *OutHMem = buf;
    return STATUS_SUCCESS;
}

static NTSTATUS IpabFreeMem(HANDLE Handle, PVOID HMem)
{
    UNREFERENCED_PARAMETER(Handle);
    if (HMem) ExFreePoolWithTag(HMem, IPAB_TAG);
    return STATUS_SUCCESS;
}

/* Diag at PASSIVE only: Services\ruanipab\Parameters (SYSTEM hive, survives fast resets). */
static VOID IpabParamU32(PCWSTR Name, ULONG Val)
{
    UNICODE_STRING path, n; OBJECT_ATTRIBUTES oa; HANDLE h;
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) return;
    RtlInitUnicodeString(&path, L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Services\\ruanipab\\Parameters");
    InitializeObjectAttributes(&oa, &path, OBJ_KERNEL_HANDLE | OBJ_CASE_INSENSITIVE, NULL, NULL);
    if (!NT_SUCCESS(ZwOpenKey(&h, KEY_SET_VALUE, &oa))) return;
    RtlInitUnicodeString(&n, Name);
    ZwSetValueKey(h, &n, 0, REG_DWORD, &Val, sizeof Val);
    ZwClose(h);
}
static LONG gPipeIdCalls;

static NTSTATUS IpabGetPipeId(HANDLE Handle, PULONG OutEpId)
{
    PIPAB_PIPE p = (PIPAB_PIPE)Handle;
    if (!p || !OutEpId) return STATUS_INVALID_PARAMETER;
    *OutEpId = p->EpId;
    IpabParamU32(L"PipeIdCalls", (ULONG)InterlockedIncrement(&gPipeIdCalls));
    IpabParamU32(p->PipeType == 0 ? L"PipeIdLast0" : L"PipeIdLast1", (p->PipeType << 16) | p->EpId);
    return STATUS_SUCCESS;
}

static NTSTATUS IpabTransferData(HANDLE Handle, PVOID Buf, USHORT Len, ULONG Dir, PVOID UserCtx)
{
    PIPAB_PIPE p = (PIPAB_PIPE)Handle;
    UNREFERENCED_PARAMETER(Buf);
    UNREFERENCED_PARAMETER(Len);
    UNREFERENCED_PARAMETER(Dir);
    UNREFERENCED_PARAMETER(UserCtx);
    if (!p) return STATUS_INVALID_PARAMETER;
    /* M4a stub: complete UL TX synchronously; park posted DL RX buffers as pending to avoid re-post storms. */
    return (p->PipeType == 0) ? STATUS_SUCCESS : STATUS_PENDING;
}

static NTSTATUS IpabStub1(HANDLE Handle, PVOID Arg)
{
    UNREFERENCED_PARAMETER(Handle);
    UNREFERENCED_PARAMETER(Arg);
    return STATUS_SUCCESS;
}

static NTSTATUS IpabStubUlong(HANDLE Handle, ULONG Arg)
{
    UNREFERENCED_PARAMETER(Handle);
    UNREFERENCED_PARAMETER(Arg);
    return STATUS_SUCCESS;
}

static NTSTATUS IpabGetSupportedModes(PULONG OutModes)
{
    if (OutModes) *OutModes = 1u;
    return STATUS_SUCCESS;
}

static BOOLEAN IpabTryAcquirePipeLock(HANDLE Handle)
{
    PIPAB_PIPE p = (PIPAB_PIPE)Handle;
    if (!p || !p->Lock) return FALSE;
    WdfWaitLockAcquire(p->Lock, NULL);
    return TRUE;
}

static NTSTATUS IpabReleasePipeLock(HANDLE Handle)
{
    PIPAB_PIPE p = (PIPAB_PIPE)Handle;
    if (!p || !p->Lock) return STATUS_INVALID_PARAMETER;
    WdfWaitLockRelease(p->Lock);
    return STATUS_SUCCESS;
}

static NTSTATUS IpabQueueWakeWork(HANDLE Handle)
{
    PIPAB_PIPE p = (PIPAB_PIPE)Handle;
    if (!p || !p->WakeWork) return STATUS_INVALID_PARAMETER;
    WdfWorkItemEnqueue(p->WakeWork);
    return STATUS_SUCCESS;
}

static BOOLEAN IpabIsPipeStarted(HANDLE Handle)
{
    PIPAB_PIPE p = (PIPAB_PIPE)Handle;
    return p ? p->Connected : FALSE;
}

static VOID IpabPdoInternalIoctl(WDFQUEUE Queue, WDFREQUEST Request, size_t OutLen, size_t InLen, ULONG Code)
{
    PIPAB_PDO_CTX ctx = IpabGetPdoCtx(WdfIoQueueGetDevice(Queue));
    PVOID buf = NULL;
    NTSTATUS s;
    UNREFERENCED_PARAMETER(OutLen);
    UNREFERENCED_PARAMETER(InLen);

    if (Code != IOCTL_IPAB_WAKE_NOTIFY) {
        WdfRequestComplete(Request, STATUS_INVALID_DEVICE_REQUEST);
        return;
    }

    s = WdfRequestRetrieveInputBuffer(Request, IPAB_WAKE_CONTEXT_LEN, &buf, NULL);
    if (!NT_SUCCESS(s)) {
        WdfRequestComplete(Request, STATUS_NO_SUCH_DEVICE);
        return;
    }

    s = WdfRequestForwardToIoQueue(Request, ctx->WakeQueue);
    if (!NT_SUCCESS(s)) {
        WdfRequestComplete(Request, s);
    }
}

static NTSTATUS IpabAddChildPdo(WDFDEVICE Fdo)
{
    PWDFDEVICE_INIT pi;
    WDF_OBJECT_ATTRIBUTES attr;
    WDF_DEVICE_PNP_CAPABILITIES caps;
    WDF_IO_QUEUE_CONFIG qcfg;
    WDF_QUERY_INTERFACE_CONFIG qic;
    WDFDEVICE child;
    PIPAB_PDO_CTX ctx;
    IPAB_INTERFACE_1 if1;
    IPAB_INTERFACE_2 if2;
    NTSTATUS s;
    DECLARE_CONST_UNICODE_STRING(devId, L"IPAB\\QCOM0AD7");
    DECLARE_CONST_UNICODE_STRING(instId, L"0");
    DECLARE_CONST_UNICODE_STRING(text, L"Snapdragon X62 IPAB Child");

    pi = WdfPdoInitAllocate(Fdo);
    if (!pi) return STATUS_INSUFFICIENT_RESOURCES;

    s = WdfPdoInitAssignDeviceID(pi, &devId);
    if (NT_SUCCESS(s)) s = WdfPdoInitAddHardwareID(pi, &devId);
    if (NT_SUCCESS(s)) s = WdfPdoInitAssignInstanceID(pi, &instId);
    if (NT_SUCCESS(s)) s = WdfPdoInitAddDeviceText(pi, &text, &text, 0x0409);
    if (!NT_SUCCESS(s)) {
        WdfDeviceInitFree(pi);
        return s;
    }
    WdfPdoInitSetDefaultLocale(pi, 0x0409);

    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attr, IPAB_PDO_CTX);
    s = WdfDeviceCreate(&pi, &attr, &child);
    if (!NT_SUCCESS(s)) {
        WdfDeviceInitFree(pi);
        return s;
    }

    ctx = IpabGetPdoCtx(child);
    RtlZeroMemory(ctx, sizeof(*ctx));
    ctx->Device = child;
    gPdoCtx = ctx;

    for (ULONG i = 0; i < IPAB_MAX_PIPES; i++) {
        WDF_OBJECT_ATTRIBUTES la, wa;
        WDF_WORKITEM_CONFIG wcfg;
        WDF_OBJECT_ATTRIBUTES_INIT(&la);
        la.ParentObject = child;
        s = WdfWaitLockCreate(&la, &ctx->Pipes[i].Lock);
        if (!NT_SUCCESS(s)) return s;

        WDF_WORKITEM_CONFIG_INIT(&wcfg, IpabWakeWorkItem);
        WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&wa, IPAB_WAKE_WORK_CTX);
        wa.ParentObject = child;
        s = WdfWorkItemCreate(&wcfg, &wa, &ctx->Pipes[i].WakeWork);
        if (!NT_SUCCESS(s)) return s;
        IpabGetWorkCtx(ctx->Pipes[i].WakeWork)->Pipe = &ctx->Pipes[i];
    }

    WDF_IO_QUEUE_CONFIG_INIT_DEFAULT_QUEUE(&qcfg, WdfIoQueueDispatchParallel);
    qcfg.EvtIoInternalDeviceControl = IpabPdoInternalIoctl;
    s = WdfIoQueueCreate(child, &qcfg, WDF_NO_OBJECT_ATTRIBUTES, NULL);
    if (!NT_SUCCESS(s)) return s;

    WDF_IO_QUEUE_CONFIG_INIT(&qcfg, WdfIoQueueDispatchManual);
    s = WdfIoQueueCreate(child, &qcfg, WDF_NO_OBJECT_ATTRIBUTES, &ctx->WakeQueue);
    if (!NT_SUCCESS(s)) return s;

    RtlZeroMemory(&if1, sizeof(if1));
    if1.Header.Size = sizeof(if1);
    if1.Header.Version = 1;
    if1.Header.Context = ctx;
    if1.Header.InterfaceReference = IpabIfRef;
    if1.Header.InterfaceDereference = IpabIfDeref;
    if1.Trace0 = IpabIf1Trace;
    if1.GetIdleWakeInfo = IpabIf1GetIdleWakeInfo;
    if1.SetD3ColdSupport = IpabIf1BoolTrue;
    if1.GetD3ColdCapability = IpabIf1BoolTrue;
    if1.Trace1 = IpabIf1Trace;
    WDF_QUERY_INTERFACE_CONFIG_INIT(&qic, &if1.Header, &GUID_IPAB_IF1, NULL);
    s = WdfDeviceAddQueryInterface(child, &qic);
    if (!NT_SUCCESS(s)) return s;

    RtlZeroMemory(&if2, sizeof(if2));
    if2.Header.Size = sizeof(if2);
    if2.Header.Version = 1;
    if2.Header.Context = ctx;
    if2.Header.InterfaceReference = IpabIfRef;
    if2.Header.InterfaceDereference = IpabIfDeref;
    if2.RegisterClient = IpabRegisterClient;
    if2.SetupConnection = IpabSetupConnection;
    if2.Connect = IpabConnect;
    if2.AllocateMemoryBuffer = IpabAllocMem;
    if2.DeallocateMemoryBuffer = IpabFreeMem;
    if2.ModifyEndPointSettings = IpabStub1;
    if2.GetPipeId = IpabGetPipeId;
    if2.Disconnect = IpabDisconnect;
    if2.TransferData = IpabTransferData;
    if2.Reserved68 = IpabStub1;
    if2.GetBamIpaPhysAddr = IpabStub1;
    if2.GetSupportedTransferModes = IpabGetSupportedModes;
    if2.UpdateXferRsrcIdx = IpabStubUlong;
    if2.GetDoorBellAddress = IpabStub1;
    if2.TryAcquirePipeLock = IpabTryAcquirePipeLock;
    if2.ReleasePipeLock = IpabReleasePipeLock;
    if2.QueueWakeWorkItem = IpabQueueWakeWork;
    if2.IsPipeStarted = IpabIsPipeStarted;
    WDF_QUERY_INTERFACE_CONFIG_INIT(&qic, &if2.Header, &GUID_IPAB_IF2, NULL);
    s = WdfDeviceAddQueryInterface(child, &qic);
    if (!NT_SUCCESS(s)) return s;

    WDF_DEVICE_PNP_CAPABILITIES_INIT(&caps);
    caps.Address = 0;
    caps.UINumber = 0;
    caps.Removable = WdfFalse;
    caps.SurpriseRemovalOK = WdfFalse;
    WdfDeviceSetPnpCapabilities(child, &caps);

    return WdfFdoAddStaticChild(Fdo, child);
}

static BOOLEAN gMpssBooted = FALSE;

static VOID IpabSmcCall(UINT64 *x0, UINT64 *x1, UINT64 a, UINT64 session, UINT64 *outSess)
{
    register UINT64 r0 __asm__("x0") = *x0;
    register UINT64 r1 __asm__("x1") = *x1;
    register UINT64 r2 __asm__("x2") = a;
    register UINT64 r3 __asm__("x3") = 0;
    register UINT64 r4 __asm__("x4") = 0;
    register UINT64 r5 __asm__("x5") = 0;
    register UINT64 r6 __asm__("x6") = session;
    __asm__ volatile("smc #0"
                     : "+r"(r0), "+r"(r1), "+r"(r2), "+r"(r3), "+r"(r4), "+r"(r5), "+r"(r6)
                     :
                     : "x7", "x8", "x9", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "memory");
    *x0 = r0;
    *x1 = r1;
    *outSess = r6;
}

/* 1.0.0.7: hyp-assign the rmtfs shared buffer (ACPI RFS0 RMTB) to {HLOS RW, MSS_MSA RW} before MPSS boots.
 * Mirrors ruan Android msm_sharedmem.ko setup_shared_ram_perms (client-id 1): hyp_assign_phys(addr, size,
 * {VMID_HLOS 3}, {3, VMID_MSS_MSA 15}, {RW 6, RW 6}). Without it MPSS dies in modem_ac.c:281 "Could not protect
 * the region specified: 9f000000-9f800000". SMC layout = Linux qcom_scm_assign_mem + qcom_scm-smc.c (7 args:
 * x2..x4 = args 0..2, x5 = phys of u64[7] holding args 3..9). */
#define IPAB_RMTFS_PA    0x9F000000ULL
#define IPAB_RMTFS_SIZE  0x00800000ULL
static UINT64 gRmtfsX0 = 0xFFFFFFFFULL, gRmtfsX1 = 0;

static VOID IpabSmc6(UINT64 *x0, UINT64 *x1, UINT64 a2, UINT64 a3, UINT64 a4, UINT64 a5, UINT64 *x6)
{
    register UINT64 r0 __asm__("x0") = *x0;
    register UINT64 r1 __asm__("x1") = *x1;
    register UINT64 r2 __asm__("x2") = a2;
    register UINT64 r3 __asm__("x3") = a3;
    register UINT64 r4 __asm__("x4") = a4;
    register UINT64 r5 __asm__("x5") = a5;
    register UINT64 r6 __asm__("x6") = *x6;
    register UINT64 r7 __asm__("x7") = 0;   /* SMCCC client id; Linux passes args[7] = 0 */
    __asm__ volatile("smc #0"
                     : "+r"(r0), "+r"(r1), "+r"(r2), "+r"(r3), "+r"(r4), "+r"(r5), "+r"(r6), "+r"(r7)
                     :
                     : "x8", "x9", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "memory");
    *x0 = r0;
    *x1 = r1;
    *x6 = r6;
}

/* 1.0.0.9: AOSS QMP "load_state modem on" right before PAS, as Linux qcom_q6v5_pas does (qcom_q6v5_prepare). UEFI sent it ~20 s
 * earlier; Windows power drivers may have reset AOP state since. Port of uefi-mpss RuanTest QcomQmp.c (same descriptor layout):
 * msg RAM 0x0C300000 (0x400), kick = IPCC SEND 0x0ED1800C <- (AOP client 0 << 16 | GLINK_QMP signal 0). */
#define IPAB_AOSS_QMP   0x0C300000ULL
#define IPAB_IPCC_PAGE  0x0ED18000ULL
#define IPAB_QMP_UP     0x0000ffffu
static ULONG gQmpRc = 0xFFFFFFFFu;

static BOOLEAN IpabQmpWait(volatile ULONG *w, ULONG want)
{
    for (ULONG ms = 0; ms < 1000; ms++) {
        if (*w == want) return TRUE;
        LARGE_INTEGER d; d.QuadPart = -10000LL; KeDelayExecutionThread(KernelMode, FALSE, &d);
    }
    return *w == want;
}

static VOID IpabQmpModemOn(VOID)
{
    PHYSICAL_ADDRESS pa;
    pa.QuadPart = (LONGLONG)IPAB_AOSS_QMP;
    volatile ULONG *r = (volatile ULONG *)MmMapIoSpace(pa, 0x400, MmNonCached);
    pa.QuadPart = (LONGLONG)IPAB_IPCC_PAGE;
    volatile ULONG *ipcc = (volatile ULONG *)MmMapIoSpace(pa, 0x1000, MmNonCached);
    if (r == NULL || ipcc == NULL) { gQmpRc = 0x10; goto out; }
#define KICK() do { KeMemoryBarrier(); ipcc[0xC / 4] = 0; KeMemoryBarrier(); } while (0)
    if (r[0] != 0x4d41494cu || r[1] != 1u) { gQmpRc = 1; goto out; }
    ULONG box = r[14], size = r[13];
    if ((box & 3) || size < 0x64 + 4 || box < 0x3c || box > 0x400 || size > 0x400 - box) { gQmpRc = 2; goto out; }
    if (!(r[9] == IPAB_QMP_UP && r[10] == IPAB_QMP_UP && r[11] == IPAB_QMP_UP && r[5] == IPAB_QMP_UP && r[12] == IPAB_QMP_UP)) {
        r[4] = r[3]; r[9] = IPAB_QMP_UP; KICK();
        if (!IpabQmpWait(&r[10], IPAB_QMP_UP)) { gQmpRc = 3; goto out; }
        r[11] = IPAB_QMP_UP; KICK();
        if (!IpabQmpWait(&r[5], IPAB_QMP_UP)) { gQmpRc = 4; goto out; }
        r[6] = IPAB_QMP_UP; KICK();
        if (!IpabQmpWait(&r[12], IPAB_QMP_UP)) { gQmpRc = 5; goto out; }
    }
    if (!IpabQmpWait(&r[box / 4], 0)) { gQmpRc = 6; goto out; }        /* mailbox busy (another user) */
    {
        static const char msg[] = "{class: image, res: load_state, name: modem, val: on}";
        ULONG words[0x64 / 4];
        RtlZeroMemory(words, sizeof(words));
        RtlCopyMemory(words, msg, sizeof(msg) - 1);
        for (ULONG i = 0; i < 0x64 / 4; i++) r[box / 4 + 1 + i] = words[i];
        KeMemoryBarrier();
        r[box / 4] = 0x64;
        KICK();
        if (IpabQmpWait(&r[box / 4], 0)) gQmpRc = 0;                   /* AOP consumed it */
        else { r[box / 4] = 0; gQmpRc = 7; }                           /* not taken: abandon */
    }
#undef KICK
out:
    if (r) MmUnmapIoSpace((PVOID)r, 0x400);
    if (ipcc) MmUnmapIoSpace((PVOID)ipcc, 0x1000);
}

static VOID IpabAssignRmtfs(VOID)
{
    PHYSICAL_ADDRESS lo, hi, bnd;
    lo.QuadPart = 0; hi.QuadPart = 0xFFFFFFFFLL; bnd.QuadPart = 0;
    UCHAR *buf = (UCHAR *)MmAllocateContiguousMemorySpecifyCache(PAGE_SIZE, lo, hi, bnd, MmNonCached);
    if (buf == NULL) { gRmtfsX0 = 0xFFFFFFFEULL; return; }
    RtlZeroMemory(buf, PAGE_SIZE);
    UINT64 pa = (UINT64)MmGetPhysicalAddress(buf).QuadPart;

    ULONG *src = (ULONG *)(buf + 0x000);          /* source VMIDs: HLOS */
    UINT64 *map = (UINT64 *)(buf + 0x040);        /* struct qcom_scm_mem_map_info */
    UCHAR *dst = buf + 0x080;                     /* 2 x struct qcom_scm_current_perm_info (24 B) */
    UINT64 *ext = (UINT64 *)(buf + 0x100);        /* SMC args 3..9 */
    src[0] = 3;
    map[0] = IPAB_RMTFS_PA; map[1] = IPAB_RMTFS_SIZE;
    ((ULONG *)(dst + 0))[0] = 3;  ((ULONG *)(dst + 0))[1] = 6;
    ((ULONG *)(dst + 24))[0] = 15; ((ULONG *)(dst + 24))[1] = 6;
    ext[0] = 4;                 /* args[3] = src_sz */
    ext[1] = pa + 0x080;        /* args[4] = dest */
    ext[2] = 48;                /* args[5] = dest_sz */
    ext[3] = 0;                 /* args[6] */
    KeMemoryBarrier();

    UINT64 x0 = 0, x1 = 0, x6 = 0;
    for (ULONG busy = 0; busy < 20; busy++) {
        x0 = 0x42000C16ULL;     /* SMC64 STD SIP, QCOM_SCM_SVC_MP 0x0c / QCOM_SCM_MP_ASSIGN 0x16 */
        x1 = 0x1117ULL;         /* QCOM_SCM_ARGS(7, RO, VAL, RO, VAL, RO, VAL, VAL) */
        x6 = 0;
        IpabSmc6(&x0, &x1, pa + 0x040, 16, pa + 0x000, pa + 0x100, &x6);
        for (ULONG r = 0; r < 20000 && (INT64)x0 == 1LL; r++) {   /* resume: a0 = 1, same x1..x5, a6 carried */
            x0 = 1ULL; x1 = 0x1117ULL;
            IpabSmc6(&x0, &x1, pa + 0x040, 16, pa + 0x000, pa + 0x100, &x6);
        }
        if ((INT64)x0 != -12LL) break;                            /* QCOM_SCM_V2_EBUSY */
        LARGE_INTEGER d; d.QuadPart = -300000LL; KeDelayExecutionThread(KernelMode, FALSE, &d);
    }
    gRmtfsX0 = x0; gRmtfsX1 = x1;
    MmFreeContiguousMemorySpecifyCache(buf, PAGE_SIZE, MmNonCached);
}

#define IPAB_SMEM_PHYS  0x80900000ULL
#define IPAB_SMEM_SIZE  0x00200000UL
#define IPAB_TOC_MAGIC  0x434f5424u   /* "$TOC" */
#define IPAB_PRT_MAGIC  0x54525024u   /* "$PRT" */
#define IPAB_SMP_MAGIC  0x504d5324u   /* "$SMP" */

static VOID IpabRegU32(WDFKEY Key, PCWSTR Name, ULONG Val)
{
    UNICODE_STRING u;
    RtlInitUnicodeString(&u, Name);
    WdfRegistryAssignULong(Key, &u, Val);
}

static BOOLEAN IpabSmemFindPart(const volatile UCHAR *Smem, UINT16 H0, UINT16 H1, ULONG *OutOff, ULONG *OutSz, ULONG *OutCl)
{
    ULONG toc = IPAB_SMEM_SIZE - 0x1000u;
    if (*(const volatile ULONG *)(Smem + toc) != IPAB_TOC_MAGIC) return FALSE;
    if (*(const volatile ULONG *)(Smem + toc + 4) != 1u) return FALSE;
    ULONG cnt = *(const volatile ULONG *)(Smem + toc + 8);
    if (cnt > (0x1000u - 32u) / 48u) return FALSE;
    for (ULONG i = 0; i < cnt; i++) {
        ULONG e = toc + 32u + i * 48u;
        ULONG off = *(const volatile ULONG *)(Smem + e);
        ULONG sz  = *(const volatile ULONG *)(Smem + e + 4);
        ULONG h   = *(const volatile ULONG *)(Smem + e + 12);
        ULONG cl  = *(const volatile ULONG *)(Smem + e + 16);
        UINT16 a = (UINT16)(h & 0xffffu), b = (UINT16)(h >> 16);
        if (!off || !sz) continue;
        if (!((a == H0 && b == H1) || (a == H1 && b == H0))) continue;
        if (off + sz > toc || sz < 64u || (off & 7u)) return FALSE;
        if (*(const volatile ULONG *)(Smem + off) != IPAB_PRT_MAGIC) return FALSE;
        *OutOff = off;
        *OutSz  = sz;
        *OutCl  = cl ? cl : 8u;
        return TRUE;
    }
    return FALSE;
}

static BOOLEAN IpabSmemFindItem(const volatile UCHAR *Smem, ULONG POff, ULONG PSz, ULONG Cl, UINT16 Item, ULONG *OutOff, ULONG *OutSz)
{
    ULONG end = *(const volatile ULONG *)(Smem + POff + 12);
    ULONG at = 32u;
    while (at + 16u <= end && end <= PSz) {
        ULONG w0   = *(const volatile ULONG *)(Smem + POff + at);
        ULONG sz   = *(const volatile ULONG *)(Smem + POff + at + 4);
        ULONG pads = *(const volatile ULONG *)(Smem + POff + at + 8);
        ULONG ph   = pads >> 16;
        if ((w0 & 0xffffu) != 0xa5a5u) break;
        if (at + 16u + ph + sz > end) break;
        if ((w0 >> 16) == Item) {
            *OutOff = POff + at + 16u + ph;
            *OutSz  = sz - (pads & 0xffffu);
            return TRUE;
        }
        at += 16u + ph + sz;
    }
    ULONG hdr = (16u + Cl - 1u) & ~(Cl - 1u);
    ULONG last = *(const volatile ULONG *)(Smem + POff + 16);
    if (PSz >= hdr) {
        ULONG e = PSz - hdr;
        while (e > last && e >= hdr) {
            ULONG w0   = *(const volatile ULONG *)(Smem + POff + e);
            ULONG bytes = *(const volatile ULONG *)(Smem + POff + e + 4);
            ULONG pads = *(const volatile ULONG *)(Smem + POff + e + 8);
            if ((w0 & 0xffffu) != 0xa5a5u || bytes > e) break;
            if ((w0 >> 16) == Item) {
                *OutOff = POff + e - bytes;
                *OutSz  = bytes - (pads & 0xffffu);
                return TRUE;
            }
            if (e < bytes + hdr) break;
            e -= bytes + hdr;
        }
    }
    return FALSE;
}

static ULONG IpabReadSmp2pEntry(const volatile UCHAR *Smem, ULONG POff, ULONG PSz, ULONG Cl, UINT16 Item, const CHAR *Key, ULONG *OutFound, ULONG *OutHdr3)
{
    ULONG off = 0, sz = 0;
    *OutFound = 0;
    *OutHdr3 = 0;
    if (!IpabSmemFindItem(Smem, POff, PSz, Cl, Item, &off, &sz) || sz < 20u) return 0;
    const volatile ULONG *it = (const volatile ULONG *)(Smem + off);
    if (it[0] != IPAB_SMP_MAGIC) return 0;
    *OutFound = 1;
    *OutHdr3 = it[3];
    ULONG entries = it[3] >> 16;
    for (ULONG i = 0; i < entries && 20u + 20u * (i + 1u) <= sz; i++) {
        const volatile ULONG *e = it + 5u + 5u * i;
        CHAR name[17];
        for (ULONG b = 0; b < 16u; b++) {
            name[b] = (CHAR)(e[b / 4u] >> (8u * (b % 4u)));
        }
        name[16] = 0;
        if (RtlEqualMemory(name, Key, strlen(Key) + 1)) {
            return e[4];
        }
    }
    return 0;
}

/* 1.0.0.10: answer the modem's IPA power query before it boots. ruan DT smp2p-modem has an "ipa" entry each way; Linux
 * ipa_smp2p.c: "The modem will poll the valid bit until it is set". With no IPA driver on Windows nobody ever set it.
 * Add outbound entry "ipa" = 0x1 (bit 0 valid, bit 1 enabled = 0: IPA power off, true on Windows) to SMEM 428
 * (struct smp2p_smem_item: magic, ver/features, local/remote pid, u16 total @+12, u16 valid @+16-4, flags; 20 B entries @+20),
 * then kick MPSS SMP2P over IPCC ((client 2 << 16) | signal 2). */
static ULONG gIpaSmp2pRc = 0xFFFFFFFFu;
static ULONG gIpaVoteRc = 0xFFFFFFFFu;
static ULONG gIpaHwInitRc = 0xFFFFFFFFu;
static ULONG gIpaSmem497Rc = 0xFFFFFFFFu;
static ULONG gIpaGsiStatus = 0;
static ULONG gIpaFlavor0 = 0;
static ULONG gIpaSharedMem = 0;

/* Re-vote IP0/CN0/SH0/MC0 on RSC_DRV2 TCS 2 so AOP/ExitBootServices doesn't drop IPA clocks, then probe GSI_STATUS. */
static VOID IpabVoteIpaClocks(VOID)
{
    static const ULONG addrs[4] = { 0x50038u, 0x50030u, 0x50004u, 0x50000u }; /* IP0, CN0, SH0, MC0 */
    static const ULONG vals[4]  = { 0x60003FFFu, 0x60000224u, 0x60000476u, 0x60000DACu };
    PHYSICAL_ADDRESS pa;
    pa.QuadPart = 0x17A20000LL;
    volatile ULONG *rsc = (volatile ULONG *)MmMapIoSpace(pa, 0x2000, MmNonCached);
    if (!rsc) { gIpaVoteRc = 1u; return; }

    ULONG drvId = rsc[0];
    BOOLEAN v3 = (((drvId >> 16) & 0xFFu) >= 3u);
    ULONG cmdStride  = v3 ? 24u : 20u;
    ULONG irqStatus  = 0x04u;
    ULONG irqClear   = 0x08u;
    ULONG waitCmpl   = v3 ? 0x20u : 0x10u;
    ULONG control    = v3 ? 0x24u : 0x14u;
    ULONG status     = v3 ? 0x28u : 0x18u;
    ULONG cmdEnable  = v3 ? 0x2Cu : 0x1Cu;
    ULONG cmdMsgid   = v3 ? 0x34u : 0x30u;
    ULONG cmdAddr    = v3 ? 0x38u : 0x34u;
    ULONG cmdData    = v3 ? 0x3Cu : 0x38u;

    volatile UCHAR *tcs = (volatile UCHAR *)rsc + 0xD00u;
    const ULONG idx = 2u;
    const ULONG base = 672u * idx;
    const ULONG bit = (1u << idx);

    ULONG t = 0;
    for (; t < 1000u && *(const volatile ULONG *)(tcs + base + status) == 0u; t++) {
        KeStallExecutionProcessor(10);
    }
    if (*(const volatile ULONG *)(tcs + base + status) == 0u) {
        MmUnmapIoSpace((PVOID)rsc, 0x2000);
        gIpaVoteRc = 2u;
        return;
    }

    ULONG irqEn = *(const volatile ULONG *)tcs;
    *(volatile ULONG *)tcs = irqEn | bit;
    *(volatile ULONG *)(tcs + base + control) = 0u;
    *(volatile ULONG *)(tcs + irqClear) = bit;
    for (ULONG c = 0; c < 4u; c++) {
        ULONG cmd = base + cmdStride * c;
        *(volatile ULONG *)(tcs + cmd + cmdMsgid) = (8u | (1u << 8) | (1u << 16));
        *(volatile ULONG *)(tcs + cmd + cmdAddr) = addrs[c];
        *(volatile ULONG *)(tcs + cmd + cmdData) = vals[c];
    }
    *(volatile ULONG *)(tcs + base + waitCmpl) = 0xFu;
    *(volatile ULONG *)(tcs + base + cmdEnable) = 0xFu;
    *(volatile ULONG *)(tcs + base + control) = (1u << 16);
    KeMemoryBarrier();
    *(volatile ULONG *)(tcs + base + control) = (1u << 16) | (1u << 24);
    KeMemoryBarrier();

    BOOLEAN done = FALSE;
    for (t = 0; t < 10000u; t++) {
        if (*(const volatile ULONG *)(tcs + irqStatus) & bit) { done = TRUE; break; }
        KeStallExecutionProcessor(10);
    }
    *(volatile ULONG *)(tcs + irqClear) = bit;
    *(volatile ULONG *)(tcs + base + control) = 0u;
    *(volatile ULONG *)(tcs + base + cmdEnable) = 0u;
    *(volatile ULONG *)tcs = irqEn;
    KeMemoryBarrier();
    MmUnmapIoSpace((PVOID)rsc, 0x2000);

    if (!done) { gIpaVoteRc = 3u; return; }
    KeStallExecutionProcessor(1000);

    pa.QuadPart = 0x03E29000LL;
    volatile ULONG *gsi = (volatile ULONG *)MmMapIoSpace(pa, 0x1000, MmNonCached);
    if (gsi) { gIpaGsiStatus = gsi[0]; MmUnmapIoSpace((PVOID)gsi, 0x1000); }

    pa.QuadPart = 0x03F40000LL;
    volatile ULONG *ipa = (volatile ULONG *)MmMapIoSpace(pa, 0x1000, MmNonCached);
    if (ipa) { gIpaFlavor0 = ipa[0]; gIpaSharedMem = ipa[0x40 / 4]; MmUnmapIoSpace((PVOID)ipa, 0x1000); }

    gIpaVoteRc = 0u;
}

/* a1-2: allocate SMEM item 497 (0xB000 B) in HOST_MODEM partition if absent. */
static VOID IpabSmemAlloc497(volatile UCHAR *Smem, ULONG POff, ULONG PSz, ULONG Cl)
{
    UNREFERENCED_PARAMETER(Cl);
    ULONG off = 0, sz = 0;
    if (IpabSmemFindItem(Smem, POff, PSz, Cl, 497u, &off, &sz)) { gIpaSmem497Rc = 0x10u; return; }
    ULONG freeUncached = *(const volatile ULONG *)(Smem + POff + 12u);
    ULONG freeCached   = *(const volatile ULONG *)(Smem + POff + 16u);
    const ULONG need   = 16u + 0xB000u;
    if (freeUncached < 32u || freeUncached > freeCached || freeCached > PSz || (freeUncached + need) > freeCached) {
        gIpaSmem497Rc = 1u;
        return;
    }
    volatile ULONG *hdr = (volatile ULONG *)(Smem + POff + freeUncached);
    hdr[0] = 0xA5A5u | (497u << 16);
    hdr[1] = 0xB000u;
    hdr[2] = 0u;
    hdr[3] = 0u;
    volatile ULONG *data = hdr + 4;
    for (ULONG i = 0; i < 0xB000u / 4u; i++) data[i] = 0u;
    KeMemoryBarrier();
    *(volatile ULONG *)(Smem + POff + 12u) = freeUncached + need;
    KeMemoryBarrier();
    gIpaSmem497Rc = 0x20u;
}

/* a1-2: minimal IPA v5.2 HW config + SRAM table/canary init by CPU writes before MPSS boot. */
static VOID IpabInitIpaHwAndSram(VOID)
{
    static const struct { ULONG off; ULONG sz; ULONG can; } regs[] = {
        { 0x0288u, 0x0078u, 2u }, /* V4_FILTER_HASHED */
        { 0x0308u, 0x0078u, 2u }, /* V4_FILTER */
        { 0x0388u, 0x0078u, 2u }, /* V6_FILTER_HASHED */
        { 0x0408u, 0x0078u, 2u }, /* V6_FILTER */
        { 0x0488u, 0x0098u, 2u }, /* V4_ROUTE_HASHED */
        { 0x0528u, 0x0098u, 2u }, /* V4_ROUTE */
        { 0x05C8u, 0x0098u, 2u }, /* V6_ROUTE_HASHED */
        { 0x0668u, 0x0098u, 2u }, /* V6_ROUTE */
        { 0x0708u, 0x0240u, 2u }, /* MODEM_HEADER */
        { 0x0948u, 0x01E0u, 0u }, /* AP_HEADER */
        { 0x0B40u, 0x0B20u, 2u }, /* MODEM_PROC_CTX */
        { 0x1660u, 0x0200u, 0u }, /* AP_PROC_CTX */
        { 0x1868u, 0x0060u, 2u }, /* STATS_QUOTA_MODEM */
        { 0x18C8u, 0x0048u, 0u }, /* STATS_QUOTA_AP */
        { 0x1910u, 0x03C0u, 0u }, /* STATS_TETHERING */
        { 0x1CD0u, 0x0BA0u, 0u }, /* STATS_FLT_RT */
        { 0x2870u, 0x0020u, 0u }, /* STATS_DROP */
        { 0x2898u, 0x0D48u, 2u }, /* MODEM */
        { 0x35E0u, 0x0900u, 0u }, /* NAT */
        { 0x3EE8u, 0x0100u, 2u }, /* PDN_CONFIG */
    };
    if (gIpaVoteRc != 0u || (gIpaGsiStatus & 1u) == 0u) { gIpaHwInitRc = 1u; return; }

    PHYSICAL_ADDRESS pa;
    pa.QuadPart = 0x03F40000LL;
    volatile ULONG *ipa = (volatile ULONG *)MmMapIoSpace(pa, 0x1000, MmNonCached);
    if (!ipa) { gIpaHwInitRc = 2u; return; }

    pa.QuadPart = 0x03F50000LL;
    volatile ULONG *sram = (volatile ULONG *)MmMapIoSpace(pa, 0x5000, MmNonCached);
    if (!sram) { MmUnmapIoSpace((PVOID)ipa, 0x1000); gIpaHwInitRc = 3u; return; }

    ipa[0x02Cu / 4u] |= (1u << 7) | (1u << 8); /* COMP_CFG: GSI_MULTI_INORDER_RD_DIS | WR_DIS */
    ipa[0x054u / 4u]  = 13u;                  /* QSB_MAX_WRITES */
    ipa[0x058u / 4u]  = 13u;                  /* QSB_MAX_READS */
    ipa[0x478u / 4u]  = 0x0B40u;              /* LOCAL_PKT_PROC_CNTXT = M + 0xB40 */

    for (ULONG i = 0; i < (ULONG)(sizeof(regs) / sizeof(regs[0])); i++) {
        for (ULONG c = 1u; c <= regs[i].can; c++) {
            sram[(regs[i].off - 4u * c) / 4u] = 0xDEADBEEFu;
        }
        for (ULONG w = 0; w < regs[i].sz / 4u; w++) {
            sram[(regs[i].off / 4u) + w] = 0u;
        }
    }
    KeMemoryBarrier();

    ipa[0x404u / 4u] = (1u << 0) | (1u << 4); /* FILT_ROUT_CACHE_FLUSH: ROUTER_CACHE | FILTER_CACHE */
    KeMemoryBarrier();
    ipa[0x404u / 4u] = 0u;
    KeMemoryBarrier();

    MmUnmapIoSpace((PVOID)sram, 0x5000);
    MmUnmapIoSpace((PVOID)ipa, 0x1000);
    gIpaHwInitRc = 0u;
}

static VOID IpabSmp2pIpaOut(volatile UCHAR *smem, ULONG pOff, ULONG pSz, ULONG pCl)
{
    ULONG off = 0, sz = 0;
    ULONG bits = ((gIpaVoteRc == 0u) && ((gIpaGsiStatus & 1u) != 0u)) ? 3u : 1u; /* bit 0 valid, bit 1 enabled */
    if (!IpabSmemFindItem(smem, pOff, pSz, pCl, 428, &off, &sz) || sz < 20u + 20u * 2u) { gIpaSmp2pRc = 1; return; }
    volatile UCHAR *it = smem + off;
    if (*(volatile ULONG *)it != IPAB_SMP_MAGIC) { gIpaSmp2pRc = 2; return; }
    USHORT total = *(volatile USHORT *)(it + 12), valid = *(volatile USHORT *)(it + 14);
    for (USHORT i = 0; i < valid; i++) {
        volatile UCHAR *e = it + 20u + 20u * i;
        if (e[0] == 'i' && e[1] == 'p' && e[2] == 'a' && e[3] == 0) {     /* already there: update valid/enabled bits */
            *(volatile ULONG *)(e + 16) = (*(volatile ULONG *)(e + 16) & ~3u) | bits; gIpaSmp2pRc = 0x10u | valid; goto kick;
        }
    }
    if (valid >= total || 20u + 20u * (valid + 1u) > sz) { gIpaSmp2pRc = 3; return; }
    {
        volatile UCHAR *e = it + 20u + 20u * valid;
        for (ULONG k = 0; k < 16; k++) e[k] = 0;
        e[0] = 'i'; e[1] = 'p'; e[2] = 'a';
        *(volatile ULONG *)(e + 16) = bits;
        KeMemoryBarrier();
        *(volatile USHORT *)(it + 14) = (USHORT)(valid + 1u);
        gIpaSmp2pRc = 0x20u | (valid + 1u);
    }
kick:
    KeMemoryBarrier();
    {
        PHYSICAL_ADDRESS pa; pa.QuadPart = (LONGLONG)IPAB_IPCC_PAGE;
        volatile ULONG *ipcc = (volatile ULONG *)MmMapIoSpace(pa, 0x1000, MmNonCached);
        if (ipcc) { ipcc[0xC / 4] = (2u << 16) | 2u; MmUnmapIoSpace((PVOID)ipcc, 0x1000); }
    }
}

static VOID IpabKickMpssPas4(WDFDEVICE Fdo)
{
    if (gMpssBooted) return;
    gMpssBooted = TRUE;

    PHYSICAL_ADDRESS smemPa;
    smemPa.QuadPart = (LONGLONG)IPAB_SMEM_PHYS;
    volatile UCHAR *smem = (volatile UCHAR *)MmMapIoSpace(smemPa, IPAB_SMEM_SIZE, MmNonCached);

    ULONG pOff = 0, pSz = 0, pCl = 8;
    BOOLEAN hasPart = (smem != NULL) && IpabSmemFindPart(smem, 0, 1, &pOff, &pSz, &pCl);

    ULONG f428 = 0, h428 = 0, v428 = 0;
    ULONG f435 = 0, h435 = 0, v435Pre = 0, v435Post = 0;
    if (hasPart) {
        v428 = IpabReadSmp2pEntry(smem, pOff, pSz, pCl, 428, "master-kernel", &f428, &h428);
        v435Pre = IpabReadSmp2pEntry(smem, pOff, pSz, pCl, 435, "slave-kernel", &f435, &h435);
    }

    UINT64 x0 = 0xDEADBEEFULL, x1 = 0, sess = 0;
    ULONG resumes = 0;
    if (!f435 || (v435Pre & 3u) == 0u) {
        IpabQmpModemOn();
        IpabVoteIpaClocks();
        IpabInitIpaHwAndSram();
        if (hasPart) {
            IpabSmemAlloc497(smem, pOff, pSz, pCl);
            IpabSmp2pIpaOut(smem, pOff, pSz, pCl);
        }
        IpabAssignRmtfs();
        for (ULONG busy = 0; busy < 20; busy++) {
            UINT64 fn = 0x42000205ULL;
            UINT64 argInfo = 1ULL;
            sess = 0;
            for (resumes = 0; resumes < 20000; resumes++) {
                x0 = fn;
                x1 = argInfo;
                IpabSmcCall(&x0, &x1, 4ULL, sess, &sess);
                if ((INT64)x0 != 1LL) break; /* QCOM_SCM_INTERRUPTED == 1 */
                fn = 1ULL;
                argInfo = 0ULL;
                if ((resumes % 1000u) == 999u) {
                    LARGE_INTEGER d;
                    d.QuadPart = -10000LL; /* 1 ms */
                    KeDelayExecutionThread(KernelMode, FALSE, &d);
                }
            }
            if ((INT64)x0 != -12LL) break; /* QCOM_SCM_V2_EBUSY == -12 */
            LARGE_INTEGER d;
            d.QuadPart = -300000LL; /* 30 ms */
            KeDelayExecutionThread(KernelMode, FALSE, &d);
        }
    }

    /* Poll SMEM item 435 up to 250 ms to observe slave-kernel state transitions. */
    for (ULONG ms = 0; ms < 25; ms++) {
        LARGE_INTEGER d;
        d.QuadPart = -100000LL; /* 10 ms */
        KeDelayExecutionThread(KernelMode, FALSE, &d);
        if (hasPart) {
            v435Post = IpabReadSmp2pEntry(smem, pOff, pSz, pCl, 435, "slave-kernel", &f435, &h435);
            if (f435 && (v435Post & 3u)) break;
        }
    }

    ULONG gTxTail = 0, gTxHead = 0, gRxTail = 0, gRxHead = 0, g479Sz = 0, g480Sz = 0, gRxCmd0 = 0, gRxCmd1 = 0, crash0 = 0, crash1 = 0;
    if (hasPart) {
        ULONG o478 = 0, s478 = 0, o479 = 0, o480 = 0, o626 = 0, s626 = 0;
        if (IpabSmemFindItem(smem, pOff, pSz, pCl, 478, &o478, &s478) && s478 >= 16u) {
            const volatile ULONG *d = (const volatile ULONG *)(smem + o478);
            gTxTail = d[0]; gTxHead = d[1]; gRxTail = d[2]; gRxHead = d[3];
        }
        IpabSmemFindItem(smem, pOff, pSz, pCl, 479, &o479, &g479Sz);
        if (IpabSmemFindItem(smem, pOff, pSz, pCl, 480, &o480, &g480Sz) && g480Sz >= 8u) {
            const volatile ULONG *m = (const volatile ULONG *)(smem + o480);
            gRxCmd0 = m[0]; gRxCmd1 = m[1];
        }
        if (IpabSmemFindItem(smem, pOff, pSz, pCl, 626, &o626, &s626) && s626 >= 4u) {
            const volatile ULONG *c = (const volatile ULONG *)(smem + o626);
            crash0 = c[0];
            if (s626 >= 8u) crash1 = c[1];
        }
    }
    if (smem != NULL) {
        MmUnmapIoSpace((PVOID)smem, IPAB_SMEM_SIZE);
    }

    ULONG g35ctl = 0, g35io = 0, g61ctl = 0, g61io = 0;
    ULONG gccCbcr = 0, gccRcgr = 0, gccVote = 0;
    PHYSICAL_ADDRESS pa;
    pa.QuadPart = 0x0F123000LL;
    volatile ULONG *t35 = (volatile ULONG *)MmMapIoSpace(pa, 0x1000, MmNonCached);
    if (t35 != NULL) { g35ctl = t35[0]; g35io = t35[1]; MmUnmapIoSpace((PVOID)t35, 0x1000); }
    pa.QuadPart = 0x0F13D000LL;
    volatile ULONG *t61 = (volatile ULONG *)MmMapIoSpace(pa, 0x1000, MmNonCached);
    if (t61 != NULL) { g61ctl = t61[0]; g61io = t61[1]; MmUnmapIoSpace((PVOID)t61, 0x1000); }
    pa.QuadPart = 0x00128000LL;
    volatile UCHAR *g128 = (volatile UCHAR *)MmMapIoSpace(pa, 0x1000, MmNonCached);
    if (g128 != NULL) {
        gccCbcr = *(const volatile ULONG *)(g128 + 0x610);
        gccRcgr = *(const volatile ULONG *)(g128 + 0x618);
        MmUnmapIoSpace((PVOID)g128, 0x1000);
    }
    pa.QuadPart = 0x00162000LL;
    volatile UCHAR *g162 = (volatile UCHAR *)MmMapIoSpace(pa, 0x1000, MmNonCached);
    if (g162 != NULL) {
        gccVote = *(const volatile ULONG *)(g162 + 0x008);
        MmUnmapIoSpace((PVOID)g162, 0x1000);
    }

    WDFKEY key = NULL;
    if (NT_SUCCESS(WdfDeviceOpenRegistryKey(Fdo, PLUGPLAY_REGKEY_DRIVER, KEY_WRITE, WDF_NO_OBJECT_ATTRIBUTES, &key))) {
        IpabRegU32(key, L"MpssAuthX0", (ULONG)x0);
        IpabRegU32(key, L"MpssAuthX1", (ULONG)x1);
        IpabRegU32(key, L"MpssAuthResumes", resumes);
        IpabRegU32(key, L"QmpModemRc", gQmpRc);
        IpabRegU32(key, L"IpaVoteRc", gIpaVoteRc);
        IpabRegU32(key, L"IpaHwInitRc", gIpaHwInitRc);
        IpabRegU32(key, L"IpaSmem497Rc", gIpaSmem497Rc);
        IpabRegU32(key, L"IpaGsiStatus", gIpaGsiStatus);
        IpabRegU32(key, L"IpaFlavor0", gIpaFlavor0);
        IpabRegU32(key, L"IpaSharedMem", gIpaSharedMem);
        IpabRegU32(key, L"IpaSmp2pRc", gIpaSmp2pRc);
        IpabRegU32(key, L"RmtfsAssignX0", (ULONG)gRmtfsX0);
        IpabRegU32(key, L"RmtfsAssignX1", (ULONG)gRmtfsX1);
        IpabRegU32(key, L"SmemPartOk", hasPart ? 1u : 0u);
        IpabRegU32(key, L"Smp428Found", f428);
        IpabRegU32(key, L"Smp428Hdr3", h428);
        IpabRegU32(key, L"Smp428Val", v428);
        IpabRegU32(key, L"Smp435Found", f435);
        IpabRegU32(key, L"Smp435Hdr3", h435);
        IpabRegU32(key, L"Smp435Pre", v435Pre);
        IpabRegU32(key, L"Smp435Post", v435Post);
        IpabRegU32(key, L"GlinkTxTail", gTxTail);
        IpabRegU32(key, L"GlinkTxHead", gTxHead);
        IpabRegU32(key, L"GlinkRxTail", gRxTail);
        IpabRegU32(key, L"GlinkRxHead", gRxHead);
        IpabRegU32(key, L"Glink479Sz", g479Sz);
        IpabRegU32(key, L"Glink480Sz", g480Sz);
        IpabRegU32(key, L"GlinkRxCmd0", gRxCmd0);
        IpabRegU32(key, L"GlinkRxCmd1", gRxCmd1);
        IpabRegU32(key, L"Crash0", crash0);
        IpabRegU32(key, L"Crash1", crash1);
        IpabRegU32(key, L"BtGpio35Ctl", g35ctl);
        IpabRegU32(key, L"BtGpio35Io", g35io);
        IpabRegU32(key, L"BtGpio61Ctl", g61ctl);
        IpabRegU32(key, L"BtGpio61Io", g61io);
        IpabRegU32(key, L"BtGccCbcr", gccCbcr);
        IpabRegU32(key, L"BtGccRcgr", gccRcgr);
        IpabRegU32(key, L"BtGccVote", gccVote);
        WdfRegistryClose(key);
    }
}

/* 1.0.0.8: Services\ruanipab\Parameters\DeferMpssBoot = 1 -> do not boot MPSS in D0Entry; user mode boots it later via
 * IOCTL_RUAN_BOOT_MPSS after making the EFS disk (LUN5) writable. SanPolicy OfflineAll re-marks that disk read-only on every
 * boot, and MPSS needs to write modemst1/2 ~1 s after start (Android rmt_storage log) or it stays in DMS mode OFFLINE. */
static BOOLEAN IpabDeferMpssBoot(VOID)
{
    WDFKEY key = NULL;
    ULONG v = 0;
    DECLARE_CONST_UNICODE_STRING(name, L"DeferMpssBoot");
    if (NT_SUCCESS(WdfDriverOpenParametersRegistryKey(WdfGetDriver(), KEY_READ, WDF_NO_OBJECT_ATTRIBUTES, &key))) {
        if (!NT_SUCCESS(WdfRegistryQueryULong(key, &name, &v))) v = 0;
        WdfRegistryClose(key);
    }
    return v == 1;
}

static NTSTATUS IpabEvtDeviceD0Entry(WDFDEVICE Fdo, WDF_POWER_DEVICE_STATE PreviousState)
{
    UNREFERENCED_PARAMETER(PreviousState);
    if (!IpabDeferMpssBoot()) IpabKickMpssPas4(Fdo);
    return STATUS_SUCCESS;
}

#define IOCTL_RUAN_GET_DIAG       CTL_CODE(FILE_DEVICE_BUS_EXTENDER, 0x801, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_RUAN_FASTBOOT_RESET CTL_CODE(FILE_DEVICE_BUS_EXTENDER, 0x802, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_RUAN_BOOT_MPSS      CTL_CODE(FILE_DEVICE_BUS_EXTENDER, 0x803, METHOD_BUFFERED, FILE_ANY_ACCESS)

typedef VOID (*PFN_HAL_RETURN_TO_FW)(ULONG Routine);

typedef struct _RUAN_DIAG_OUT {
    ULONG Size;
    ULONG SmemPartOk;
    ULONG Smp428Val;
    ULONG Smp435Found;
    ULONG Smp435Val;
    ULONG GlinkTxTail;
    ULONG GlinkTxHead;
    ULONG GlinkRxTail;
    ULONG GlinkRxHead;
    ULONG Glink479Sz;
    ULONG Glink480Sz;
    ULONG BtGpio35Ctl;
    ULONG BtGpio35Io;
    ULONG BtGpio61Ctl;
    ULONG BtGpio61Io;
    ULONG BtGccCbcr;
    ULONG BtGccRcgr;
    ULONG BtGccVote;
    UCHAR Crash[64];
    UCHAR GlinkTx[128];
    UCHAR GlinkRx[128];
    ULONG Crash421Size;       /* 1.0.0.6: modem crash reason, SMEM item 421 in the global partition */
    UCHAR Crash421[256];
} RUAN_DIAG_OUT;

static VOID IpabCollectDiag(RUAN_DIAG_OUT *Out)
{
    RtlZeroMemory(Out, sizeof(*Out));
    Out->Size = sizeof(*Out);

    PHYSICAL_ADDRESS pa;
    pa.QuadPart = (LONGLONG)IPAB_SMEM_PHYS;
    volatile UCHAR *smem = (volatile UCHAR *)MmMapIoSpace(pa, IPAB_SMEM_SIZE, MmNonCached);
    ULONG pOff = 0, pSz = 0, pCl = 8;
    if (smem != NULL && IpabSmemFindPart(smem, 0, 1, &pOff, &pSz, &pCl)) {
        Out->SmemPartOk = 1;
        ULONG f428 = 0, h428 = 0, h435 = 0;
        Out->Smp428Val = IpabReadSmp2pEntry(smem, pOff, pSz, pCl, 428, "master-kernel", &f428, &h428);
        Out->Smp435Val = IpabReadSmp2pEntry(smem, pOff, pSz, pCl, 435, "slave-kernel", &Out->Smp435Found, &h435);

        ULONG o478 = 0, s478 = 0, o479 = 0, o480 = 0, o626 = 0, s626 = 0;
        if (IpabSmemFindItem(smem, pOff, pSz, pCl, 478, &o478, &s478) && s478 >= 16u) {
            const volatile ULONG *d = (const volatile ULONG *)(smem + o478);
            Out->GlinkTxTail = d[0]; Out->GlinkTxHead = d[1];
            Out->GlinkRxTail = d[2]; Out->GlinkRxHead = d[3];
        }
        if (IpabSmemFindItem(smem, pOff, pSz, pCl, 479, &o479, &Out->Glink479Sz)) {
            ULONG n = Out->Glink479Sz < sizeof(Out->GlinkTx) ? Out->Glink479Sz : (ULONG)sizeof(Out->GlinkTx);
            for (ULONG i = 0; i < n; i++) Out->GlinkTx[i] = smem[o479 + i];
        }
        if (IpabSmemFindItem(smem, pOff, pSz, pCl, 480, &o480, &Out->Glink480Sz)) {
            ULONG n = Out->Glink480Sz < sizeof(Out->GlinkRx) ? Out->Glink480Sz : (ULONG)sizeof(Out->GlinkRx);
            for (ULONG i = 0; i < n; i++) Out->GlinkRx[i] = smem[o480 + i];
        }
        if (IpabSmemFindItem(smem, pOff, pSz, pCl, 626, &o626, &s626)) {
            ULONG n = s626 < sizeof(Out->Crash) - 1 ? s626 : (ULONG)sizeof(Out->Crash) - 1;
            for (ULONG i = 0; i < n; i++) Out->Crash[i] = smem[o626 + i];
        }
    }
    /* Linux qcom_q6v5_pas: every MPSS keeps its crash reason in item 421, read with QCOM_SMEM_HOST_ANY,
     * i.e. the global partition (TOC entry host0 == host1 == SMEM_GLOBAL_HOST 0xfffe). */
    ULONG gOff = 0, gSz = 0, gCl = 8, o421 = 0, s421 = 0;
    if (smem != NULL && IpabSmemFindPart(smem, 0xfffe, 0xfffe, &gOff, &gSz, &gCl) &&
        IpabSmemFindItem(smem, gOff, gSz, gCl, 421, &o421, &s421)) {
        Out->Crash421Size = s421;
        ULONG n = s421 < sizeof(Out->Crash421) - 1 ? s421 : (ULONG)sizeof(Out->Crash421) - 1;
        for (ULONG i = 0; i < n; i++) Out->Crash421[i] = smem[o421 + i];
    }
    if (smem != NULL) MmUnmapIoSpace((PVOID)smem, IPAB_SMEM_SIZE);

    pa.QuadPart = 0x0F123000LL;
    volatile ULONG *t35 = (volatile ULONG *)MmMapIoSpace(pa, 0x1000, MmNonCached);
    if (t35 != NULL) { Out->BtGpio35Ctl = t35[0]; Out->BtGpio35Io = t35[1]; MmUnmapIoSpace((PVOID)t35, 0x1000); }
    pa.QuadPart = 0x0F13D000LL;
    volatile ULONG *t61 = (volatile ULONG *)MmMapIoSpace(pa, 0x1000, MmNonCached);
    if (t61 != NULL) { Out->BtGpio61Ctl = t61[0]; Out->BtGpio61Io = t61[1]; MmUnmapIoSpace((PVOID)t61, 0x1000); }
    pa.QuadPart = 0x00128000LL;
    volatile UCHAR *g128 = (volatile UCHAR *)MmMapIoSpace(pa, 0x1000, MmNonCached);
    if (g128 != NULL) {
        Out->BtGccCbcr = *(const volatile ULONG *)(g128 + 0x610);
        Out->BtGccRcgr = *(const volatile ULONG *)(g128 + 0x618);
        MmUnmapIoSpace((PVOID)g128, 0x1000);
    }
    pa.QuadPart = 0x00162000LL;
    volatile UCHAR *g162 = (volatile UCHAR *)MmMapIoSpace(pa, 0x1000, MmNonCached);
    if (g162 != NULL) {
        Out->BtGccVote = *(const volatile ULONG *)(g162 + 0x008);
        MmUnmapIoSpace((PVOID)g162, 0x1000);
    }
}

static VOID IpabFdoIoctl(WDFQUEUE Queue, WDFREQUEST Request, size_t OutLen, size_t InLen, ULONG Code)
{
    UNREFERENCED_PARAMETER(InLen);
    if (Code == IOCTL_RUAN_BOOT_MPSS) {        /* no-op if MPSS was already booted (gMpssBooted) */
        IpabKickMpssPas4(WdfIoQueueGetDevice(Queue));
        WdfRequestComplete(Request, STATUS_SUCCESS);
        return;
    }
    if (Code == IOCTL_RUAN_GET_DIAG) {
        RUAN_DIAG_OUT *outBuf = NULL;
        NTSTATUS s = WdfRequestRetrieveOutputBuffer(Request, sizeof(*outBuf), (PVOID *)&outBuf, NULL);
        if (!NT_SUCCESS(s)) {
            WdfRequestComplete(Request, s);
            return;
        }
        IpabCollectDiag(outBuf);
        WdfRequestCompleteWithInformation(Request, STATUS_SUCCESS, sizeof(*outBuf));
        return;
    }
    if (Code == IOCTL_RUAN_FASTBOOT_RESET) {
        UNICODE_STRING uFn;
        RtlInitUnicodeString(&uFn, L"HalReturnToFirmware");
        PFN_HAL_RETURN_TO_FW pHalRet = (PFN_HAL_RETURN_TO_FW)(ULONG_PTR)MmGetSystemRoutineAddress(&uFn);
        WdfRequestComplete(Request, pHalRet ? STATUS_SUCCESS : STATUS_NOT_SUPPORTED);
        if (pHalRet) {
            LARGE_INTEGER d;
            d.QuadPart = -2000000LL; /* 200 ms for IOCTL completion / TCP ack */
            KeDelayExecutionThread(KernelMode, FALSE, &d);
            pHalRet(3u); /* HalRebootRoutine == 3 -> PSCI SYSTEM_RESET -> fastboot */
        }
        return;
    }
    UNREFERENCED_PARAMETER(OutLen);
    WdfRequestComplete(Request, STATUS_INVALID_DEVICE_REQUEST);
}

static NTSTATUS IpabEvtDeviceAdd(WDFDRIVER Driver, PWDFDEVICE_INIT DeviceInit)
{
    WDFDEVICE fdo;
    WDF_PNPPOWER_EVENT_CALLBACKS pnpCb;
    WDF_IO_QUEUE_CONFIG qcfg;
    PNP_BUS_INFORMATION bi;
    NTSTATUS s;
    DECLARE_CONST_UNICODE_STRING(symName, L"\\DosDevices\\RuanIpab");
    UNREFERENCED_PARAMETER(Driver);

    WdfDeviceInitSetDeviceType(DeviceInit, FILE_DEVICE_BUS_EXTENDER);
    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&pnpCb);
    pnpCb.EvtDeviceD0Entry = IpabEvtDeviceD0Entry;
    WdfDeviceInitSetPnpPowerEventCallbacks(DeviceInit, &pnpCb);

    s = WdfDeviceCreate(&DeviceInit, WDF_NO_OBJECT_ATTRIBUTES, &fdo);
    if (!NT_SUCCESS(s)) return s;

    WDF_IO_QUEUE_CONFIG_INIT_DEFAULT_QUEUE(&qcfg, WdfIoQueueDispatchParallel);
    qcfg.EvtIoDeviceControl = IpabFdoIoctl;
    s = WdfIoQueueCreate(fdo, &qcfg, WDF_NO_OBJECT_ATTRIBUTES, NULL);
    if (!NT_SUCCESS(s)) return s;

    (VOID)WdfDeviceCreateSymbolicLink(fdo, &symName);

    bi.BusTypeGuid = GUID_DEVINTERFACE_RUAN_IPAB;
    bi.LegacyBusType = PNPBus;
    bi.BusNumber = 0;
    WdfDeviceSetBusInformationForChildren(fdo, &bi);

    return IpabAddChildPdo(fdo);
}

DRIVER_INITIALIZE DriverEntry;
NTSTATUS DriverEntry(PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath)
{
    WDF_DRIVER_CONFIG cfg;
    WDF_DRIVER_CONFIG_INIT(&cfg, IpabEvtDeviceAdd);
    return WdfDriverCreate(DriverObject, RegistryPath, WDF_NO_OBJECT_ATTRIBUTES, &cfg, WDF_NO_HANDLE);
}
