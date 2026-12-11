/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Derived from exynos-woa S10eBattery (Copyright (c) 2026, exynos9810-woa contributors).
 * Portions from Microsoft Windows-driver-samples/simbatt. See LICENSE.Microsoft.
 */

#include "Exynos8895Battery.h"

DRIVER_INITIALIZE DriverEntry;
EVT_WDF_DRIVER_DEVICE_ADD               BatteryDeviceAdd;
EVT_WDF_DEVICE_PREPARE_HARDWARE         BatteryPrepareHardware;
EVT_WDF_DEVICE_RELEASE_HARDWARE         BatteryReleaseHardware;
EVT_WDF_DEVICE_D0_ENTRY                 BatteryD0Entry;
EVT_WDF_DEVICE_D0_EXIT                  BatteryD0Exit;
EVT_WDF_DEVICE_SELF_MANAGED_IO_INIT     BatterySelfManagedIoInit;
EVT_WDF_DEVICE_SELF_MANAGED_IO_CLEANUP  BatterySelfManagedIoCleanup;
EVT_WDF_DEVICE_QUERY_STOP               BatteryQueryStop;
EVT_WDFDEVICE_WDM_IRP_PREPROCESS        BatteryIrpDeviceControl;
EVT_WDFDEVICE_WDM_IRP_PREPROCESS        BatteryIrpSystemControl;
EVT_WDF_TIMER                           BatteryPollTimer;
EVT_WDF_WORKITEM                        BatteryPollWork;
EVT_WDF_TIMER                           BatteryLedTimer;
EVT_WDF_WORKITEM                        BatteryLedWork;
POWER_SETTING_CALLBACK                  BatteryDisplayPowerCallback;
WMI_QUERY_REGINFO_CALLBACK              BatteryQueryWmiRegInfo;

static const GUID kConsoleDisplayStateGuid = {
    0x6fe69556, 0x704a, 0x47a0, { 0x8f, 0x24, 0xc2, 0x8d, 0x93, 0x6f, 0xda, 0x47 }
};
WMI_QUERY_DATABLOCK_CALLBACK            BatteryQueryWmiDataBlock;

#pragma alloc_text(INIT, DriverEntry)
#pragma alloc_text(PAGE, BatteryDeviceAdd)
#pragma alloc_text(PAGE, BatteryPrepareHardware)
#pragma alloc_text(PAGE, BatteryReleaseHardware)
#pragma alloc_text(PAGE, BatteryD0Exit)
#pragma alloc_text(PAGE, BatterySelfManagedIoInit)
#pragma alloc_text(PAGE, BatterySelfManagedIoCleanup)
#pragma alloc_text(PAGE, BatteryQueryStop)
#pragma alloc_text(PAGE, BatteryIrpDeviceControl)
#pragma alloc_text(PAGE, BatteryIrpSystemControl)
#pragma alloc_text(PAGE, BatteryPollWork)
#pragma alloc_text(PAGE, BatteryLedWork)
#pragma alloc_text(PAGE, BatteryQueryWmiRegInfo)
#pragma alloc_text(PAGE, BatteryQueryWmiDataBlock)

_Use_decl_annotations_
NTSTATUS DriverEntry(PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath)
{
    WDF_DRIVER_CONFIG     Config;
    WDF_OBJECT_ATTRIBUTES Attributes;
    PEXYNOS_BATT_GLOBAL     Global;
    NTSTATUS              Status;

    WDF_DRIVER_CONFIG_INIT(&Config, BatteryDeviceAdd);
    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&Attributes, EXYNOS_BATT_GLOBAL);

    Status = WdfDriverCreate(DriverObject, RegistryPath, &Attributes, &Config, WDF_NO_HANDLE);
    if (!NT_SUCCESS(Status)) {
        BatteryPrint(DPFLTR_ERROR_LEVEL, "WdfDriverCreate %08x\n", Status);
        return Status;
    }

    Global = BatteryGetGlobal(WdfGetDriver());
    Global->RegistryPath.MaximumLength = RegistryPath->Length + sizeof(UNICODE_NULL);
    Global->RegistryPath.Length        = RegistryPath->Length;
    Global->RegistryPath.Buffer        = WdfDriverGetRegistryPath(WdfGetDriver());
    return STATUS_SUCCESS;
}

