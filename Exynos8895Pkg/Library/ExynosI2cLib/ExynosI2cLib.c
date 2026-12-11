/** @file
  Polled master transfers on a Samsung high-speed I2C block.

  The register map and the timing arithmetic are from mainline's
  drivers/i2c/busses/i2c-exynos5.c, which carries an explicit exynos8895 variant
  - the formula relating the input clock to the bus clock differs from the
  Exynos 5 and 7 ones, and using the wrong one would put the bus at some other
  speed than intended.

  What that driver has and this does not is a clock. It asks the clock framework
  what the block is fed with; nothing here can, so the timing is programmed for
  an input clock at the top of the plausible range. The error only goes one way:
  a slower real clock makes the bus slower than asked for, and I2C has no lower
  speed limit. See EXYNOS_I2C_ASSUMED_IPCLK.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>

#include <Library/DebugLib.h>
#include <Library/ExynosI2cLib.h>
#include <Library/IoLib.h>
#include <Library/TimerLib.h>

#include <PlatformConfig.h>

//
// What the block is assumed to be clocked at, and what the bus is aimed at.
//
// 200 MHz is the usual peripheral clock on this family. Guessing high is the
// safe direction: at a real 26 MHz the bus would run at about 13 kHz, which is
// slow and works, while guessing low would overrun the bus. Even a real clock
// of twice this would only put the bus at 200 kHz, inside what every chip on
// it supports.
//
#define EXYNOS_I2C_ASSUMED_IPCLK  200000000u
#define EXYNOS_I2C_BUS_HZ         100000u

//
// Register bits, same source as the map in PlatformConfig.h.
//
#define HSI2C_MASTER         BIT3
#define HSI2C_RXCHON         BIT6
#define HSI2C_TXCHON         BIT7
#define HSI2C_SW_RST         BIT31

#define HSI2C_RXFIFO_EN  BIT0
#define HSI2C_TXFIFO_EN  BIT1

#define HSI2C_AUTO_MODE  BIT31

#define HSI2C_READ_WRITE        BIT16
#define HSI2C_STOP_AFTER_TRANS  BIT17
#define HSI2C_MASTER_RUN        BIT31

#define HSI2C_INT_TRANS_DONE   BIT7
#define HSI2C_INT_TRANS_ABORT  BIT8
#define HSI2C_INT_NO_DEV_ACK   BIT9
#define HSI2C_INT_NO_DEV       BIT10
#define HSI2C_INT_TIMEOUT      BIT11

#define HSI2C_INT_ALL  (HSI2C_INT_TRANS_DONE | HSI2C_INT_TRANS_ABORT | \
                        HSI2C_INT_NO_DEV_ACK | HSI2C_INT_NO_DEV | HSI2C_INT_TIMEOUT)

#define HSI2C_TRANS_ABORT  BIT1
#define HSI2C_TRANS_NO_ACK BIT2
#define HSI2C_TRANS_NO_DEV BIT3
#define HSI2C_TRANS_TIMEOUT BIT4

#define HSI2C_TRAILING_COUNT  0xF

#define HSI2C_SLV_ADDR_MAS(_a)  (((_a) & 0x3FF) << 10)

#define HSI2C_RX_FIFO_LEVEL(_v)  (((_v) >> 16) & 0x7F)

//
// How long a single byte transfer is given before it is called dead. Generous
// on purpose: the bus may be running far below the nominal 100 kHz if the input
// clock turned out to be slower than assumed.
//
#define HSI2C_TIMEOUT_US   50000
#define HSI2C_POLL_STEP_US 10

STATIC UINT32  mLastStatus;

/**
  Program the bus timing.

  Verbatim from exynos5_i2c_set_timing's exynos8895 path, with the input clock
  assumed rather than asked for.

  @param[in] Base  MMIO base of the HSI2C block.
**/
STATIC
VOID
SetTiming (
  IN UINT64  Base
  )
{
  UINT32  FilterCycles;
  UINT32  Temp;
  UINT32  Div;
  UINT32  ClkCycle;
  UINT32  ScLow;
  UINT32  ScHigh;
  UINT32  DataSetup;
  UINT32  DataHold;

  //
  // The filter is whatever CONF says it is, and this driver leaves it at zero.
  //
  FilterCycles = (MmioRead32 (Base + HSI2C_CONF) >> 16) & 0x7;

  Temp = (EXYNOS_I2C_ASSUMED_IPCLK / EXYNOS_I2C_BUS_HZ) - (FilterCycles + 3) * 2;
  Div  = Temp / 512;

  ClkCycle = (Temp + ((FilterCycles + 3) % (Div + 1)) * 2) / (Div + 1) - 2;

  //
  // Standard mode splits the cycle 0.535 low to high, and the field is a byte.
  //
  ScLow = (ClkCycle * 535) / 1000;
  if (ScLow > 0xFF) {
    ScLow = 0xFF;
  }

  ScHigh    = ClkCycle - ScLow;
  DataSetup = ScLow / 2;
  DataHold  = ScLow / 2;

  MmioWrite32 (
    Base + HSI2C_TIMING_FS1,
    (ScLow << 24) | (ScLow << 16) | (ScLow << 8)
    );
  MmioWrite32 (
    Base + HSI2C_TIMING_FS2,
    (DataSetup << 24) | (ScLow << 8) | ScHigh
    );
  MmioWrite32 (Base + HSI2C_TIMING_FS3, (Div << 16) | ClkCycle);
  MmioWrite32 (Base + HSI2C_TIMING_SLA, DataHold);

  DEBUG ((
    DEBUG_INFO,
    "%a: div %u, cycle %u, low %u, high %u\n",
    __func__,
    Div,
    ClkCycle,
    ScLow,
    ScHigh
    ));
}

