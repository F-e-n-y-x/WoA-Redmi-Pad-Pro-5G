/*
 * ruanbus.c - minimal KMDF bus driver for ruanwddm (SPDX-License-Identifier: MIT, own code).
 * Root\RuanBus enumerates ONE static child PDO "RUAN\VEN_5143&DEV_0710" with a bus type GUID, legacy bus type, bus number and
 * address, which a root-enumerated PDO lacks. Purpose (windows/research/gpu-ruanwddm.md v0.2): test whether dxgkrnl's AddAdapter
 * failure (STATUS_OBJECT_NAME_NOT_FOUND) on Root\RuanWddm comes from those missing bus properties. No hardware access.
 */
#include <ntddk.h>
#include <wdf.h>
#include <initguid.h>

DEFINE_GUID(GUID_RUAN_BUS, 0x3c2f6a51, 0x8d0e, 0x4b6e, 0x9a, 0x71, 0x52, 0x55, 0x41, 0x4e, 0x07, 0x10);   /* own bus type GUID */

static NTSTATUS BusAdd(WDFDRIVER drv, PWDFDEVICE_INIT init)
{
    WDFDEVICE fdo, child; PWDFDEVICE_INIT pi; PNP_BUS_INFORMATION bi; WDF_DEVICE_PNP_CAPABILITIES caps; NTSTATUS s;
    DECLARE_CONST_UNICODE_STRING(devId, L"RUAN\\VEN_5143&DEV_0710");
    DECLARE_CONST_UNICODE_STRING(instId, L"0");
    DECLARE_CONST_UNICODE_STRING(text, L"ruan Adreno 710 (ruanbus child)");
    UNREFERENCED_PARAMETER(drv);
    WdfDeviceInitSetDeviceType(init, FILE_DEVICE_BUS_EXTENDER);
    s = WdfDeviceCreate(&init, WDF_NO_OBJECT_ATTRIBUTES, &fdo);
    if (!NT_SUCCESS(s)) return s;
    bi.BusTypeGuid = GUID_RUAN_BUS; bi.LegacyBusType = PNPBus; bi.BusNumber = 0;
    WdfDeviceSetBusInformationForChildren(fdo, &bi);
    pi = WdfPdoInitAllocate(fdo);
    if (!pi) return STATUS_INSUFFICIENT_RESOURCES;
    s = WdfPdoInitAssignDeviceID(pi, &devId);
    if (NT_SUCCESS(s)) s = WdfPdoInitAddHardwareID(pi, &devId);
    if (NT_SUCCESS(s)) s = WdfPdoInitAssignInstanceID(pi, &instId);
    if (NT_SUCCESS(s)) s = WdfPdoInitAddDeviceText(pi, &text, &text, 0x409);
    if (!NT_SUCCESS(s)) { WdfDeviceInitFree(pi); return s; }
    WdfPdoInitSetDefaultLocale(pi, 0x409);
    s = WdfDeviceCreate(&pi, WDF_NO_OBJECT_ATTRIBUTES, &child);
    if (!NT_SUCCESS(s)) { WdfDeviceInitFree(pi); return s; }
    WDF_DEVICE_PNP_CAPABILITIES_INIT(&caps);
    caps.Address = 0; caps.UINumber = 0; caps.Removable = WdfFalse; caps.SurpriseRemovalOK = WdfFalse;
    WdfDeviceSetPnpCapabilities(child, &caps);
    return WdfFdoAddStaticChild(fdo, child);
}

DRIVER_INITIALIZE DriverEntry;
NTSTATUS DriverEntry(PDRIVER_OBJECT drv, PUNICODE_STRING path)
{
    WDF_DRIVER_CONFIG cfg;
    WDF_DRIVER_CONFIG_INIT(&cfg, BusAdd);
    return WdfDriverCreate(drv, path, WDF_NO_OBJECT_ATTRIBUTES, &cfg, WDF_NO_HANDLE);
}