static NTSTATUS CreateLock(_In_ WDFDEVICE Device, _Out_ WDFWAITLOCK *Lock)
{
    WDF_OBJECT_ATTRIBUTES Attributes;

    WDF_OBJECT_ATTRIBUTES_INIT(&Attributes);
    Attributes.ParentObject = Device;
    return WdfWaitLockCreate(&Attributes, Lock);
}

_Use_decl_annotations_
NTSTATUS BatteryDeviceAdd(WDFDRIVER Driver, PWDFDEVICE_INIT DeviceInit)
{
    WDF_PNPPOWER_EVENT_CALLBACKS Pnp;
    WDF_OBJECT_ATTRIBUTES        Attributes;
    WDF_TIMER_CONFIG             TimerConfig;
    WDF_WORKITEM_CONFIG          WorkConfig;
    WDFDEVICE                    Device;
    PEXYNOS_BATT_FDO               Fdo;
    NTSTATUS                     Status;

    UNREFERENCED_PARAMETER(Driver);
    PAGED_CODE();

    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&Pnp);
    Pnp.EvtDevicePrepareHardware     = BatteryPrepareHardware;
    Pnp.EvtDeviceReleaseHardware     = BatteryReleaseHardware;
    Pnp.EvtDeviceD0Entry             = BatteryD0Entry;
    Pnp.EvtDeviceD0Exit              = BatteryD0Exit;
    Pnp.EvtDeviceSelfManagedIoInit    = BatterySelfManagedIoInit;
    Pnp.EvtDeviceSelfManagedIoCleanup = BatterySelfManagedIoCleanup;
    Pnp.EvtDeviceQueryStop           = BatteryQueryStop;
    WdfDeviceInitSetPnpPowerEventCallbacks(DeviceInit, &Pnp);

    Status = WdfDeviceInitAssignWdmIrpPreprocessCallback(DeviceInit, BatteryIrpDeviceControl,
                                                         IRP_MJ_DEVICE_CONTROL, NULL, 0);
    if (!NT_SUCCESS(Status)) {
        return Status;
    }

    Status = WdfDeviceInitAssignWdmIrpPreprocessCallback(DeviceInit, BatteryIrpSystemControl,
                                                         IRP_MJ_SYSTEM_CONTROL, NULL, 0);
    if (!NT_SUCCESS(Status)) {
        return Status;
    }

    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&Attributes, EXYNOS_BATT_FDO);
    Attributes.ExecutionLevel = WdfExecutionLevelPassive;
    Status = WdfDeviceCreate(&DeviceInit, &Attributes, &Device);
    if (!NT_SUCCESS(Status)) {
        BatteryPrint(DPFLTR_ERROR_LEVEL, "WdfDeviceCreate %08x\n", Status);
        return Status;
    }

    Fdo = BatteryGetFdo(Device);
    Fdo->Device      = Device;
    Fdo->ClassHandle = NULL;
    BatteryInitState(Fdo);

    Status = CreateLock(Device, &Fdo->ClassInitLock);
    if (NT_SUCCESS(Status)) {
        Status = CreateLock(Device, &Fdo->StateLock);
    }
    if (NT_SUCCESS(Status)) {
        Status = CreateLock(Device, &Fdo->BusLock);
    }
    if (!NT_SUCCESS(Status)) {
        return Status;
    }

    /* Poll: periodic DISPATCH_LEVEL timer that only queues a PASSIVE_LEVEL work item (the I2C transfers and the
       wait locks need PASSIVE). No automatic serialization: the locks do it. */
    WDF_WORKITEM_CONFIG_INIT(&WorkConfig, BatteryPollWork);
    WorkConfig.AutomaticSerialization = FALSE;
    WDF_OBJECT_ATTRIBUTES_INIT(&Attributes);
    Attributes.ParentObject = Device;
    Status = WdfWorkItemCreate(&WorkConfig, &Attributes, &Fdo->PollWork);
    if (!NT_SUCCESS(Status)) {
        return Status;
    }

    WDF_TIMER_CONFIG_INIT_PERIODIC(&TimerConfig, BatteryPollTimer, EXYNOS_BATT_POLL_MS);
    TimerConfig.AutomaticSerialization = FALSE;
    WDF_OBJECT_ATTRIBUTES_INIT(&Attributes);
    Attributes.ParentObject   = Device;
    Attributes.ExecutionLevel = WdfExecutionLevelDispatch;
    Status = WdfTimerCreate(&TimerConfig, &Attributes, &Fdo->PollTimer);
    if (!NT_SUCCESS(Status)) {
        return Status;
    }

    WDF_WORKITEM_CONFIG_INIT(&WorkConfig, BatteryLedWork);
    WorkConfig.AutomaticSerialization = FALSE;
    WDF_OBJECT_ATTRIBUTES_INIT(&Attributes);
    Attributes.ParentObject = Device;
    Status = WdfWorkItemCreate(&WorkConfig, &Attributes, &Fdo->LedWork);
    if (!NT_SUCCESS(Status)) {
        return Status;
    }

    WDF_TIMER_CONFIG_INIT_PERIODIC(&TimerConfig, BatteryLedTimer, EXYNOS_LED_STEP_MS);
    TimerConfig.AutomaticSerialization = FALSE;
    WDF_OBJECT_ATTRIBUTES_INIT(&Attributes);
    Attributes.ParentObject   = Device;
    Attributes.ExecutionLevel = WdfExecutionLevelDispatch;
    Status = WdfTimerCreate(&TimerConfig, &Attributes, &Fdo->LedTimer);
    return Status;
}

