// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026, exynos9810-woa contributors.
#include "Cx.h"

static EVT_WDF_DRIVER_DEVICE_ADD CxEvtDeviceAdd;
static EVT_WDF_DEVICE_PREPARE_HARDWARE CxEvtPrepareHardware;
static EVT_WDF_DEVICE_RELEASE_HARDWARE CxEvtReleaseHardware;
static EVT_WDF_DEVICE_D0_ENTRY CxEvtD0Entry;
static EVT_WDF_DEVICE_D0_EXIT CxEvtD0Exit;
static KSTART_ROUTINE CxWorker;

VOID
CxLog(PCX_DEVICE Dev, PCSTR Format, ...)
{
    UNREFERENCED_PARAMETER(Dev);
    va_list args;
    va_start(args, Format);
    vDbgPrintEx(DPFLTR_IHVNETWORK_ID, DPFLTR_INFO_LEVEL, Format, args);
    va_end(args);
}

VOID
CxWake(PCX_DEVICE Dev)
{
    KeSetEvent(&Dev->Wake, IO_NO_INCREMENT, FALSE);
}

static PCX_CMD
RemoveCommand(PCX_DEVICE dev)
{
    PCX_CMD command = NULL;
    KIRQL irql;
    KeAcquireSpinLock(&dev->CmdLock, &irql);
    if (!IsListEmpty(&dev->CmdList)) {
        command = CONTAINING_RECORD(RemoveHeadList(&dev->CmdList), CX_CMD, Link);
        dev->CommandsQueued--;
    }
    KeReleaseSpinLock(&dev->CmdLock, irql);
    return command;
}

static VOID
CxWorker(PVOID context)
{
    PCX_DEVICE dev = (PCX_DEVICE)context;
    while (InterlockedCompareExchange(&dev->Stop, 0, 0) == 0) {
        LARGE_INTEGER timeout;
        timeout.QuadPart = -10000LL * (dev->Linked ? CX_LINK_WAIT_MS : CX_IDLE_WAIT_MS);
        KeWaitForSingleObject(&dev->Wake, Executive, KernelMode, FALSE, &timeout);
        if (InterlockedCompareExchange(&dev->Stop, 0, 0) != 0) {
            break;
        }
        PCX_CMD command = RemoveCommand(dev);
        if (command != NULL) {
            CxRunCommand(dev, command);
            ExFreePoolWithTag(command, CX_POOL_TAG);
            CxWake(dev);
        }
        WlanTransportPoll(CxRxFrame, CxLinkLost, dev);
        CxTxDrain(dev);
    }
    PsTerminateSystemThread(STATUS_SUCCESS);
}

static NTSTATUS
CxEvtPrepareHardware(WDFDEVICE device, WDFCMRESLIST raw, WDFCMRESLIST translated)
{
    UNREFERENCED_PARAMETER(raw);
    ULONG mask = 0;
    for (ULONG i = 0; i < WdfCmResourceListGetCount(translated); i++) {
        const CM_PARTIAL_RESOURCE_DESCRIPTOR *resource = WdfCmResourceListGetDescriptor(translated, i);
        if (resource == NULL) {
            return STATUS_DEVICE_CONFIGURATION_ERROR;
        }
        if (resource->Type == CmResourceTypeMemory) {
            ULONG bit = WlanTransportResourceBit(resource->u.Memory.Start, resource->u.Memory.Length);
            if (bit == 0 || (mask & bit) != 0) {
                return STATUS_DEVICE_CONFIGURATION_ERROR;
            }
            mask |= bit;
        }
    }
    if (mask != WlanTransportResourceMask()) {
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    }
    PCX_DEVICE dev = CxGetDevice(device);
    NTSTATUS status = WlanTransportStart(dev->Mac);
    if (!NT_SUCCESS(status)) {
        return status;
    }
    dev->TransportReady = TRUE;
    status = CxSetCapabilities(dev);
    if (!NT_SUCCESS(status)) {
        dev->TransportReady = FALSE;
        WlanTransportStop();
    }
    return status;
}

static NTSTATUS
CxEvtReleaseHardware(WDFDEVICE device, WDFCMRESLIST translated)
{
    UNREFERENCED_PARAMETER(translated);
    PCX_DEVICE dev = CxGetDevice(device);
    if (dev->TransportReady) {
        WlanTransportStop();
        dev->TransportReady = FALSE;
    }
    return STATUS_SUCCESS;
}

static NTSTATUS
CxEvtD0Entry(WDFDEVICE device, WDF_POWER_DEVICE_STATE previous)
{
    UNREFERENCED_PARAMETER(previous);
    PCX_DEVICE dev = CxGetDevice(device);
    if (!dev->TransportReady) {
        NTSTATUS status = WlanTransportStart(dev->Mac);
        if (!NT_SUCCESS(status)) {
            return status;
        }
        dev->TransportReady = TRUE;
        if (!dev->RadioOn) {
            status = WlanTransportRadio(FALSE);
            if (!NT_SUCCESS(status)) {
                WlanTransportStop();
                dev->TransportReady = FALSE;
                return status;
            }
        }
    }
    OBJECT_ATTRIBUTES attributes;
    InitializeObjectAttributes(&attributes, NULL, OBJ_KERNEL_HANDLE, NULL, NULL);
    HANDLE thread;
    InterlockedExchange(&dev->Stop, 0);
    NTSTATUS status = PsCreateSystemThread(&thread, SYNCHRONIZE, &attributes, NULL, NULL, CxWorker, dev);
    if (!NT_SUCCESS(status)) {
        InterlockedExchange(&dev->Stop, 1);
        return status;
    }
    dev->Thread = thread;
    return STATUS_SUCCESS;
}

