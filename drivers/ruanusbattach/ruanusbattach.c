/*
 * ruanusbattach.c - Clean MIT KMDF LowerFilter for ufxsynopsys (ACPI\INT3445) on ruan (SM7435).
 * Exposes GUID_USBFN_INTERFACE_ATTACH so ufxsynopsys sees UsbfnStandardDownstreamPort + UsbfnPortDetectedNoCad
 * and enumerates USBFN\GENERICUSBFN over the USB-C cable while charging normally.
 */
#include <ntddk.h>
#include <wdf.h>
#include <initguid.h>
#include <usbfnbase.h>
#include <usbfnattach.h>

static VOID RuanLogU32(PCWSTR Name, ULONG Val);

static VOID RuanEnsureQscratchVbus(VOID)
{
    PHYSICAL_ADDRESS pa;
    pa.QuadPart = 0x0A6F8000LL;
    volatile ULONG *qscr = (volatile ULONG *)MmMapIoSpace(pa, 0x1000, MmNonCached);
    if (qscr) {
        ULONG v = READ_REGISTER_ULONG((volatile ULONG *)((volatile UCHAR *)qscr + 0x810));
        if (v != 0xFFFFFFFFu) {
            WRITE_REGISTER_ULONG((volatile ULONG *)((volatile UCHAR *)qscr + 0x810), v | (1u << 20) | (1u << 28));
            KeMemoryBarrier();
        }
        MmUnmapIoSpace((PVOID)qscr, 0x1000);
    }

    pa.QuadPart = 0x088E3000LL;
    volatile ULONG *phy = (volatile ULONG *)MmMapIoSpace(pa, 0x1000, MmNonCached);
    if (phy) {
        ULONG c0 = READ_REGISTER_ULONG((volatile ULONG *)((volatile UCHAR *)phy + 0x94));
        if (c0 != 0xFFFFFFFFu && (c0 & 3u) != 0u) {
            WRITE_REGISTER_ULONG((volatile ULONG *)((volatile UCHAR *)phy + 0x94), c0 & ~3u);
            KeMemoryBarrier();
        }
        MmUnmapIoSpace((PVOID)phy, 0x1000);
    }

    pa.QuadPart = 0x0A60C000LL;
    volatile ULONG *dwc = (volatile ULONG *)MmMapIoSpace(pa, 0x1000, MmNonCached);
    if (dwc) {
        RuanLogU32(L"Gctl", READ_REGISTER_ULONG((volatile ULONG *)((volatile UCHAR *)dwc + 0x110)));
        RuanLogU32(L"Gsts", READ_REGISTER_ULONG((volatile ULONG *)((volatile UCHAR *)dwc + 0x118)));
        RuanLogU32(L"Dctl", READ_REGISTER_ULONG((volatile ULONG *)((volatile UCHAR *)dwc + 0x704)));
        RuanLogU32(L"Devten", READ_REGISTER_ULONG((volatile ULONG *)((volatile UCHAR *)dwc + 0x708)));
        RuanLogU32(L"Dsts", READ_REGISTER_ULONG((volatile ULONG *)((volatile UCHAR *)dwc + 0x70C)));
        MmUnmapIoSpace((PVOID)dwc, 0x1000);
    }
}

static ULONG gAttachCalls = 0;
static ULONG gSetStateCalls = 0;
static ULONG gLastState = 0;

static VOID RuanLogU32(PCWSTR Name, ULONG Val)
{
    UNICODE_STRING keyPath, valName;
    OBJECT_ATTRIBUTES oa;
    HANDLE hKey = NULL;
    RtlInitUnicodeString(&keyPath, L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Services\\ruanusbattach\\Parameters");
    InitializeObjectAttributes(&oa, &keyPath, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    if (NT_SUCCESS(ZwCreateKey(&hKey, KEY_WRITE, &oa, 0, NULL, REG_OPTION_NON_VOLATILE, NULL))) {
        RtlInitUnicodeString(&valName, Name);
        ZwSetValueKey(hKey, &valName, 0, REG_DWORD, &Val, sizeof(Val));
        ZwClose(hKey);
    }
}

static NTSTATUS RuanGetAttachAction(_In_ PVOID Context, _Out_ PUSBFN_ON_ATTACH OnAttach)
{
    UNREFERENCED_PARAMETER(Context);
    gAttachCalls++;
    RuanLogU32(L"AttachCalls", gAttachCalls);
    RuanEnsureQscratchVbus();
    OnAttach->PortType = UsbfnStandardDownstreamPort;
    OnAttach->AttachAction = UsbfnPortDetectedNoCad;
    return STATUS_SUCCESS;
}

static NTSTATUS RuanGetAttachActionAbort(_In_ PVOID Context)
{
    UNREFERENCED_PARAMETER(Context);
    return STATUS_SUCCESS;
}

static NTSTATUS RuanSetDeviceState(_In_ PVOID Context, _In_ USBFN_DEVICE_STATE DeviceState, _In_ USBFN_BUS_SPEED BusSpeed)
{
    UNREFERENCED_PARAMETER(Context);
    UNREFERENCED_PARAMETER(BusSpeed);
    gSetStateCalls++;
    gLastState = (ULONG)DeviceState;
    RuanLogU32(L"SetStateCalls", gSetStateCalls);
    RuanLogU32(L"LastState", gLastState);
    return STATUS_SUCCESS;
}

static NTSTATUS RuanEvtDeviceAdd(_In_ WDFDRIVER Driver, _Inout_ PWDFDEVICE_INIT DeviceInit)
{
    UNREFERENCED_PARAMETER(Driver);
    WdfFdoInitSetFilter(DeviceInit);

    WDFDEVICE device;
    NTSTATUS st = WdfDeviceCreate(&DeviceInit, WDF_NO_OBJECT_ATTRIBUTES, &device);
    if (!NT_SUCCESS(st)) return st;

    USBFN_INTERFACE_ATTACH iface;
    RtlZeroMemory(&iface, sizeof(iface));
    iface.InterfaceHeader.Size = sizeof(iface);
    iface.InterfaceHeader.Version = 1;
    iface.InterfaceHeader.Context = device;
    iface.InterfaceHeader.InterfaceReference = WdfDeviceInterfaceReferenceNoOp;
    iface.InterfaceHeader.InterfaceDereference = WdfDeviceInterfaceDereferenceNoOp;
    iface.GetAttachAction = RuanGetAttachAction;
    iface.GetAttachActionAbortOperation = RuanGetAttachActionAbort;
    iface.SetDeviceState = RuanSetDeviceState;

    WDF_QUERY_INTERFACE_CONFIG qiCfg;
    WDF_QUERY_INTERFACE_CONFIG_INIT(&qiCfg, (PINTERFACE)&iface, &GUID_USBFN_INTERFACE_ATTACH, NULL);
    st = WdfDeviceAddQueryInterface(device, &qiCfg);
    RuanLogU32(L"AddQiStatus", (ULONG)st);
    return st;
}

NTSTATUS DriverEntry(_In_ PDRIVER_OBJECT DriverObject, _In_ PUNICODE_STRING RegistryPath)
{
    WDF_DRIVER_CONFIG cfg;
    WDF_DRIVER_CONFIG_INIT(&cfg, RuanEvtDeviceAdd);
    return WdfDriverCreate(DriverObject, RegistryPath, WDF_NO_OBJECT_ATTRIBUTES, &cfg, WDF_NO_HANDLE);
}