/* The firmware establishes the USI13 and GPIO handoff. This driver only owns the HSI2C block. */
_Use_decl_annotations_
NTSTATUS BatteryPrepareHardware(WDFDEVICE Device, WDFCMRESLIST ResourcesRaw, WDFCMRESLIST ResourcesTranslated)
{
    PEXYNOS_BATT_FDO Fdo = BatteryGetFdo(Device);
    UNREFERENCED_PARAMETER(ResourcesRaw);
    PAGED_CODE();

    for (ULONG Index = 0; Index < WdfCmResourceListGetCount(ResourcesTranslated); Index++) {
        PCM_PARTIAL_RESOURCE_DESCRIPTOR Resource = WdfCmResourceListGetDescriptor(ResourcesTranslated, Index);
        if (Resource != NULL && Resource->Type == CmResourceTypeMemory &&
            Resource->u.Memory.Start.QuadPart == EXYNOS_HSI2C32_BASE &&
            Resource->u.Memory.Length == EXYNOS_HSI2C32_SIZE) {
            Fdo->I2c = MmMapIoSpaceEx(Resource->u.Memory.Start, Resource->u.Memory.Length,
                                     PAGE_READWRITE | PAGE_NOCACHE);
            return Fdo->I2c != NULL ? STATUS_SUCCESS : STATUS_INSUFFICIENT_RESOURCES;
        }
    }
    return STATUS_DEVICE_CONFIGURATION_ERROR;
}

_Use_decl_annotations_
NTSTATUS BatteryReleaseHardware(WDFDEVICE Device, WDFCMRESLIST ResourcesTranslated)
{
    PEXYNOS_BATT_FDO Fdo = BatteryGetFdo(Device);
    UNREFERENCED_PARAMETER(ResourcesTranslated);
    PAGED_CODE();

    if (Fdo->I2c != NULL) {
        MmUnmapIoSpace((PVOID)Fdo->I2c, EXYNOS_HSI2C32_SIZE);
        Fdo->I2c = NULL;
    }
    return STATUS_SUCCESS;
}

/* D0Entry runs at PASSIVE_LEVEL here (the driver object is created with WdfExecutionLevelPassive and the device
   is not in the paging path). Bus up, one reading now, then the periodic poll. */
