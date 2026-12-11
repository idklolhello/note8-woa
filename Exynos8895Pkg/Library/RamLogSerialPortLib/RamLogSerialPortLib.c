/** @file
  SerialPortLib that writes the firmware log into the pstore/ramoops region,
  so it can be read back over adb after a reboot.

  The Galaxy S8 has no debug channel a normal person can reach. The UART needs
  a jig with a 619 kOhm ID resistor, and the recovery kernel is built without
  CONFIG_DEVMEM, so /dev/mem cannot be opened even after creating the node by
  hand. That left the panel: bring-up progress had to be read as coloured bands
  and hex digits, one reboot per marker, which is slow and lossy.

  ramoops is the way out. It is a small region of DRAM that the kernel leaves
  untouched across a warm reset and republishes as files under /sys/fs/pstore
  on the next boot. Anything the firmware leaves there in the right shape comes
  back as a file:

    adb shell cat /sys/fs/pstore/pmsg-ramoops-0

  So one reboot into recovery now yields the entire DEBUG() stream instead of a
  single colour.

  Two zones are written with identical bytes - see PlatformConfig.h for the
  layout and why both.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Base.h>
#include <Library/CacheMaintenanceLib.h>
#include <Library/SerialPortLib.h>

#include <PlatformConfig.h>
#include "ResetLogLimit.h"

//
// struct persistent_ram_buffer, fs/pstore/ram_core.c.
//
// Start is where the next byte goes; Size is how many bytes are valid. While
// the log is shorter than the zone the two are equal, and once it wraps Size
// sticks at the capacity and Start marks the seam. That is exactly what
// persistent_ram_save_old() expects when it stitches the ring back into a
// linear file.
//
typedef struct {
  UINT32    Sig;
  UINT32    Start;
  UINT32    Size;
  UINT8     Data[EXYNOS8895_RAMLOG_CAPACITY];
} RAM_LOG_ZONE;

STATIC RAM_LOG_ZONE *CONST  mZones[] = {
  (RAM_LOG_ZONE *)(UINTN)EXYNOS8895_RAMLOG_ZONE0,
  (RAM_LOG_ZONE *)(UINTN)EXYNOS8895_RAMLOG_ZONE1
};

//
// pstore refuses to publish a dump record whose payload does not start with
// "====" followed by a timestamp - ramoops_pstore_read() zaps the record and
// moves on. The pmsg zone has no such rule, but writing the header into both
// costs eight bytes and keeps the two copies identical.
//
STATIC CONST CHAR8  mDumpHeader[] = "====1.0\n";

/**
  Append bytes to every zone without checking that the log belongs to us.

  @param[in]  Buffer         Bytes to append.
  @param[in]  NumberOfBytes  How many.
**/
STATIC
VOID
RamLogAppendRaw (
  IN CONST UINT8  *Buffer,
  IN UINTN        NumberOfBytes
  )
{
  UINT32  Start;
  UINT32  Size;
  UINT32  FirstTouched;
  UINTN   Index;
  UINTN   Zone;

  Start = mZones[0]->Start;
  Size  = mZones[0]->Size;

  //
  // The header survives from the previous boot, so treat it as untrusted until
  // it has been range-checked: a stale Start would otherwise index outside the
  // zone and scribble over whatever follows.
  //
  if (Start >= EXYNOS8895_RAMLOG_CAPACITY) {
    Start = 0;
  }

  if (Size > EXYNOS8895_RAMLOG_CAPACITY) {
    Size = EXYNOS8895_RAMLOG_CAPACITY;
  }

  FirstTouched = Start;

  for (Index = 0; Index < NumberOfBytes; Index++) {
    for (Zone = 0; Zone < ARRAY_SIZE (mZones); Zone++) {
      mZones[Zone]->Data[Start] = Buffer[Index];
    }

    Start++;
    if (Start == EXYNOS8895_RAMLOG_CAPACITY) {
      Start = 0;
    }

    if (Size < EXYNOS8895_RAMLOG_CAPACITY) {
      Size++;
    }
  }

  //
  // Everything above ran through the normal cached mapping - the region sits
  // inside DRAM bank 0, which the memory map describes as write-back. A reset
  // does not clean the caches, so without this the log would be lost exactly
  // when it matters most.
  //
  for (Zone = 0; Zone < ARRAY_SIZE (mZones); Zone++) {
    mZones[Zone]->Start = Start;
    mZones[Zone]->Size  = Size;

    if (NumberOfBytes >= EXYNOS8895_RAMLOG_CAPACITY) {
      WriteBackDataCacheRange (mZones[Zone], EXYNOS8895_RAMLOG_ZONE_SIZE);
      continue;
    }

    WriteBackDataCacheRange (mZones[Zone], EXYNOS8895_RAMLOG_HDR_SIZE);

    if (FirstTouched <= Start) {
      WriteBackDataCacheRange (&mZones[Zone]->Data[FirstTouched], Start - FirstTouched);
    } else {
      WriteBackDataCacheRange (
        &mZones[Zone]->Data[FirstTouched],
        EXYNOS8895_RAMLOG_CAPACITY - FirstTouched
        );
      WriteBackDataCacheRange (&mZones[Zone]->Data[0], Start);
    }
  }
}