/**
  Bring a bus up as a master.
**/
EFI_STATUS
ExynosI2cInit (
  IN UINT64  Base
  )
{
  STATIC CONST struct {
    UINT64  BusBase;
    UINT64  UsiBase;
    UINT32  UsiConf;
    UINT64  PinBase;
    UINT8   FirstPin;
  } mBusConfig[] = {
    { EXYNOS8895_HSI2C_32_BASE, EXYNOS8895_USI13_BASE, EXYNOS_USI_SW_CONF_UART_I2C1, EXYNOS8895_GPE5_BASE, 6 },
    { EXYNOS8895_HSI2C_30_BASE, EXYNOS8895_USI12_BASE, EXYNOS_USI_SW_CONF_I2C0_1,    EXYNOS8895_GPE4_BASE, 6 },
    { EXYNOS8895_HSI2C_23_BASE, EXYNOS8895_USI9_BASE,  EXYNOS_USI_SW_CONF_I2C0_1,    EXYNOS8895_GPE3_BASE, 0 },
  };
  UINTN   Index;
  UINT32  Val;

  for (Index = 0; Index < ARRAY_SIZE (mBusConfig); Index++) {
    if (Base == mBusConfig[Index].BusBase) {
      UINT32  ConShift = (UINT32)mBusConfig[Index].FirstPin * 4;
      UINT32  PudShift = (UINT32)mBusConfig[Index].FirstPin * 2;
      MmioWrite32 (mBusConfig[Index].UsiBase, mBusConfig[Index].UsiConf);
      Val = MmioRead32 (mBusConfig[Index].PinBase + EXYNOS_GPIO_CON);
      Val = (Val & ~(0xFFU << ConShift)) | (0x22U << ConShift);
      MmioWrite32 (mBusConfig[Index].PinBase + EXYNOS_GPIO_CON, Val);
      Val = MmioRead32 (mBusConfig[Index].PinBase + EXYNOS_GPIO_PUD);
      MmioWrite32 (mBusConfig[Index].PinBase + EXYNOS_GPIO_PUD, Val & ~(0xFU << PudShift));
      break;
    }
  }

  //
  // Reset first: the block was found holding nothing but zeroes, which is not a
  // state any transfer should be started from.
  //
  MmioWrite32 (Base + HSI2C_CTL, HSI2C_SW_RST);
  MicroSecondDelay (100);
  MmioWrite32 (Base + HSI2C_CTL, 0);

  MmioWrite32 (Base + HSI2C_CONF, 0);
  MmioWrite32 (Base + HSI2C_TIMEOUT, 0);
  SetTiming (Base);

  MmioWrite32 (Base + HSI2C_TRAILIG_CTL, HSI2C_TRAILING_COUNT);
  MmioWrite32 (Base + HSI2C_CTL, HSI2C_MASTER);

  //
  // Automatic mode drives the address and the stop condition itself, which is
  // what makes a transfer here three register writes and a poll.
  //
  MmioWrite32 (Base + HSI2C_CONF, HSI2C_AUTO_MODE);

  // Enable the controller's completion/error events even in polling mode.
  // The downstream driver also enables TRANSFER_DONE in its polling path.
  // This does not enable the source in the GIC or unmask CPU interrupts.
  MmioWrite32 (Base + HSI2C_INT_ENABLE, HSI2C_INT_ALL);
  MmioWrite32 (Base + HSI2C_INT_STATUS, HSI2C_INT_ALL);

  if ((MmioRead32 (Base + HSI2C_CTL) & HSI2C_MASTER) == 0) {
    DEBUG ((DEBUG_ERROR, "%a: the controller did not take master mode\n", __func__));
    return EFI_DEVICE_ERROR;
  }

  return EFI_SUCCESS;
}