_Use_decl_annotations_
NTSTATUS BatteryD0Entry(WDFDEVICE Device, WDF_POWER_DEVICE_STATE PreviousState)
{
    PEXYNOS_BATT_FDO Fdo = BatteryGetFdo(Device);

    UNREFERENCED_PARAMETER(PreviousState);

    WdfWaitLockAcquire(Fdo->BusLock, NULL);
    ExynosBatteryHsi2cBusInit(Fdo);
    WdfWaitLockRelease(Fdo->BusLock);

    BatteryPoll(Device);
    WdfTimerStart(Fdo->PollTimer, WDF_REL_TIMEOUT_IN_MS(EXYNOS_BATT_POLL_MS));
    if (Fdo->DisplayNotifyHandle == NULL) {
        (VOID)PoRegisterPowerSettingCallback(
            WdfDeviceWdmGetDeviceObject(Device),
            &kConsoleDisplayStateGuid,
            BatteryDisplayPowerCallback,
            Fdo,
            &Fdo->DisplayNotifyHandle);
    }
    if (InterlockedCompareExchange(&Fdo->LedSuppressed, 0, 0) == 0) {
        ExynosBatteryLedInit(Fdo);
        WdfTimerStart(Fdo->LedTimer, WDF_REL_TIMEOUT_IN_MS(EXYNOS_LED_STEP_MS));
    }
    return STATUS_SUCCESS;      /* a dead gauge is not a device failure: QueryTag reports no battery */
}

_Use_decl_annotations_
NTSTATUS BatteryD0Exit(WDFDEVICE Device, WDF_POWER_DEVICE_STATE TargetState)
{
    PEXYNOS_BATT_FDO Fdo = BatteryGetFdo(Device);

    UNREFERENCED_PARAMETER(TargetState);
    PAGED_CODE();

    if (Fdo->DisplayNotifyHandle != NULL) {
        (VOID)PoUnregisterPowerSettingCallback(Fdo->DisplayNotifyHandle);
        Fdo->DisplayNotifyHandle = NULL;
    }

    WdfTimerStop(Fdo->LedTimer, TRUE);
    WdfWorkItemFlush(Fdo->LedWork);
    ExynosBatteryLedOff(Fdo);

    WdfTimerStop(Fdo->PollTimer, TRUE);
    WdfWorkItemFlush(Fdo->PollWork);

    WdfWaitLockAcquire(Fdo->BusLock, NULL);
    ExynosBatteryHsi2cBusRelease(Fdo);
    WdfWaitLockRelease(Fdo->BusLock);
    return STATUS_SUCCESS;
}

_Use_decl_annotations_
NTSTATUS BatteryDisplayPowerCallback(
    LPCGUID SettingGuid,
    PVOID Value,
    ULONG ValueLength,
    PVOID Context
    )
{
    PEXYNOS_BATT_FDO Fdo = (PEXYNOS_BATT_FDO)Context;
    UNREFERENCED_PARAMETER(SettingGuid);

    if (Fdo == NULL || Value == NULL || ValueLength < sizeof(ULONG))
        return STATUS_SUCCESS;

    ULONG state = *(CONST ULONG *)Value;
    if (state == 0) {
        InterlockedExchange(&Fdo->LedSuppressed, 1);
        WdfTimerStop(Fdo->LedTimer, TRUE);
        WdfWorkItemFlush(Fdo->LedWork);
        ExynosBatteryLedOff(Fdo);
    } else {
        InterlockedExchange(&Fdo->LedSuppressed, 0);
        if (Fdo->BusReady) {
            ExynosBatteryLedInit(Fdo);
            WdfTimerStart(Fdo->LedTimer, WDF_REL_TIMEOUT_IN_MS(EXYNOS_LED_STEP_MS));
        }
    }
    return STATUS_SUCCESS;
}

_Use_decl_annotations_
VOID BatteryPollTimer(WDFTIMER Timer)
{
    PEXYNOS_BATT_FDO Fdo = BatteryGetFdo(WdfTimerGetParentObject(Timer));

    WdfWorkItemEnqueue(Fdo->PollWork);     /* no-op if already queued */
}

_Use_decl_annotations_
VOID BatteryPollWork(WDFWORKITEM WorkItem)
{
    PAGED_CODE();
    BatteryPoll((WDFDEVICE)WdfWorkItemGetParentObject(WorkItem));
}

_Use_decl_annotations_
VOID BatteryLedTimer(WDFTIMER Timer)
{
    PEXYNOS_BATT_FDO Fdo = BatteryGetFdo(WdfTimerGetParentObject(Timer));

    WdfWorkItemEnqueue(Fdo->LedWork);
}

_Use_decl_annotations_
VOID BatteryLedWork(WDFWORKITEM WorkItem)
{
    PAGED_CODE();
    ExynosBatteryLedStep(BatteryGetFdo((WDFDEVICE)WdfWorkItemGetParentObject(WorkItem)));
}

