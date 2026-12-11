/** @file
  Ventoy's EFI partition, carried inside the firmware volume and presented as a
  disk.

  Ventoy normally lives on a USB stick in two partitions: a FAT one called
  VTOYEFI holding the loader and its GRUB tree, and an exFAT one holding the ISO
  images. This driver supplies the first of those from the firmware itself -
  Tools/mkventoyfat.py builds a FAT filesystem out of the arm64 half of Ventoy's
  own image and the flash description embeds it as a raw file - so the loader
  needs no medium of its own.

  It does not supply the second one, and cannot: a firmware volume that fits in
  a boot partition has no room for ISO images. Ventoy will come up and find
  nothing to list until there is real storage attached, which on this machine
  means finishing the USB work.

  MdeModulePkg has a RamDiskDxe that would do the block device part, but the
  whole of its reason for existing is publishing the disk to an operating system
  through ACPI, which needs iasl at build time and buys nothing here. A block
  device over a buffer is a hundred lines, so this is that instead.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <PiDxe.h>

#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/DxeServicesLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiDriverEntryPoint.h>

#include <Protocol/BlockIo.h>
#include <Protocol/DevicePath.h>

#include "SparseDisk.h"
#include <PlatformConfig.h>
#include "RamStageDisk.h"

#define EMBEDDED_DISK_BLOCK_SIZE  512

//
// Name of the raw file in the volume. Has to match the FDF, which is the only
// other place it appears.
//
STATIC CONST EFI_GUID  mEmbeddedImageGuid = {
  0x6b4a753f, 0xc02a, 0x4c93, { 0x85, 0x44, 0x40, 0x82, 0xa0, 0xe8, 0x05, 0x17 }
};

//
// Not a discoverable device, and distinct from the framebuffer's and the
// keypad's vendor nodes so the three cannot be confused for one another.
//
#pragma pack(1)
typedef struct {
  VENDOR_DEVICE_PATH          Vendor;
  EFI_DEVICE_PATH_PROTOCOL    End;
} EMBEDDED_DISK_DEVICE_PATH;
#pragma pack()

STATIC EMBEDDED_DISK_DEVICE_PATH  mDevicePath = {
  {
    { HARDWARE_DEVICE_PATH, HW_VENDOR_DP, { sizeof (VENDOR_DEVICE_PATH), 0 } },
    { 0x8c1f6f6a, 0x5d2b, 0x4a7e, { 0xb3, 0x4c, 0x21, 0x9e, 0x77, 0x0a, 0x5d, 0x62 }
    }
  },
  { END_DEVICE_PATH_TYPE, END_ENTIRE_DEVICE_PATH_SUBTYPE, { sizeof (EFI_DEVICE_PATH_PROTOCOL), 0 } }
};

STATIC UINT8                  *mImage;
STATIC UINT64                 mImageSize;
STATIC BOOLEAN                mSparse;
STATIC EFI_BLOCK_IO_MEDIA     mMedia;
STATIC EFI_BLOCK_IO_PROTOCOL  mBlockIo;
STATIC EFI_HANDLE             mHandle;

/**
  Block I/O: reset. There is no hardware to reset.
**/
STATIC
EFI_STATUS
EFIAPI
EmbeddedDiskReset (
  IN EFI_BLOCK_IO_PROTOCOL  *This,
  IN BOOLEAN                ExtendedVerification
  )
{
  return EFI_SUCCESS;
}

