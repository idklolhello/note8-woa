/** @file
  SerialPortLib for the Samsung Exynos 8895 debug UART (UART_DBG @ 0x10430000).

  sboot configures pinmux, clocks and baud rate before it hands control over,
  and re-initialising the UART from UEFI would cost us the log lines emitted
  between reset and our entry point. This driver therefore leaves the
  configuration registers alone and only moves bytes.

  Output is reachable on the USB connector through a UART jig (619 kOhm on the
  ID pin), 115200 8N1.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Base.h>
#include <Library/IoLib.h>
#include <Library/SerialPortLib.h>

#include <PlatformConfig.h>

#define UART_BASE  EXYNOS8895_UART_DBG_BASE

//
// exynos8895.dtsi marks serial_0 status = "disabled", so there is no guarantee
// sboot left the block clocked. A dead UART reads back 0xFFFFFFFF, which makes
// "FIFO full" look permanently true - so every wait here is bounded. An
// unbounded spin in the console path is a watchdog reset with no diagnosis.
//
#define UART_POLL_LIMIT  1000000

//
// Set once the UART is found unresponsive, after which output is dropped
// instead of costing a timeout per byte.
//
STATIC BOOLEAN  mUartUsable = TRUE;

/**
  Initialise the serial device.

  The UART is already live when sboot jumps to us, so there is nothing to do.
  Touching UBRDIV/UFRACVAL here would only risk garbling the console if sboot
  picked a different source clock than we assume.

  @retval RETURN_SUCCESS  Always.
**/
RETURN_STATUS
EFIAPI
SerialPortInitialize (
  VOID
  )
{
  return RETURN_SUCCESS;
}

/**
  Wait until the transmit FIFO has room for one more byte.

  @retval TRUE   There is room; the caller may write.
  @retval FALSE  The UART did not drain within the poll limit. It is treated as
                 dead from here on and output is dropped.
**/
STATIC
BOOLEAN
WaitForTxSpace (
  VOID
  )
{
  UINT32  Countdown;

  for (Countdown = UART_POLL_LIMIT; Countdown > 0; Countdown--) {
    if ((MmioRead32 (UART_BASE + EXYNOS_UART_UFSTAT) & EXYNOS_UFSTAT_TX_FULL) == 0) {
      return TRUE;
    }
  }

  mUartUsable = FALSE;

  return FALSE;
}

/**
  Write data to the serial device.

  @param[in]  Buffer         Data buffer.
  @param[in]  NumberOfBytes  Number of bytes to write.

  @return  Number of bytes actually written.
**/
UINTN
EFIAPI
SerialPortWrite (
  IN UINT8  *Buffer,
  IN UINTN  NumberOfBytes
  )
{
  UINTN  Index;

  if ((Buffer == NULL) || !mUartUsable) {
    return 0;
  }

  for (Index = 0; Index < NumberOfBytes; Index++) {
    if (!WaitForTxSpace ()) {
      return Index;
    }

    MmioWrite32 (UART_BASE + EXYNOS_UART_UTXH, Buffer[Index]);
  }

  return NumberOfBytes;
}

/**
  Read data from the serial device.

  @param[out]  Buffer         Destination buffer.
  @param[in]   NumberOfBytes  Number of bytes to read.

  @return  Number of bytes actually read.
**/
UINTN
EFIAPI
SerialPortRead (
  OUT UINT8  *Buffer,
  IN  UINTN  NumberOfBytes
  )
{
  UINTN   Index;
  UINT32  Countdown;

  if ((Buffer == NULL) || !mUartUsable) {
    return 0;
  }

  for (Index = 0; Index < NumberOfBytes; Index++) {
    for (Countdown = UART_POLL_LIMIT; Countdown > 0; Countdown--) {
      if ((MmioRead32 (UART_BASE + EXYNOS_UART_UFSTAT) & EXYNOS_UFSTAT_RX_COUNT_MASK) != 0) {
        break;
      }
    }

    if (Countdown == 0) {
      return Index;
    }

    Buffer[Index] = (UINT8)MmioRead32 (UART_BASE + EXYNOS_UART_URXH);
  }

  return NumberOfBytes;
}

/**
  Check whether input is available.

  @retval TRUE   At least one byte is waiting in the receive FIFO.
  @retval FALSE  The receive FIFO is empty.
**/
BOOLEAN
EFIAPI
SerialPortPoll (
  VOID
  )
{
  if (!mUartUsable) {
    return FALSE;
  }

  return (MmioRead32 (UART_BASE + EXYNOS_UART_UFSTAT) & EXYNOS_UFSTAT_RX_COUNT_MASK) != 0;
}

/**
  Set the serial device control bits. Flow control is not wired up on the debug
  UART, so this is a no-op.
**/
RETURN_STATUS
EFIAPI
SerialPortSetControl (
  IN UINT32  Control
  )
{
  return RETURN_UNSUPPORTED;
}

/**
  Report the serial device control bits.
**/
RETURN_STATUS
EFIAPI
SerialPortGetControl (
  OUT UINT32  *Control
  )
{
  if (Control == NULL) {
    return RETURN_INVALID_PARAMETER;
  }

  *Control = 0;

  if (!SerialPortPoll ()) {
    *Control |= EFI_SERIAL_INPUT_BUFFER_EMPTY;
  }

  if ((MmioRead32 (UART_BASE + EXYNOS_UART_UTRSTAT) & EXYNOS_UTRSTAT_TX_EMPTY) != 0) {
    *Control |= EFI_SERIAL_OUTPUT_BUFFER_EMPTY;
  }

  return RETURN_SUCCESS;
}

/**
  Change the serial line settings.

  We deliberately inherit whatever sboot programmed, so any request to change
  the line is rejected rather than silently ignored.
**/
RETURN_STATUS
EFIAPI
SerialPortSetAttributes (
  IN OUT UINT64              *BaudRate,
  IN OUT UINT32              *ReceiveFifoDepth,
  IN OUT UINT32              *Timeout,
  IN OUT EFI_PARITY_TYPE     *Parity,
  IN OUT UINT8               *DataBits,
  IN OUT EFI_STOP_BITS_TYPE  *StopBits
  )
{
  return RETURN_UNSUPPORTED;
}