_Use_decl_annotations_
NTSTATUS BatterySelfManagedIoInit(WDFDEVICE Device)
{
    BATTERY_MINIPORT_INFO_V1_1 Init;
    PEXYNOS_BATT_FDO             Fdo = BatteryGetFdo(Device);
    NTSTATUS                   Status;

    PAGED_CODE();

    RtlZeroMemory(&Init, sizeof(Init));
    Init.MajorVersion        = BATTERY_CLASS_MAJOR_VERSION;
    Init.MinorVersion        = BATTERY_CLASS_MINOR_VERSION_1;
    Init.Context             = Fdo;
    Init.QueryTag            = BatteryQueryTag;
    Init.QueryInformation    = BatteryQueryInformation;
    Init.SetInformation      = BatterySetInformation;
    Init.QueryStatus         = BatteryQueryStatus;
    Init.SetStatusNotify     = BatterySetStatusNotify;
    Init.DisableStatusNotify = BatteryDisableStatusNotify;
    Init.Pdo                 = WdfDeviceWdmGetPhysicalDevice(Device);
    Init.DeviceName          = NULL;
    Init.Fdo                 = WdfDeviceWdmGetDeviceObject(Device);

    WdfWaitLockAcquire(Fdo->ClassInitLock, NULL);
    Status = BatteryClassInitializeDevice((PBATTERY_MINIPORT_INFO)&Init, &Fdo->ClassHandle);
    WdfWaitLockRelease(Fdo->ClassInitLock);
    if (!NT_SUCCESS(Status)) {
        BatteryPrint(DPFLTR_ERROR_LEVEL, "BatteryClassInitializeDevice %08x\n", Status);
        return Status;
    }

    Fdo->WmiLibContext.GuidCount         = 0;
    Fdo->WmiLibContext.GuidList          = NULL;
    Fdo->WmiLibContext.QueryWmiRegInfo   = BatteryQueryWmiRegInfo;
    Fdo->WmiLibContext.QueryWmiDataBlock = BatteryQueryWmiDataBlock;
    Fdo->WmiLibContext.SetWmiDataBlock   = NULL;
    Fdo->WmiLibContext.SetWmiDataItem    = NULL;
    Fdo->WmiLibContext.ExecuteWmiMethod  = NULL;
    Fdo->WmiLibContext.WmiFunctionControl = NULL;
    Status = IoWMIRegistrationControl(WdfDeviceWdmGetDeviceObject(Device), WMIREG_ACTION_REGISTER);
    if (!NT_SUCCESS(Status)) {
        BatteryPrint(DPFLTR_WARNING_LEVEL, "IoWMIRegistrationControl %08x (non-fatal)\n", Status);
    }

    return STATUS_SUCCESS;
}

_Use_decl_annotations_
VOID BatterySelfManagedIoCleanup(WDFDEVICE Device)
{
    PEXYNOS_BATT_FDO Fdo = BatteryGetFdo(Device);

    PAGED_CODE();

    (VOID)IoWMIRegistrationControl(WdfDeviceWdmGetDeviceObject(Device), WMIREG_ACTION_DEREGISTER);

    WdfWaitLockAcquire(Fdo->ClassInitLock, NULL);
    if (Fdo->ClassHandle != NULL) {
        (VOID)BatteryClassUnload(Fdo->ClassHandle);
        Fdo->ClassHandle = NULL;
    }
    WdfWaitLockRelease(Fdo->ClassInitLock);
}

/* Fail resource rebalance, as simbatt does: the controller is fixed MMIO (nothing to rebalance), and a stop
   would leave class IOCTLs pended while the device is out of D0. */
_Use_decl_annotations_
NTSTATUS BatteryQueryStop(WDFDEVICE Device)
{
    UNREFERENCED_PARAMETER(Device);
    PAGED_CODE();
    return STATUS_UNSUCCESSFUL;
}

/* simbatt: hand the IRP to the battery class first; whatever it does not own goes back to WDF (no queue here,
   so WDF completes it with STATUS_INVALID_DEVICE_REQUEST). */
