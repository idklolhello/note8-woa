// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "Exynos8895Battery.h"

// dreamlte rev06 fuelgauge,fg_resistor = 1. Register units follow Samsung's MAX77865 driver.
#define FG_SLAVE            0x36
#define PMIC_SLAVE          0x66
#define CHARGER_SLAVE       0x69
#define PMIC_REG_LEDEN      0x30
#define PMIC_REG_LED1BRT    0x32
#define PMIC_REG_LED2BRT    0x33
#define PMIC_REG_LED3BRT    0x34
#define PMIC_LEDEN_RGB_ON   0x54 /* Constant-current on for LED1(R), LED2(G), LED3(B) */
#define FG_STATUS           0x00
#define FG_SOC              0x06
#define FG_TEMPERATURE      0x08
#define FG_VCELL            0x09
#define FG_CURRENT_AVG      0x0b
#define FG_CAPACITY_DESIGN  0x18
#define FG_CAPACITY_FULL    0x35
#define CHARGER_INPUT_OK    0xb2
#define CHARGER_DETAILS     0xb4
#define CHARGER_MODE        0xb7

NTSTATUS ExynosBatteryMax77865Read(PEXYNOS_BATT_FDO Fdo, PEXYNOS_BATT_READING Reading)
{
    const UCHAR Registers[] = {
        FG_STATUS, FG_SOC, FG_TEMPERATURE, FG_VCELL,
        FG_CURRENT_AVG, FG_CAPACITY_DESIGN, FG_CAPACITY_FULL
    };
    USHORT Values[RTL_NUMBER_OF(Registers)];
    USHORT Input, Details, Mode;

    RtlZeroMemory(Reading, sizeof(*Reading));
    for (ULONG Index = 0; Index < RTL_NUMBER_OF(Registers); Index++) {
        NTSTATUS Status = BatteryReadRegister(Fdo, FG_SLAVE, Registers[Index], TRUE, &Values[Index]);
        if (!NT_SUCCESS(Status))
            return Status;
    }
    if ((Values[0] & 8) != 0)
        return STATUS_NO_MEDIA_IN_DEVICE;

    Reading->SocTenths = min((ULONG)Values[1] * 10 / 256, 1000u);
    Reading->TempMilliC = (LONG)(SHORT)Values[2] * 1000 / 256;
    Reading->VcellMv = (ULONG)Values[3] * 5 / 64;
    Reading->AvgCurrentMa = (LONG)(SHORT)Values[4] * 15625 / 100000;
    Reading->DesignCapMah = Values[5] / 2;
    Reading->FullCapMah = Values[6] / 2;
    if (Reading->VcellMv < 2500 || Reading->VcellMv > 5000 ||
        Reading->TempMilliC < -40000 || Reading->TempMilliC > 100000 ||
        Reading->DesignCapMah < 1000 || Reading->DesignCapMah > 5000)
        return STATUS_DEVICE_DATA_ERROR;

    NTSTATUS Status = BatteryReadRegister(Fdo, CHARGER_SLAVE, CHARGER_INPUT_OK, FALSE, &Input);
    if (NT_SUCCESS(Status))
        Status = BatteryReadRegister(Fdo, CHARGER_SLAVE, CHARGER_DETAILS, FALSE, &Details);
    if (NT_SUCCESS(Status))
        Status = BatteryReadRegister(Fdo, CHARGER_SLAVE, CHARGER_MODE, FALSE, &Mode);
    if (!NT_SUCCESS(Status))
        return Status;

    // Ignore the wired input indication when MAX77865 is itself driving VBUS.
    Reading->OnLine = (Input & 0x20) != 0 || ((Input & 0x40) != 0 && (Mode & 8) == 0);
    Reading->Charging = Reading->OnLine && (Details & 0xf) <= 2;
    return STATUS_SUCCESS;
}

