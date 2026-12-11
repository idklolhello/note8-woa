/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Derived from exynos-woa S10eBattery (Copyright (c) 2026, exynos9810-woa contributors).
 * Portions from Microsoft Windows-driver-samples/simbatt. See LICENSE.Microsoft.
 */

#pragma once

#include <ntddk.h>
#include <wdf.h>
#include <batclass.h>
#include <wmistr.h>
#include <wmilib.h>
#include <ntstrsafe.h>

#define EXYNOS_HSI2C32_BASE 0x10970000ULL
#define EXYNOS_HSI2C32_SIZE 0x1000u
#define EXYNOS_BATT_NOMINAL_MV 3850u
#define EXYNOS_BATT_POLL_MS 5000
#define EXYNOS_LED_STEP_MS  40

typedef struct _EXYNOS_BATT_READING {
    ULONG SocTenths;
    ULONG VcellMv;
    LONG AvgCurrentMa;
    LONG TempMilliC;
    ULONG FullCapMah;
    ULONG DesignCapMah;
    BOOLEAN OnLine;
    BOOLEAN Charging;
} EXYNOS_BATT_READING, *PEXYNOS_BATT_READING;

typedef struct _EXYNOS_BATT_GLOBAL {
    UNICODE_STRING RegistryPath;
} EXYNOS_BATT_GLOBAL, *PEXYNOS_BATT_GLOBAL;

typedef struct _EXYNOS_BATT_FDO {
    WDFDEVICE           Device;

    /* MMIO (PrepareHardware / ReleaseHardware) */
    volatile UCHAR     *I2c;

    /* bus (BusLock) */
    WDFWAITLOCK         BusLock;
    BOOLEAN             BusReady;

    /* polling */
    WDFTIMER            PollTimer;
    WDFWORKITEM         PollWork;
    ULONG               PollOk;
    ULONG               PollFail;
    NTSTATUS            LastPollStatus;

    /* MAX77865 RGB notification LED rainbow state */
    WDFTIMER            LedTimer;
    WDFWORKITEM         LedWork;
    ULONG               LedHue;
    BOOLEAN             LedEnabled;
    volatile LONG       LedSuppressed;
    PVOID               DisplayNotifyHandle;

    /* battery class registration (ClassInitLock) */
    WDFWAITLOCK         ClassInitLock;
    PVOID               ClassHandle;
    WMILIB_CONTEXT      WmiLibContext;

    /* reported state (StateLock) */
    WDFWAITLOCK         StateLock;
    ULONG               BatteryTag;          /* BATTERY_TAG_INVALID until a reading succeeded */
    ULONG               NextTag;
    EXYNOS_BATT_READING   Last;                /* last good reading */
    BATTERY_INFORMATION Info;
    BATTERY_STATUS      Status;
    ULONG               TemperatureDeciK;

} EXYNOS_BATT_FDO, *PEXYNOS_BATT_FDO;


WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(EXYNOS_BATT_GLOBAL, BatteryGetGlobal);
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(EXYNOS_BATT_FDO, BatteryGetFdo);

#define BatteryPrint(Level, Fmt, ...) \
    DbgPrintEx(DPFLTR_IHVDRIVER_ID, (Level), "Exynos8895Battery: " Fmt, __VA_ARGS__)

VOID     ExynosBatteryHsi2cBusInit(_Inout_ PEXYNOS_BATT_FDO Fdo);
VOID     ExynosBatteryHsi2cBusRelease(_Inout_ PEXYNOS_BATT_FDO Fdo);
NTSTATUS ExynosBatteryMax77865Read(_Inout_ PEXYNOS_BATT_FDO Fdo, _Out_ PEXYNOS_BATT_READING Reading);
VOID     ExynosBatteryLedInit(_Inout_ PEXYNOS_BATT_FDO Fdo);
VOID     ExynosBatteryLedStep(_Inout_ PEXYNOS_BATT_FDO Fdo);
VOID     ExynosBatteryLedOff(_Inout_ PEXYNOS_BATT_FDO Fdo);

/* Miniclass.c */
VOID     BatteryPoll(_In_ WDFDEVICE Device);
VOID     BatteryInitState(_Inout_ PEXYNOS_BATT_FDO Fdo);
BCLASS_QUERY_TAG_CALLBACK             BatteryQueryTag;
BCLASS_QUERY_INFORMATION_CALLBACK     BatteryQueryInformation;
BCLASS_SET_INFORMATION_CALLBACK       BatterySetInformation;
BCLASS_QUERY_STATUS_CALLBACK          BatteryQueryStatus;
BCLASS_SET_STATUS_NOTIFY_CALLBACK     BatterySetStatusNotify;
BCLASS_DISABLE_STATUS_NOTIFY_CALLBACK BatteryDisableStatusNotify;

NTSTATUS BatteryReadRegister(PEXYNOS_BATT_FDO Fdo, UCHAR Slave, UCHAR Register, BOOLEAN Word, PUSHORT Value);
NTSTATUS BatteryWriteRegister(PEXYNOS_BATT_FDO Fdo, UCHAR Slave, UCHAR Register, UCHAR Value);
