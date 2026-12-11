/** @file
  Polled master transfers on a Samsung high-speed I2C block.

  Enough of the controller to read and write a byte in a register of a chip on
  the bus, which is all the firmware needs: the MUIC that decides whether the
  USB connector carries anything is behind one of these, and so is the PMIC.

  No interrupts and no protocol instance - a handful of single-byte transfers at
  boot does not justify either.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#ifndef EXYNOS_I2C_LIB_H_
#define EXYNOS_I2C_LIB_H_

/**
  Bring a bus up as a master.

  Resets the controller, programs the bus timing and puts it in the automatic
  mode the transfers below assume. Safe to call again on a bus already running.

  @param[in] Base  MMIO base of the HSI2C block.

  @retval EFI_SUCCESS  The controller is ready.
  @retval EFI_DEVICE_ERROR  It did not come out of reset.
**/
EFI_STATUS
ExynosI2cInit (
  IN UINT64  Base
  );

/**
  Read one byte from a register of a chip on the bus.

  @param[in]  Base           MMIO base of the HSI2C block.
  @param[in]  SlaveAddress   Seven-bit address of the chip.
  @param[in]  Register       Register index within it.
  @param[out] Value          What it held.

  @retval EFI_SUCCESS    The chip answered.
  @retval EFI_NO_RESPONSE  Nothing acknowledged that address.
  @retval EFI_TIMEOUT    The controller never finished the transfer.
  @retval EFI_DEVICE_ERROR  The transfer was aborted.
**/
EFI_STATUS
ExynosI2cRead8 (
  IN  UINT64  Base,
  IN  UINT8   SlaveAddress,
  IN  UINT8   Register,
  OUT UINT8   *Value
  );

/**
  Write one byte to a register of a chip on the bus.

  @param[in] Base          MMIO base of the HSI2C block.
  @param[in] SlaveAddress  Seven-bit address of the chip.
  @param[in] Register      Register index within it.
  @param[in] Value         What to put there.

  @retval EFI_SUCCESS  The chip acknowledged.
  @retval others       As for ExynosI2cRead8.
**/
EFI_STATUS
ExynosI2cWrite8 (
  IN UINT64  Base,
  IN UINT8   SlaveAddress,
  IN UINT8   Register,
  IN UINT8   Value
  );

/**
  The controller status left over from the last transfer.

  For reporting when a transfer fails and the reason matters more than the
  return code: bit 10 is "nothing at that address", bit 9 "addressed but did not
  acknowledge", bit 11 the controller's own timeout.

  @return  Contents of INT_STATUS as of the end of the last transfer.
**/
UINT32
ExynosI2cLastStatus (
  VOID
  );

/**
  Probe whether a slave device answers on the bus.

  @param[in] Base          MMIO base of the HSI2C block.
  @param[in] SlaveAddress  Seven-bit address of the chip.

  @retval EFI_SUCCESS      The chip acknowledged.
  @retval others           EFI_NO_RESPONSE, EFI_TIMEOUT, etc.
**/
EFI_STATUS
ExynosI2cProbe (
  IN UINT64  Base,
  IN UINT8   SlaveAddress
  );

/**
  Read one byte at a 16-bit register address (high index byte first).
  Used by S2MM005; this is a combined write-index/read transfer with repeated
  START, not two independent transactions. Status values match ExynosI2cRead8.
**/
EFI_STATUS
ExynosI2cRead16 (
  IN UINT64  Base,
  IN UINT8   SlaveAddress,
  IN UINT16  Register,
  OUT UINT8  *Value
  );

/** Read 1..16 bytes atomically at a high-byte-first 16-bit register index. */
EFI_STATUS
ExynosI2cRead16Block (
  IN UINT64 Base,
  IN UINT8 SlaveAddress,
  IN UINT16 Register,
  OUT UINT8 *Data,
  IN UINTN Length
  );

/** Write 1..14 bytes after a high-byte-first 16-bit register index. */
EFI_STATUS
ExynosI2cWrite16Block (
  IN UINT64 Base,
  IN UINT8 SlaveAddress,
  IN UINT16 Register,
  IN CONST UINT8 *Data,
  IN UINTN Length
  );

/** Read 1..16 bytes atomically at an 8-bit register index. */
EFI_STATUS
ExynosI2cRead8Block (
  IN  UINT64  Base,
  IN  UINT8   SlaveAddress,
  IN  UINT8   Register,
  OUT UINT8   *Data,
  IN  UINTN   Length
  );

/** Write 1..15 bytes after an 8-bit register index. */
EFI_STATUS
ExynosI2cWrite8Block (
  IN UINT64       Base,
  IN UINT8        SlaveAddress,
  IN UINT8        Register,
  IN CONST UINT8  *Data,
  IN UINTN        Length
  );

/** Write a bare 1-byte command with no payload (used by sec_ts commands). */
EFI_STATUS
ExynosI2cWrite8Cmd (
  IN UINT64  Base,
  IN UINT8   SlaveAddress,
  IN UINT8   Command
  );

#endif // EXYNOS_I2C_LIB_H_