/**
  Take ownership of the log, once per boot.

  ArmPlatformPeiBootAction clears the signature before anything else runs, so
  the first caller here finds it invalid and starts a fresh log; every later
  caller finds our own signature and leaves the contents alone. Without that
  handshake we could not tell our log from the one Android left behind, since
  both carry the same signature.
**/
STATIC
VOID
RamLogEnsureClaimed (
  VOID
  )
{
  UINTN  Zone;

  if (mZones[0]->Sig == EXYNOS8895_RAMLOG_SIG) {
    return;
  }

  for (Zone = 0; Zone < ARRAY_SIZE (mZones); Zone++) {
    mZones[Zone]->Sig   = EXYNOS8895_RAMLOG_SIG;
    mZones[Zone]->Start = 0;
    mZones[Zone]->Size  = 0;
    WriteBackDataCacheRange (mZones[Zone], EXYNOS8895_RAMLOG_HDR_SIZE);
  }

  RamLogAppendRaw ((CONST UINT8 *)mDumpHeader, sizeof (mDumpHeader) - 1);
}

/**
  Initialise the log.

  Called from the DebugLib constructor of every module, so it has to be
  idempotent.

  @retval RETURN_SUCCESS  Always.
**/
RETURN_STATUS
EFIAPI
SerialPortInitialize (
  VOID
  )
{
  RamLogEnsureClaimed ();

  return RETURN_SUCCESS;
}

/**
  Append data to the log.

  @param[in]  Buffer         Data buffer.
  @param[in]  NumberOfBytes  Number of bytes to write.

  @return  Number of bytes written.
**/
UINTN
EFIAPI
SerialPortWrite (
  IN UINT8  *Buffer,
  IN UINTN  NumberOfBytes
  )
{
  if ((Buffer == NULL) || (NumberOfBytes == 0)) {
    return 0;
  }

  if (SuppressResetLogNoise (Buffer, NumberOfBytes)) { return NumberOfBytes; }
  RamLogEnsureClaimed ();
  RamLogAppendRaw (Buffer, NumberOfBytes);

  return NumberOfBytes;
}

/**
  Read from the log. It is write-only; there is nothing to read back.

  @return  Always zero.
**/
UINTN
EFIAPI
SerialPortRead (
  OUT UINT8  *Buffer,
  IN  UINTN  NumberOfBytes
  )
{
  return 0;
}

/**
  Check for input. There is none.

  @retval FALSE  Always.
**/
BOOLEAN
EFIAPI
SerialPortPoll (
  VOID
  )
{
  return FALSE;
}

/**
  Set control bits. Not a real serial line.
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
  Report control bits: never any input, and output is always drained.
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

  *Control = EFI_SERIAL_INPUT_BUFFER_EMPTY | EFI_SERIAL_OUTPUT_BUFFER_EMPTY;

  return RETURN_SUCCESS;
}

/**
  Change line settings. There is no line to change.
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