/**
  Block I/O: read blocks out of the embedded image.
**/
STATIC
EFI_STATUS
EFIAPI
EmbeddedDiskReadBlocks (
  IN EFI_BLOCK_IO_PROTOCOL  *This,
  IN UINT32                 MediaId,
  IN EFI_LBA                Lba,
  IN UINTN                  BufferSize,
  OUT VOID                  *Buffer
  )
{
  UINT64  Offset;

  if (Buffer == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  if (MediaId != mMedia.MediaId) {
    return EFI_MEDIA_CHANGED;
  }

  if (BufferSize == 0) {
    return EFI_SUCCESS;
  }

  if ((BufferSize % EMBEDDED_DISK_BLOCK_SIZE) != 0) {
    return EFI_BAD_BUFFER_SIZE;
  }

  if (Lba > mMedia.LastBlock ||
      BufferSize / EMBEDDED_DISK_BLOCK_SIZE > mMedia.LastBlock - Lba + 1) {
    return EFI_INVALID_PARAMETER;
  }
  Offset = MultU64x32 (Lba, EMBEDDED_DISK_BLOCK_SIZE);
  if (BufferSize > mImageSize - Offset) {
    return EFI_INVALID_PARAMETER;
  }

  if (mSparse) {
    SparseDiskRead (mImage, Offset, BufferSize, Buffer);
  } else {
    CopyMem (Buffer, mImage + Offset, BufferSize);
  }

  return EFI_SUCCESS;
}

/**
  Block I/O: write blocks.

  The medium is a copy of a file in the firmware volume, so anything written to
  it would live until the next reset and mislead whoever wrote it. Reporting it
  read-only is the honest answer, and Ventoy only ever reads.
**/
STATIC
EFI_STATUS
EFIAPI
EmbeddedDiskWriteBlocks (
  IN EFI_BLOCK_IO_PROTOCOL  *This,
  IN UINT32                 MediaId,
  IN EFI_LBA                Lba,
  IN UINTN                  BufferSize,
  IN VOID                   *Buffer
  )
{
  return EFI_WRITE_PROTECTED;
}

/**
  Block I/O: flush. Nothing is buffered.
**/
STATIC
EFI_STATUS
EFIAPI
EmbeddedDiskFlushBlocks (
  IN EFI_BLOCK_IO_PROTOCOL  *This
  )
{
  return EFI_SUCCESS;
}

/**
  Driver entry point.

  @param[in] ImageHandle  Image handle of this driver.
  @param[in] SystemTable  Pointer to the system table.

  @retval EFI_SUCCESS    The image is on a handle as a block device.
  @retval EFI_NOT_FOUND  There is no embedded boot image in the volume.
**/
EFI_STATUS
EFIAPI
EmbeddedDiskDxeInitialize (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS  Status;
  VOID        *Image;
  UINTN       Size;
  UINT64      LogicalSize;

  //
  // GetSectionFromAnyFv rather than GetSectionFromFv: the image is in the same
  // volume as this driver today, and nothing here depends on it staying there.
  //
  Status = LoadStagedDisk (&Image, &LogicalSize);
  if (!EFI_ERROR (Status)) {
    mSparse = FALSE;
    Size = (UINTN)LogicalSize;
  } else {
    DEBUG ((DEBUG_INFO, "%a: staged disk status %r; using embedded fallback\n", __func__, Status));
    Status = GetSectionFromAnyFv (&mEmbeddedImageGuid, EFI_SECTION_RAW, 0, &Image, &Size);
    if (EFI_ERROR (Status)) {
      DEBUG ((DEBUG_ERROR, "%a: no embedded boot image: %r\n", __func__, Status));
      return Status;
    }
    mSparse = (Size >= sizeof (mSparseMagic) &&
               CompareMem (Image, mSparseMagic, sizeof (mSparseMagic)) == 0);
    LogicalSize = Size;
    if ((mSparse && !SparseDiskValidate (Image, Size, &LogicalSize)) ||
        (!mSparse && ((Size < EMBEDDED_DISK_BLOCK_SIZE) || ((Size % EMBEDDED_DISK_BLOCK_SIZE) != 0)))) {
      FreePool (Image);
      return EFI_VOLUME_CORRUPTED;
    }
  }

  //
  // The buffer that comes back is never freed: it is the medium, and it has to
  // outlive everything that reads from it.
  //
  mImage     = Image;
  mImageSize = LogicalSize;

  mMedia.MediaId          = 1;
  mMedia.RemovableMedia   = FALSE;
  mMedia.MediaPresent     = TRUE;
  mMedia.LogicalPartition = FALSE;
  mMedia.ReadOnly         = TRUE;
  mMedia.WriteCaching     = FALSE;
  mMedia.BlockSize        = EMBEDDED_DISK_BLOCK_SIZE;
  mMedia.IoAlign          = 4;
  mMedia.LastBlock        = DivU64x32 (LogicalSize, EMBEDDED_DISK_BLOCK_SIZE) - 1;

  mBlockIo.Revision    = EFI_BLOCK_IO_PROTOCOL_REVISION;
  mBlockIo.Media       = &mMedia;
  mBlockIo.Reset       = EmbeddedDiskReset;
  mBlockIo.ReadBlocks  = EmbeddedDiskReadBlocks;
  mBlockIo.WriteBlocks = EmbeddedDiskWriteBlocks;
  mBlockIo.FlushBlocks = EmbeddedDiskFlushBlocks;

  Status = gBS->InstallMultipleProtocolInterfaces (
                  &mHandle,
                  &gEfiBlockIoProtocolGuid,
                  &mBlockIo,
                  &gEfiDevicePathProtocolGuid,
                  &mDevicePath,
                  NULL
                  );
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "%a: cannot install the disk: %r\n", __func__, Status));
    return Status;
  }

  DEBUG ((
    DEBUG_INFO,
    "%a: Embedded boot image is a %u KB disk of %lu blocks\n",
    __func__,
    (UINT32)(Size / 1024),
    mMedia.LastBlock + 1
    ));

  return EFI_SUCCESS;
}
