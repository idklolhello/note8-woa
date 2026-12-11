/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Derived from exynos-woa S10eBattery (Copyright (c) 2026, exynos9810-woa contributors).
 * Portions from Microsoft Windows-driver-samples/simbatt. See LICENSE.Microsoft.
 */

#include "Exynos8895Battery.h"

#define EXYNOS_BATT_DEVICE_NAME   L"Galaxy S8 battery (MAX77865 fuel gauge)"
#define EXYNOS_BATT_MANUFACTURER  L"Samsung"
#define EXYNOS_BATT_SERIAL        L"0"
#define EXYNOS_BATT_UNIQUE_ID     L"Exynos8895Battery0"

#pragma alloc_text(PAGE, BatteryQueryTag)
#pragma alloc_text(PAGE, BatteryQueryInformation)
#pragma alloc_text(PAGE, BatterySetInformation)
#pragma alloc_text(PAGE, BatteryQueryStatus)
#pragma alloc_text(PAGE, BatterySetStatusNotify)
#pragma alloc_text(PAGE, BatteryDisableStatusNotify)

static ULONG MahToMwh(_In_ ULONG Mah)
{
    return (ULONG)(((ULONGLONG)Mah * EXYNOS_BATT_NOMINAL_MV) / 1000);
}

VOID BatteryInitState(_Inout_ PEXYNOS_BATT_FDO Fdo)
{
    Fdo->BatteryTag = BATTERY_TAG_INVALID;
    Fdo->NextTag    = 1;
    RtlZeroMemory(&Fdo->Info, sizeof(Fdo->Info));
    RtlZeroMemory(&Fdo->Status, sizeof(Fdo->Status));
    Fdo->Status.Voltage = BATTERY_UNKNOWN_VOLTAGE;
    Fdo->Status.Rate    = BATTERY_UNKNOWN_RATE;
    Fdo->Status.Capacity = BATTERY_UNKNOWN_CAPACITY;
}

/* Build the static information once per tag. Full/design capacity are frozen for the tag's lifetime so that the
   class driver's cached FullChargedCapacity and our RemainingCapacity stay on the same scale (Windows % =
   Capacity / FullChargedCapacity = SOCREP exactly). */
static VOID BuildInformation(_Inout_ PEXYNOS_BATT_FDO Fdo, _In_ PEXYNOS_BATT_READING R)
{
    ULONG FullMah   = (R->FullCapMah != 0) ? R->FullCapMah : R->DesignCapMah;
    ULONG DesignMah = (R->DesignCapMah != 0) ? R->DesignCapMah : FullMah;

    RtlZeroMemory(&Fdo->Info, sizeof(Fdo->Info));
    Fdo->Info.Capabilities        = BATTERY_SYSTEM_BATTERY;
    Fdo->Info.Technology          = 1;    /* rechargeable */
    Fdo->Info.Chemistry[0]        = 'L';
    Fdo->Info.Chemistry[1]        = 'I';
    Fdo->Info.Chemistry[2]        = 'O';
    Fdo->Info.Chemistry[3]        = 'N';
    Fdo->Info.DesignedCapacity    = MahToMwh(DesignMah);
    Fdo->Info.FullChargedCapacity = MahToMwh(FullMah);
    Fdo->Info.DefaultAlert1       = 0;    /* no vendor value; Windows uses its power-plan levels */
    Fdo->Info.DefaultAlert2       = 0;
    Fdo->Info.CriticalBias        = 0;
    Fdo->Info.CycleCount          = 0;    /* CYCLES_REG is rewritten by the vendor driver - not meaningful */
}

static VOID BuildStatus(_Inout_ PEXYNOS_BATT_FDO Fdo, _In_ const EXYNOS_BATT_READING *Reading)
{
    LONG Rate = (LONG)((LONGLONG)Reading->AvgCurrentMa * Reading->VcellMv / 1000);

    Fdo->Status.PowerState = Reading->OnLine ? BATTERY_POWER_ON_LINE : 0;
    Fdo->Status.Rate = 0;
    if (Reading->Charging) {
        Fdo->Status.PowerState |= BATTERY_CHARGING;
        Fdo->Status.Rate = Rate > 0 ? Rate : 0;
    } else if (!Reading->OnLine || Rate < -100) {
        Fdo->Status.PowerState |= BATTERY_DISCHARGING;
        Fdo->Status.Rate = Rate < 0 ? Rate : BATTERY_UNKNOWN_RATE;
    }
    Fdo->Status.Capacity = (ULONG)((ULONGLONG)Fdo->Info.FullChargedCapacity * Reading->SocTenths / 1000);
    Fdo->Status.Voltage = Reading->VcellMv;
    Fdo->TemperatureDeciK = (ULONG)((Reading->TempMilliC + 273150) / 100);
}