_Use_decl_annotations_
NTSTATUS BatteryIrpDeviceControl(WDFDEVICE Device, PIRP Irp)
{
    PEXYNOS_BATT_FDO Fdo = BatteryGetFdo(Device);
    NTSTATUS       Status = STATUS_NOT_SUPPORTED;

    PAGED_CODE();

    #pragma warning(suppress: 28118)
    WdfWaitLockAcquire(Fdo->ClassInitLock, NULL);
    if (Fdo->ClassHandle != NULL) {
        #pragma warning(suppress: 28118)
        Status = BatteryClassIoctl(Fdo->ClassHandle, Irp);
    }
    WdfWaitLockRelease(Fdo->ClassInitLock);

    if (Status == STATUS_NOT_SUPPORTED) {
        IoSkipCurrentIrpStackLocation(Irp);
        Status = WdfDeviceWdmDispatchPreprocessedIrp(Device, Irp);
    }

    return Status;
}

_Use_decl_annotations_
NTSTATUS BatteryIrpSystemControl(WDFDEVICE Device, PIRP Irp)
{
    PEXYNOS_BATT_FDO          Fdo = BatteryGetFdo(Device);
    SYSCTL_IRP_DISPOSITION  Disposition = IrpForward;
    NTSTATUS                Status = STATUS_NOT_IMPLEMENTED;

    PAGED_CODE();

    #pragma warning(suppress: 28118)
    WdfWaitLockAcquire(Fdo->ClassInitLock, NULL);
    if (Fdo->ClassHandle != NULL) {
        Status = BatteryClassSystemControl(Fdo->ClassHandle, &Fdo->WmiLibContext,
                                           WdfDeviceWdmGetDeviceObject(Device), Irp, &Disposition);
    }
    WdfWaitLockRelease(Fdo->ClassInitLock);

    switch (Disposition) {
    case IrpProcessed:
        break;
    case IrpNotCompleted:
        IoCompleteRequest(Irp, IO_NO_INCREMENT);
        break;
    case IrpForward:
    case IrpNotWmi:
    default:
        IoSkipCurrentIrpStackLocation(Irp);
        Status = WdfDeviceWdmDispatchPreprocessedIrp(Device, Irp);
        break;
    }

    return Status;
}

_Use_decl_annotations_
NTSTATUS BatteryQueryWmiRegInfo(PDEVICE_OBJECT DeviceObject, PULONG RegFlags, PUNICODE_STRING InstanceName,
                                 PUNICODE_STRING *RegistryPath, PUNICODE_STRING MofResourceName,
                                 PDEVICE_OBJECT *Pdo)
{
    WDFDEVICE Device = WdfWdmDeviceGetWdfDeviceHandle(DeviceObject);

    UNREFERENCED_PARAMETER(InstanceName);
    UNREFERENCED_PARAMETER(MofResourceName);
    PAGED_CODE();

    *RegFlags     = WMIREG_FLAG_INSTANCE_PDO;
    *RegistryPath = &BatteryGetGlobal(WdfGetDriver())->RegistryPath;
    *Pdo          = WdfDeviceWdmGetPhysicalDevice(Device);
    return STATUS_SUCCESS;
}

_Use_decl_annotations_
NTSTATUS BatteryQueryWmiDataBlock(PDEVICE_OBJECT DeviceObject, PIRP Irp, ULONG GuidIndex, ULONG InstanceIndex,
                                   ULONG InstanceCount, PULONG InstanceLengthArray, ULONG BufferAvail,
                                   PUCHAR Buffer)
{
    PEXYNOS_BATT_FDO Fdo;
    NTSTATUS       Status;

    UNREFERENCED_PARAMETER(InstanceIndex);
    UNREFERENCED_PARAMETER(InstanceCount);
    PAGED_CODE();

    if (InstanceLengthArray == NULL) {
        return STATUS_BUFFER_TOO_SMALL;
    }

    Fdo = BatteryGetFdo(WdfWdmDeviceGetWdfDeviceHandle(DeviceObject));
    Status = BatteryClassQueryWmiDataBlock(Fdo->ClassHandle, DeviceObject, Irp, GuidIndex, InstanceLengthArray,
                                           BufferAvail, Buffer);
    if (Status == STATUS_WMI_GUID_NOT_FOUND) {
        Status = WmiCompleteRequest(DeviceObject, Irp, STATUS_WMI_GUID_NOT_FOUND, 0, IO_NO_INCREMENT);
    }

    return Status;
}