static VOID HueToBalancedRgb(_In_ ULONG HueDeg, _Out_ PUCHAR OutR, _Out_ PUCHAR OutG, _Out_ PUCHAR OutB)
{
    ULONG h = HueDeg % 360u;
    ULONG region = h / 60u;
    ULONG rem = ((h % 60u) * 255u) / 60u;
    ULONG r = 0, g = 0, b = 0;

    switch (region) {
    case 0: r = 255u; g = rem;        b = 0u;         break;
    case 1: r = 255u - rem; g = 255u; b = 0u;         break;
    case 2: r = 0u;   g = 255u;       b = rem;        break;
    case 3: r = 0u;   g = 255u - rem; b = 255u;       break;
    case 4: r = rem;  g = 0u;         b = 255u;       break;
    default:r = 255u; g = 0u;         b = 255u - rem; break;
    }

    /* Scale per Galaxy S8 svcled diode efficiency (750:70:150) so hues stay rich and vivid. */
    *OutR = (UCHAR)((r * 180u) / 255u);
    *OutG = (UCHAR)((g * 18u) / 255u);
    *OutB = (UCHAR)((b * 36u) / 255u);
}

VOID ExynosBatteryLedInit(_Inout_ PEXYNOS_BATT_FDO Fdo)
{
    UCHAR r, g, b;

    HueToBalancedRgb(Fdo->LedHue, &r, &g, &b);
    WdfWaitLockAcquire(Fdo->BusLock, NULL);
    if (Fdo->BusReady) {
        if (NT_SUCCESS(BatteryWriteRegister(Fdo, PMIC_SLAVE, PMIC_REG_LED1BRT, r)) &&
            NT_SUCCESS(BatteryWriteRegister(Fdo, PMIC_SLAVE, PMIC_REG_LED2BRT, g)) &&
            NT_SUCCESS(BatteryWriteRegister(Fdo, PMIC_SLAVE, PMIC_REG_LED3BRT, b)) &&
            NT_SUCCESS(BatteryWriteRegister(Fdo, PMIC_SLAVE, PMIC_REG_LEDEN, PMIC_LEDEN_RGB_ON))) {
            Fdo->LedEnabled = TRUE;
        }
    }
    WdfWaitLockRelease(Fdo->BusLock);
}

VOID ExynosBatteryLedStep(_Inout_ PEXYNOS_BATT_FDO Fdo)
{
    UCHAR r, g, b;

    if (InterlockedCompareExchange(&Fdo->LedSuppressed, 0, 0) != 0)
        return;

    Fdo->LedHue = (Fdo->LedHue + 3u) % 360u;
    HueToBalancedRgb(Fdo->LedHue, &r, &g, &b);

    WdfWaitLockAcquire(Fdo->BusLock, NULL);
    if (Fdo->BusReady) {
        NTSTATUS st = BatteryWriteRegister(Fdo, PMIC_SLAVE, PMIC_REG_LED1BRT, r);
        if (NT_SUCCESS(st))
            st = BatteryWriteRegister(Fdo, PMIC_SLAVE, PMIC_REG_LED2BRT, g);
        if (NT_SUCCESS(st))
            st = BatteryWriteRegister(Fdo, PMIC_SLAVE, PMIC_REG_LED3BRT, b);
        if (NT_SUCCESS(st) && !Fdo->LedEnabled) {
            st = BatteryWriteRegister(Fdo, PMIC_SLAVE, PMIC_REG_LEDEN, PMIC_LEDEN_RGB_ON);
            if (NT_SUCCESS(st))
                Fdo->LedEnabled = TRUE;
        }
    }
    WdfWaitLockRelease(Fdo->BusLock);
}

VOID ExynosBatteryLedOff(_Inout_ PEXYNOS_BATT_FDO Fdo)
{
    WdfWaitLockAcquire(Fdo->BusLock, NULL);
    if (Fdo->BusReady) {
        (VOID)BatteryWriteRegister(Fdo, PMIC_SLAVE, PMIC_REG_LEDEN, 0x00);
        (VOID)BatteryWriteRegister(Fdo, PMIC_SLAVE, PMIC_REG_LED1BRT, 0x00);
        (VOID)BatteryWriteRegister(Fdo, PMIC_SLAVE, PMIC_REG_LED2BRT, 0x00);
        (VOID)BatteryWriteRegister(Fdo, PMIC_SLAVE, PMIC_REG_LED3BRT, 0x00);
    }
    Fdo->LedEnabled = FALSE;
    WdfWaitLockRelease(Fdo->BusLock);
}