VOID BatteryPoll(_In_ WDFDEVICE Device)
{
    PEXYNOS_BATT_FDO    Fdo = BatteryGetFdo(Device);
    EXYNOS_BATT_READING R;
    NTSTATUS          Status;
    BOOLEAN           Notify = FALSE;
    ULONG             OldPowerState;
    ULONG             OldPercent;
    ULONG             OldTag;

    WdfWaitLockAcquire(Fdo->BusLock, NULL);
    Status = ExynosBatteryMax77865Read(Fdo, &R);
    WdfWaitLockRelease(Fdo->BusLock);

    WdfWaitLockAcquire(Fdo->StateLock, NULL);
    OldTag        = Fdo->BatteryTag;
    OldPowerState = Fdo->Status.PowerState;
    OldPercent    = Fdo->Last.SocTenths / 10;
    Fdo->LastPollStatus = Status;

    if (NT_SUCCESS(Status)) {
        Fdo->PollOk++;
        if (Fdo->BatteryTag == BATTERY_TAG_INVALID) {
            Fdo->BatteryTag = Fdo->NextTag++;
            if (Fdo->NextTag == BATTERY_TAG_INVALID) {
                Fdo->NextTag = 1;
            }
            BuildInformation(Fdo, &R);
        }
        Fdo->Last = R;
        BuildStatus(Fdo, &R);
        Notify = (OldTag != Fdo->BatteryTag) || (OldPowerState != Fdo->Status.PowerState) ||
                 (OldPercent != R.SocTenths / 10);
    } else {
        Fdo->PollFail++;
        if (Status == STATUS_NO_MEDIA_IN_DEVICE) {
            /* Gauge says the battery is absent: drop the tag so the class driver re-queries. */
            Fdo->BatteryTag = BATTERY_TAG_INVALID;
            Notify = (OldTag != BATTERY_TAG_INVALID);
        }
        /* Keep the last valid reading across a transient bus error. */
        BatteryPrint(DPFLTR_ERROR_LEVEL, "poll failed %08x (ok %u fail %u)\n", Status, Fdo->PollOk, Fdo->PollFail);
    }

    WdfWaitLockRelease(Fdo->StateLock);

    if (Notify) {
        WdfWaitLockAcquire(Fdo->ClassInitLock, NULL);
        if (Fdo->ClassHandle != NULL) {
            BatteryClassStatusNotify(Fdo->ClassHandle);
        }
        WdfWaitLockRelease(Fdo->ClassInitLock);
    }
}

_Use_decl_annotations_
NTSTATUS BatteryQueryTag(PVOID Context, PULONG BatteryTag)
{
    PEXYNOS_BATT_FDO Fdo = (PEXYNOS_BATT_FDO)Context;

    PAGED_CODE();
    WdfWaitLockAcquire(Fdo->StateLock, NULL);
    *BatteryTag = Fdo->BatteryTag;
    WdfWaitLockRelease(Fdo->StateLock);
    return (*BatteryTag == BATTERY_TAG_INVALID) ? STATUS_NO_SUCH_DEVICE : STATUS_SUCCESS;
}

static NTSTATUS CopyString(_In_ PCWSTR Src, _Out_ PVOID *Ret, _Out_ size_t *RetLen)
{
    NTSTATUS Status;

    *Ret    = (PVOID)Src;
    Status  = RtlStringCbLengthW(Src, MAX_BATTERY_STRING_SIZE * sizeof(WCHAR), RetLen);
    *RetLen += sizeof(WCHAR);
    return Status;
}