/**
  Wait for the controller to finish, and say how it went.

  @param[in] Base  MMIO base of the HSI2C block.

  @retval EFI_SUCCESS       The transfer completed.
  @retval EFI_NO_RESPONSE   Nothing acknowledged the address.
  @retval EFI_DEVICE_ERROR  The transfer aborted.
  @retval EFI_TIMEOUT       It never finished.
**/
STATIC
EFI_STATUS
WaitForTransfer (
  IN UINT64  Base
  )
{
  UINTN   Elapsed;
  UINT32  Status;
  UINT32  TransferStatus;
  EFI_STATUS Result;

  for (Elapsed = 0; Elapsed < HSI2C_TIMEOUT_US; Elapsed += HSI2C_POLL_STEP_US) {
    Status = MmioRead32 (Base + HSI2C_INT_STATUS);

    if ((Status & HSI2C_INT_ALL) != 0) {
      mLastStatus = Status;
      MmioWrite32 (Base + HSI2C_INT_STATUS, Status);

      // Samsung's controller exposes detailed errors in TRANS_STATUS.
      // INT_STATUS event bits alone do not distinguish all board variants.
      TransferStatus = MmioRead32 (Base + HSI2C_TRANS_STATUS);
      Result = EFI_SUCCESS;
      if ((Status & (HSI2C_INT_ALL & ~HSI2C_INT_TRANS_DONE)) != 0) {
        if ((TransferStatus & (HSI2C_TRANS_NO_DEV | HSI2C_TRANS_NO_ACK)) != 0) {
          Result = EFI_NO_RESPONSE;
        } else if ((TransferStatus & HSI2C_TRANS_TIMEOUT) != 0) {
          Result = EFI_TIMEOUT;
        } else {
          Result = EFI_DEVICE_ERROR;
        }
      }

      if (EFI_ERROR (Result)) {
        // A failed automatic transaction can leave the bus master wedged.
        // Reset before the next address, as the downstream driver does.
        ExynosI2cInit (Base);
        return Result;
      }

      return EFI_SUCCESS;
    }

    MicroSecondDelay (HSI2C_POLL_STEP_US);
  }

  mLastStatus = MmioRead32 (Base + HSI2C_INT_STATUS);
  DEBUG ((DEBUG_WARN, "%a: base %lx timeout: INT=%08x TRANS=%08x AUTO=%08x FIFO=%08x\n",
          __func__, Base, mLastStatus, MmioRead32 (Base + HSI2C_TRANS_STATUS),
          MmioRead32 (Base + HSI2C_AUTO_CONF), MmioRead32 (Base + HSI2C_FIFO_STATUS)));
  ExynosI2cInit (Base);
  return EFI_TIMEOUT;
}