static NTSTATUS
CxEvtD0Exit(WDFDEVICE device, WDF_POWER_DEVICE_STATE target)
{
    UNREFERENCED_PARAMETER(target);
    PCX_DEVICE dev = CxGetDevice(device);
    InterlockedExchange(&dev->Stop, 1);
    if (dev->Thread != NULL) {
        CxWake(dev);
        ZwWaitForSingleObject(dev->Thread, FALSE, NULL);
        ZwClose(dev->Thread);
        dev->Thread = NULL;
    }
    PCX_CMD command;
    while ((command = RemoveCommand(dev)) != NULL) {
        CxFailCommand(dev, command, STATUS_DEVICE_NOT_READY);
        ExFreePoolWithTag(command, CX_POOL_TAG);
    }
    CxSetLinked(dev, FALSE);
    WlanTransportStop();
    dev->TransportReady = FALSE;
    return STATUS_SUCCESS;
}

static NTSTATUS
CxEvtDeviceAdd(WDFDRIVER Driver, PWDFDEVICE_INIT DeviceInit)
{
    WDF_PNPPOWER_EVENT_CALLBACKS Pnp;
    WDF_OBJECT_ATTRIBUTES        Attr;
    WIFI_DEVICE_CONFIG           Wifi;
    WDFDEVICE                    Device;
    PCX_DEVICE                   Dev;
    NTSTATUS                     Status;

    UNREFERENCED_PARAMETER(Driver);
    Status = NetDeviceInitConfig(DeviceInit);
    if (!NT_SUCCESS(Status)) {
        return Status;
    }
    Status = WifiDeviceInitConfig(DeviceInit);
    if (!NT_SUCCESS(Status)) {
        return Status;
    }
    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&Pnp);
    Pnp.EvtDevicePrepareHardware = CxEvtPrepareHardware;
    Pnp.EvtDeviceReleaseHardware = CxEvtReleaseHardware;
    Pnp.EvtDeviceD0Entry         = CxEvtD0Entry;
    Pnp.EvtDeviceD0Exit          = CxEvtD0Exit;
    WdfDeviceInitSetPnpPowerEventCallbacks(DeviceInit, &Pnp);

    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&Attr, CX_DEVICE);
    Status = WdfDeviceCreate(&DeviceInit, &Attr, &Device);
    if (!NT_SUCCESS(Status)) {
        return Status;
    }
    Dev = CxGetDevice(Device);
    Dev->WdfTriageInfoPtr = WdfGetTriageInfo();
    Dev->Device  = Device;
    Dev->RadioOn = TRUE;
    KeInitializeEvent(&Dev->Wake, SynchronizationEvent, FALSE);
    {
        WDF_OBJECT_ATTRIBUTES M;
        WDFMEMORY             Mem;

        WDF_OBJECT_ATTRIBUTES_INIT(&M);
        M.ParentObject = Device;
        if (NT_SUCCESS(WdfMemoryCreate(&M, NonPagedPoolNx, CX_POOL_TAG, CX_MAX_BSS * sizeof(CX_BSS), &Mem,
                                       (PVOID *)&Dev->Bss))) {
            RtlZeroMemory(Dev->Bss, CX_MAX_BSS * sizeof(CX_BSS));
        } else {
            Dev->Bss = NULL;   /* WDI_TASK_SCAN then fails with STATUS_INSUFFICIENT_RESOURCES */
        }
        /* W3 FIFOs (a failure leaves the data path off: tx dropped, nothing received) */
        if (NT_SUCCESS(WdfMemoryCreate(&M, NonPagedPoolNx, CX_POOL_TAG, sizeof(CX_FIFO), &Mem, (PVOID *)&Dev->RxFifo))) {
            RtlZeroMemory(Dev->RxFifo, sizeof(CX_FIFO));
            KeInitializeSpinLock(&Dev->RxFifo->Lock);
        } else {
            Dev->RxFifo = NULL;
        }
        if (NT_SUCCESS(WdfMemoryCreate(&M, NonPagedPoolNx, CX_POOL_TAG, sizeof(CX_FIFO), &Mem, (PVOID *)&Dev->TxFifo))) {
            RtlZeroMemory(Dev->TxFifo, sizeof(CX_FIFO));
            KeInitializeSpinLock(&Dev->TxFifo->Lock);
        } else {
            Dev->TxFifo = NULL;
        }
    }
    KeInitializeSpinLock(&Dev->CmdLock);
    InitializeListHead(&Dev->CmdList);

    Dev->Stop = 1;
    Dev->RxDot11 = TRUE;
    if (Dev->Bss == NULL || Dev->RxFifo == NULL || Dev->TxFifo == NULL) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    WIFI_DEVICE_CONFIG_INIT(&Wifi, WDI_VERSION_2_0_0, CxEvtSendCommand, CxEvtCreateAdapter,
                            CxEvtCreateWifiDirectDevice);
    Status = WifiDeviceInitialize(Device, &Wifi);
    if (!NT_SUCCESS(Status)) {
        return Status;
    }
    Dev->OsWdiVersion          = WifiDeviceGetOsWdiVersion(Device);
    Dev->Tlv.AllocationContext = 0;
    Dev->Tlv.PeerVersion       = min(Dev->OsWdiVersion, WDI_VERSION_2_0_0);
    return STATUS_SUCCESS;
}

extern "C" NTSTATUS
DriverEntry(PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath)
{
    WDF_DRIVER_CONFIG Config;

    WDF_DRIVER_CONFIG_INIT(&Config, CxEvtDeviceAdd);
    Config.DriverPoolTag = CX_POOL_TAG;
    return WdfDriverCreate(DriverObject, RegistryPath, WDF_NO_OBJECT_ATTRIBUTES, &Config, WDF_NO_HANDLE);
}