_Use_decl_annotations_
NTSTATUS BatteryQueryInformation(PVOID Context, ULONG BatteryTag, BATTERY_QUERY_INFORMATION_LEVEL Level,
                                  LONG AtRate, PVOID Buffer, ULONG BufferLength, PULONG ReturnedLength)
{
    PEXYNOS_BATT_FDO Fdo = (PEXYNOS_BATT_FDO)Context;
    ULONG          Value;
    PVOID          Ret    = NULL;
    size_t         RetLen = 0;
    NTSTATUS       Status;

    PAGED_CODE();
    *ReturnedLength = 0;
    WdfWaitLockAcquire(Fdo->StateLock, NULL);
    if ((BatteryTag != Fdo->BatteryTag) || (BatteryTag == BATTERY_TAG_INVALID)) {
        Status = STATUS_NO_SUCH_DEVICE;
        goto End;
    }

    switch (Level) {
    case BatteryInformation:
        Ret    = &Fdo->Info;
        RetLen = sizeof(Fdo->Info);
        Status = STATUS_SUCCESS;
        break;

    case BatteryEstimatedTime:
        /* Seconds of runtime at AtRate (or the current rate) from the remaining energy; unknown unless
           discharging. */
        if (AtRate == 0) {
            AtRate = ((Fdo->Status.PowerState & BATTERY_DISCHARGING) != 0) ? Fdo->Status.Rate : 0;
        }
        if ((AtRate < 0) && (AtRate != (LONG)BATTERY_UNKNOWN_RATE)) {
            Value = (ULONG)(((ULONGLONG)Fdo->Status.Capacity * 3600) / (ULONG)(-AtRate));
        } else {
            Value = BATTERY_UNKNOWN_TIME;
        }
        Ret    = &Value;
        RetLen = sizeof(Value);
        Status = STATUS_SUCCESS;
        break;

    case BatteryTemperature:
        Value  = Fdo->TemperatureDeciK;
        Ret    = &Value;
        RetLen = sizeof(Value);
        Status = STATUS_SUCCESS;
        break;

    case BatteryDeviceName:
        Status = CopyString(EXYNOS_BATT_DEVICE_NAME, &Ret, &RetLen);
        break;

    case BatteryManufactureName:
        Status = CopyString(EXYNOS_BATT_MANUFACTURER, &Ret, &RetLen);
        break;

    case BatterySerialNumber:
        Status = CopyString(EXYNOS_BATT_SERIAL, &Ret, &RetLen);
        break;

    case BatteryUniqueID:
        Status = CopyString(EXYNOS_BATT_UNIQUE_ID, &Ret, &RetLen);
        break;

    case BatteryGranularityInformation:
    case BatteryManufactureDate:
    default:
        Status = STATUS_INVALID_DEVICE_REQUEST;
        break;
    }

    if (NT_SUCCESS(Status)) {
        *ReturnedLength = (ULONG)RetLen;
        if ((Buffer == NULL) || (BufferLength < RetLen)) {
            Status = STATUS_BUFFER_TOO_SMALL;
        } else {
            RtlCopyMemory(Buffer, Ret, RetLen);
        }
    }

End:
    WdfWaitLockRelease(Fdo->StateLock);
    return Status;
}

_Use_decl_annotations_
NTSTATUS BatteryQueryStatus(PVOID Context, ULONG BatteryTag, PBATTERY_STATUS BatteryStatus)
{
    PEXYNOS_BATT_FDO Fdo = (PEXYNOS_BATT_FDO)Context;
    NTSTATUS       Status;

    PAGED_CODE();
    WdfWaitLockAcquire(Fdo->StateLock, NULL);
    if ((BatteryTag != Fdo->BatteryTag) || (BatteryTag == BATTERY_TAG_INVALID)) {
        Status = STATUS_NO_SUCH_DEVICE;
    } else {
        RtlCopyMemory(BatteryStatus, &Fdo->Status, sizeof(BATTERY_STATUS));
        Status = STATUS_SUCCESS;
    }
    WdfWaitLockRelease(Fdo->StateLock);
    return Status;
}

/* Read-only driver: no charge control, no critical bias. */
_Use_decl_annotations_
NTSTATUS BatterySetInformation(PVOID Context, ULONG BatteryTag, BATTERY_SET_INFORMATION_LEVEL Level, PVOID Buffer)
{
    UNREFERENCED_PARAMETER(Context);
    UNREFERENCED_PARAMETER(BatteryTag);
    UNREFERENCED_PARAMETER(Level);
    UNREFERENCED_PARAMETER(Buffer);
    PAGED_CODE();
    return STATUS_NOT_SUPPORTED;
}

/* No hardware alarm: the class driver polls QueryStatus (as with simbatt); we also notify on every change the
   poll sees. */
_Use_decl_annotations_
NTSTATUS BatterySetStatusNotify(PVOID Context, ULONG BatteryTag, PBATTERY_NOTIFY BatteryNotify)
{
    PEXYNOS_BATT_FDO Fdo = (PEXYNOS_BATT_FDO)Context;
    NTSTATUS       Status;

    UNREFERENCED_PARAMETER(BatteryNotify);
    PAGED_CODE();
    WdfWaitLockAcquire(Fdo->StateLock, NULL);
    Status = ((BatteryTag != Fdo->BatteryTag) || (BatteryTag == BATTERY_TAG_INVALID)) ? STATUS_NO_SUCH_DEVICE
                                                                                         : STATUS_NOT_SUPPORTED;
    WdfWaitLockRelease(Fdo->StateLock);
    return Status;
}

_Use_decl_annotations_
NTSTATUS BatteryDisableStatusNotify(PVOID Context)
{
    UNREFERENCED_PARAMETER(Context);
    PAGED_CODE();
    return STATUS_NOT_SUPPORTED;
}