/**
  Run one message.

  @param[in]     Base          MMIO base of the HSI2C block.
  @param[in]     SlaveAddress  Seven-bit address of the chip.
  @param[in]     Read          TRUE to read, FALSE to write.
  @param[in]     Stop          TRUE to finish with a stop condition.
  @param[in,out] Data          The byte to send, or where to put the one read.

  @return  As for WaitForTransfer.
**/
STATIC
EFI_STATUS
TransferBuffer (
  IN     UINT64   Base,
  IN     UINT8    SlaveAddress,
  IN     BOOLEAN  Read,
  IN     BOOLEAN  Stop,
  IN OUT UINT8    *Data,
  IN     UINTN    Length
  )
{
  EFI_STATUS  Status;
  UINT32      Control;
  UINT32      AutoConf;
  UINTN       Index;

  if ((Data == NULL) || (Length == 0) || (Length > 16) || (SlaveAddress > 0x7F)) {
    return EFI_INVALID_PARAMETER;
  }

  MmioWrite32 (Base + HSI2C_INT_STATUS, HSI2C_INT_ALL);
  MmioWrite32 (Base + HSI2C_ADDR, HSI2C_SLV_ADDR_MAS (SlaveAddress));
  MmioWrite32 (Base + HSI2C_FIFO_CTL, HSI2C_RXFIFO_EN | HSI2C_TXFIFO_EN);

  Control  = MmioRead32 (Base + HSI2C_CTL);
  Control &= ~(UINT32)(HSI2C_TXCHON | HSI2C_RXCHON);
  Control |= Read ? HSI2C_RXCHON : HSI2C_TXCHON;
  MmioWrite32 (Base + HSI2C_CTL, Control);

  //
  // The byte goes into the FIFO before the transfer is let go, so nothing has
  // to be fed to it while it runs.
  //
  if (!Read) {
    for (Index = 0; Index < Length; Index++) {
      MmioWrite32 (Base + HSI2C_TX_DATA, Data[Index]);
    }
  }

  AutoConf = (UINT32)Length | HSI2C_MASTER_RUN;
  if (Read) {
    AutoConf |= HSI2C_READ_WRITE;
  }

  if (Stop) {
    AutoConf |= HSI2C_STOP_AFTER_TRANS;
  }

  MmioWrite32 (Base + HSI2C_AUTO_CONF, AutoConf);

  Status = WaitForTransfer (Base);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  if (Read) {
    if (HSI2C_RX_FIFO_LEVEL (MmioRead32 (Base + HSI2C_FIFO_STATUS)) < Length) {
      return EFI_DEVICE_ERROR;
    }

    for (Index = 0; Index < Length; Index++) {
      Data[Index] = (UINT8)MmioRead32 (Base + HSI2C_RX_DATA);
    }
  }

  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
Transfer (
  IN UINT64 Base,
  IN UINT8 SlaveAddress,
  IN BOOLEAN Read,
  IN BOOLEAN Stop,
  IN OUT UINT8 *Data
  )
{
  return TransferBuffer (Base, SlaveAddress, Read, Stop, Data, 1);
}

/**
  Read 1..16 bytes atomically at an 8-bit register index.
**/
EFI_STATUS
ExynosI2cRead8Block (
  IN  UINT64  Base,
  IN  UINT8   SlaveAddress,
  IN  UINT8   Register,
  OUT UINT8   *Data,
  IN  UINTN   Length
  )
{
  EFI_STATUS  Status;
  UINT8       Index;

  if ((Data == NULL) || (Length == 0) || (Length > 16) || (SlaveAddress > 0x7F)) {
    return EFI_INVALID_PARAMETER;
  }

  Index  = Register;
  Status = TransferBuffer (Base, SlaveAddress, FALSE, FALSE, &Index, 1);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  return TransferBuffer (Base, SlaveAddress, TRUE, TRUE, Data, Length);
}

/**
  Read one byte from a register of a chip on the bus.
**/
EFI_STATUS
ExynosI2cRead8 (
  IN  UINT64  Base,
  IN  UINT8   SlaveAddress,
  IN  UINT8   Register,
  OUT UINT8   *Value
  )
{
  return ExynosI2cRead8Block (Base, SlaveAddress, Register, Value, 1);
}

/** Read up to sixteen bytes with a big-endian 16-bit register index. */
EFI_STATUS
ExynosI2cRead16Block (
  IN UINT64 Base,
  IN UINT8 SlaveAddress,
  IN UINT16 Register,
  OUT UINT8 *Data,
  IN UINTN Length
  )
{
  EFI_STATUS Status;
  UINT8 Index[2];

  if ((Data == NULL) || (Length == 0) || (Length > 16) || (SlaveAddress > 0x7F)) {
    return EFI_INVALID_PARAMETER;
  }

  Index[0] = (UINT8)(Register >> 8);
  Index[1] = (UINT8)Register;
  Status = TransferBuffer (Base, SlaveAddress, FALSE, FALSE, Index, 2);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  return TransferBuffer (Base, SlaveAddress, TRUE, TRUE, Data, Length);
}

EFI_STATUS
ExynosI2cRead16 (
  IN UINT64 Base,
  IN UINT8 SlaveAddress,
  IN UINT16 Register,
  OUT UINT8 *Value
  )
{
  return ExynosI2cRead16Block (Base, SlaveAddress, Register, Value, 1);
}

/** Write up to fourteen bytes, following a two-byte register index. */
EFI_STATUS
ExynosI2cWrite16Block (
  IN UINT64 Base,
  IN UINT8 SlaveAddress,
  IN UINT16 Register,
  IN CONST UINT8 *Data,
  IN UINTN Length
  )
{
  UINT8 Message[16];
  UINTN Index;

  if ((Data == NULL) || (Length == 0) || (Length > 14) || (SlaveAddress > 0x7F)) {
    return EFI_INVALID_PARAMETER;
  }

  Message[0] = (UINT8)(Register >> 8);
  Message[1] = (UINT8)Register;
  for (Index = 0; Index < Length; Index++) {
    Message[Index + 2] = Data[Index];
  }

  return TransferBuffer (Base, SlaveAddress, FALSE, TRUE, Message, Length + 2);
}

/** Write 1..15 bytes after an 8-bit register index. */
EFI_STATUS
ExynosI2cWrite8Block (
  IN UINT64       Base,
  IN UINT8        SlaveAddress,
  IN UINT8        Register,
  IN CONST UINT8  *Data,
  IN UINTN        Length
  )
{
  UINT8  Message[16];
  UINTN  Index;

  if ((Data == NULL) || (Length == 0) || (Length > 15) || (SlaveAddress > 0x7F)) {
    return EFI_INVALID_PARAMETER;
  }

  Message[0] = Register;
  for (Index = 0; Index < Length; Index++) {
    Message[Index + 1] = Data[Index];
  }

  return TransferBuffer (Base, SlaveAddress, FALSE, TRUE, Message, Length + 1);
}

/** Write a bare 1-byte command with no payload. */
EFI_STATUS
ExynosI2cWrite8Cmd (
  IN UINT64  Base,
  IN UINT8   SlaveAddress,
  IN UINT8   Command
  )
{
  UINT8  Message;

  Message = Command;
  return TransferBuffer (Base, SlaveAddress, FALSE, TRUE, &Message, 1);
}

EFI_STATUS
ExynosI2cWrite8 (
  IN UINT64 Base,
  IN UINT8 SlaveAddress,
  IN UINT8 Register,
  IN UINT8 Value
  )
{
  return ExynosI2cWrite8Block (Base, SlaveAddress, Register, &Value, 1);
}

/**
  Probe whether a slave device answers on the bus.
**/
EFI_STATUS
ExynosI2cProbe (
  IN UINT64  Base,
  IN UINT8   SlaveAddress
  )
{
  UINT8  Dummy;

  return Transfer (Base, SlaveAddress, TRUE, TRUE, &Dummy);
}

/**
  The controller status left over from the last transfer.
**/
UINT32
ExynosI2cLastStatus (
  VOID
  )
{
  return mLastStatus;
}
