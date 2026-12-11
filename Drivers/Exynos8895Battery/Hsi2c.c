// SPDX-License-Identifier: BSD-2-Clause-Patent
// Polled HSI2C transfers follow ExynosI2cLib and do not modify any PMIC registers.
#include "Exynos8895Battery.h"

#define I2C_CTL          0x00
#define I2C_FIFO_CTL     0x04
#define I2C_TRAILING     0x08
#define I2C_INT_ENABLE   0x20
#define I2C_INT_STATUS   0x24
#define I2C_FIFO_STATUS  0x30
#define I2C_TX           0x34
#define I2C_RX           0x38
#define I2C_CONF         0x40
#define I2C_AUTO         0x44
#define I2C_TIMEOUT      0x48
#define I2C_TIMING_FS1   0x60
#define I2C_TIMING_FS2   0x64
#define I2C_TIMING_FS3   0x68
#define I2C_TIMING_SLA   0x6c
#define I2C_ADDRESS      0x70

#define I2C_DONE         (1u << 7)
#define I2C_ERRORS       0xf00u
#define I2C_EVENTS       (I2C_DONE | I2C_ERRORS)
#define I2C_START        (1u << 31)
#define I2C_STOP         (1u << 17)
#define I2C_READ         (1u << 16)
#define I2C_MASTER       (1u << 3)
#define I2C_TX_ENABLE    (1u << 7)
#define I2C_RX_ENABLE    (1u << 6)

static ULONG Read(PEXYNOS_BATT_FDO Fdo, ULONG Register)
{
    return READ_REGISTER_ULONG((volatile ULONG *)(Fdo->I2c + Register));
}

static VOID Write(PEXYNOS_BATT_FDO Fdo, ULONG Register, ULONG Value)
{
    WRITE_REGISTER_ULONG((volatile ULONG *)(Fdo->I2c + Register), Value);
}

VOID ExynosBatteryHsi2cBusInit(PEXYNOS_BATT_FDO Fdo)
{
    Write(Fdo, I2C_CTL, 1u << 31);
    KeStallExecutionProcessor(100);
    Write(Fdo, I2C_CTL, 0);
    Write(Fdo, I2C_CONF, 0);
    Write(Fdo, I2C_TIMEOUT, 0);

    // The same conservative 100 kHz timing at 200 MHz as ExynosI2cLib.
    Write(Fdo, I2C_TIMING_FS1, 0xffffff00u);
    Write(Fdo, I2C_TIMING_FS2, 0x7f00fff3u);
    Write(Fdo, I2C_TIMING_FS3, 0x000301f2u);
    Write(Fdo, I2C_TIMING_SLA, 127);
    Write(Fdo, I2C_TRAILING, 15);
    Write(Fdo, I2C_CTL, I2C_MASTER);
    Write(Fdo, I2C_CONF, 1u << 31);
    Write(Fdo, I2C_INT_STATUS, I2C_EVENTS);
    Write(Fdo, I2C_INT_ENABLE, I2C_EVENTS);
    Fdo->BusReady = TRUE;
}

VOID ExynosBatteryHsi2cBusRelease(PEXYNOS_BATT_FDO Fdo)
{
    Fdo->BusReady = FALSE;
    Write(Fdo, I2C_INT_ENABLE, 0);
    Write(Fdo, I2C_INT_STATUS, I2C_EVENTS);
    Write(Fdo, I2C_CTL, I2C_MASTER);
}

static NTSTATUS WaitForTransfer(PEXYNOS_BATT_FDO Fdo)
{
    for (ULONG Attempt = 0; Attempt < 5000; Attempt++) {
        ULONG Status = Read(Fdo, I2C_INT_STATUS) & I2C_EVENTS;
        if (Status != 0) {
            Write(Fdo, I2C_INT_STATUS, Status);
            return (Status & I2C_ERRORS) ? STATUS_DEVICE_DATA_ERROR : STATUS_SUCCESS;
        }
        KeStallExecutionProcessor(10);
    }
    return STATUS_IO_TIMEOUT;
}

NTSTATUS BatteryReadRegister(PEXYNOS_BATT_FDO Fdo, UCHAR Slave, UCHAR Register, BOOLEAN Word, PUSHORT Value)
{
    if (!Fdo->BusReady)
        return STATUS_DEVICE_NOT_READY;

    Write(Fdo, I2C_ADDRESS, (ULONG)Slave << 10);
    Write(Fdo, I2C_FIFO_CTL, 3);
    Write(Fdo, I2C_INT_STATUS, I2C_EVENTS);
    Write(Fdo, I2C_CTL, I2C_MASTER | I2C_TX_ENABLE);
    Write(Fdo, I2C_TX, Register);
    Write(Fdo, I2C_AUTO, I2C_START | 1);

    NTSTATUS Status = WaitForTransfer(Fdo);
    if (NT_SUCCESS(Status)) {
        ULONG Length = Word ? 2 : 1;
        Write(Fdo, I2C_CTL, I2C_MASTER | I2C_RX_ENABLE);
        Write(Fdo, I2C_AUTO, I2C_START | I2C_STOP | I2C_READ | Length);
        Status = WaitForTransfer(Fdo);
        if (NT_SUCCESS(Status)) {
            if (((Read(Fdo, I2C_FIFO_STATUS) >> 16) & 0x7f) >= Length) {
                *Value = (UCHAR)Read(Fdo, I2C_RX);
                if (Word)
                    *Value |= (USHORT)((UCHAR)Read(Fdo, I2C_RX) << 8);
                return STATUS_SUCCESS;
            }
            Status = STATUS_DEVICE_DATA_ERROR;
        }
    }

    ExynosBatteryHsi2cBusInit(Fdo);
    return Status;
}

NTSTATUS BatteryWriteRegister(PEXYNOS_BATT_FDO Fdo, UCHAR Slave, UCHAR Register, UCHAR Value)
{
    if (!Fdo->BusReady)
        return STATUS_DEVICE_NOT_READY;

    Write(Fdo, I2C_ADDRESS, (ULONG)Slave << 10);
    Write(Fdo, I2C_FIFO_CTL, 3);
    Write(Fdo, I2C_INT_STATUS, I2C_EVENTS);
    Write(Fdo, I2C_CTL, I2C_MASTER | I2C_TX_ENABLE);
    Write(Fdo, I2C_TX, Register);
    Write(Fdo, I2C_TX, Value);
    Write(Fdo, I2C_AUTO, I2C_START | I2C_STOP | 2);

    NTSTATUS Status = WaitForTransfer(Fdo);
    if (!NT_SUCCESS(Status))
        ExynosBatteryHsi2cBusInit(Fdo);
    return Status;
}
