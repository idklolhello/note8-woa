/** @file
  Read-only UEFI BlockIo driver for Samsung Exynos 8895 UFS (LUN 0).

  Preserves sboot's inherited UIC link (never toggles HCE), wakes the device
  into Active power mode via START STOP UNIT on W-LUN 0xD0 / LUN 0, and
  exposes LUN 0 via EFI_BLOCK_IO_PROTOCOL so winload.efi can read from UFS.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <PiDxe.h>

#include <Library/ArmLib.h>
#include <Library/ArmMmuLib.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/CacheMaintenanceLib.h>
#include <Library/DebugLib.h>
#include <Library/DxeServicesTableLib.h>
#include <Library/IoLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiDriverEntryPoint.h>

#include <Protocol/BlockIo.h>
#include <Protocol/Cpu.h>
#include <Protocol/DevicePath.h>
#include <PlatformConfig.h>

#define UFS_HCI_BASE                 0x11120000ULL
#define UFS_REG_VER                  0x08
#define UFS_REG_IS                   0x20
#define UFS_REG_IE                   0x24
#define UFS_REG_HCS                  0x30
#define UFS_REG_HCE                  0x34
#define UFS_REG_UTRLBA               0x50
#define UFS_REG_UTRLBAU              0x54
#define UFS_REG_UTRLDBR              0x58
#define UFS_REG_UTRLRSR              0x60
#define UFS_REG_UTMRLBA              0x70
#define UFS_REG_UTMRLBAU             0x74

#define UFS_HCS_DP                   BIT0
#define UFS_HCS_UTRLRDY              BIT1

#define UFS_BLOCK_SIZE               4096U
#define UFS_BOUNCE_SIZE              (64U * 1024U)
#define UFS_WORKSPACE_PAGES          20U  // 4K UTRL + 4K UTMRL + 4K UCD + 64K Bounce = 76 KiB (19 pages + 1)

#define UFS_UCD_COMMAND_OFFSET       0U
#define UFS_UCD_RESPONSE_OFFSET      1024U
#define UFS_UCD_PRDT_OFFSET          2048U

#define UFS_TRD_COMMAND_TYPE_STORAGE 0U
#define UFS_TRD_INTERRUPT            BIT24
#define UFS_TRD_DATA_IN              BIT26
#define UFS_TRD_OCS_INITIAL          0x0FU

#define UFS_UPIU_COMMAND_NO_DATA     0x00000001U
#define UFS_UPIU_COMMAND_READ        0x00004001U

#pragma pack(1)
typedef struct {
  VENDOR_DEVICE_PATH          Vendor;
  EFI_DEVICE_PATH_PROTOCOL    End;
} EXYNOS_UFS_DEVICE_PATH;
#pragma pack()

STATIC EXYNOS_UFS_DEVICE_PATH  mUfsDevicePath = {
  {
    { HARDWARE_DEVICE_PATH, HW_VENDOR_DP, { sizeof (VENDOR_DEVICE_PATH), 0 } },
    { 0xa4d1c2e8, 0x8895, 0x4b12, { 0x99, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77 } }
  },
  { END_DEVICE_PATH_TYPE, END_ENTIRE_DEVICE_PATH_SUBTYPE, { sizeof (EFI_DEVICE_PATH_PROTOCOL), 0 } }
};

STATIC EFI_PHYSICAL_ADDRESS  mWorkspacePhys;
STATIC UINT8                 *mUtrl;
STATIC UINT8                 *mUtmrl;
STATIC UINT8                 *mUcd;
STATIC UINT8                 *mBounce;
STATIC UINT64                mBouncePhys;
STATIC UINT64                mUcdPhys;

STATIC EFI_BLOCK_IO_MEDIA     mMedia;
STATIC EFI_BLOCK_IO_PROTOCOL  mBlockIo;
STATIC EFI_HANDLE             mHandle;
STATIC EFI_EVENT              mExitBootEvent;

STATIC
UINT32
UfsRead32 (
  IN UINTN  Offset
  )
{
  return MmioRead32 (UFS_HCI_BASE + Offset);
}

STATIC
VOID
UfsWrite32 (
  IN UINTN   Offset,
  IN UINT32  Value
  )
{
  MmioWrite32 (UFS_HCI_BASE + Offset, Value);
}

STATIC
EFI_STATUS
UfsExecCommand (
  IN UINT8        Lun,
  IN CONST UINT8  *Cdb,
  IN UINTN        CdbLen,
  IN BOOLEAN      DataIn,
  IN UINT32       DataLength
  )
{
  volatile UINT32  *Trd;
  volatile UINT32  *Cmd;
  volatile UINT8   *CmdBytes;
  volatile UINT8   *RespBytes;
  volatile UINT32  *Prdt;
  UINT32           IsVal;
  UINT32           Ocs;
  UINTN            TimeoutUs;
  UINTN            Idx;
  UINT32           PrdtEntries;

  if (DataLength > UFS_BOUNCE_SIZE) {
    return EFI_INVALID_PARAMETER;
  }

  ZeroMem (mUcd, 4096);
  if (DataIn && DataLength > 0) {
    ZeroMem (mBounce, DataLength);
    WriteBackInvalidateDataCacheRange (mBounce, DataLength);
  }

  PrdtEntries = 0;
  if (DataIn && DataLength > 0) {
    Prdt = (volatile UINT32 *)(mUcd + UFS_UCD_PRDT_OFFSET);
    Prdt[0] = (UINT32)(mBouncePhys & 0xFFFFFFFFULL);
    Prdt[1] = 0;
    Prdt[2] = 0;
    Prdt[3] = DataLength - 1U;
    PrdtEntries = 1;
  }

  Trd = (volatile UINT32 *)mUtrl;
  Trd[0] = UFS_TRD_COMMAND_TYPE_STORAGE | UFS_TRD_INTERRUPT | (DataIn ? UFS_TRD_DATA_IN : 0U);
  Trd[1] = 0;
  Trd[2] = UFS_TRD_OCS_INITIAL;
  Trd[3] = 0;
  Trd[4] = (UINT32)(mUcdPhys & 0xFFFFFFFFULL);
  Trd[5] = 0;
  Trd[6] = ((UFS_UCD_RESPONSE_OFFSET / 4U) << 16) | (1024U / 4U);
  Trd[7] = (PrdtEntries * 16U) | (UFS_UCD_PRDT_OFFSET << 16);

  Cmd = (volatile UINT32 *)(mUcd + UFS_UCD_COMMAND_OFFSET);
  Cmd[0] = (DataIn ? UFS_UPIU_COMMAND_READ : UFS_UPIU_COMMAND_NO_DATA) | ((UINT32)Lun << 16);
  Cmd[1] = 0;
  Cmd[2] = 0;
  Cmd[3] = SwapBytes32 (DataLength);

  CmdBytes = (volatile UINT8 *)(mUcd + UFS_UCD_COMMAND_OFFSET + 16);
  for (Idx = 0; Idx < CdbLen && Idx < 16; Idx++) {
    CmdBytes[Idx] = Cdb[Idx];
  }

  WriteBackInvalidateDataCacheRange (mUcd, 4096);
  WriteBackInvalidateDataCacheRange (mUtrl, 4096);

  IsVal = UfsRead32 (UFS_REG_IS);
  if (IsVal != 0) {
    UfsWrite32 (UFS_REG_IS, IsVal);
  }

  ArmDataSynchronizationBarrier ();
  UfsWrite32 (UFS_REG_UTRLDBR, 1U);

  for (TimeoutUs = 0; TimeoutUs < 2000000U; TimeoutUs += 10U) {
    if ((UfsRead32 (UFS_REG_UTRLDBR) & 1U) == 0) {
      break;
    }
    gBS->Stall (10);
  }

  IsVal = UfsRead32 (UFS_REG_IS);
  if (IsVal != 0) {
    UfsWrite32 (UFS_REG_IS, IsVal);
  }

  ArmDataSynchronizationBarrier ();
  InvalidateDataCacheRange (mUtrl, 4096);
  InvalidateDataCacheRange (mUcd, 4096);
  if (DataIn && DataLength > 0) {
    InvalidateDataCacheRange (mBounce, DataLength);
  }
  if ((UfsRead32 (UFS_REG_UTRLDBR) & 1U) != 0) {
    return EFI_TIMEOUT;
  }

  Ocs = Trd[2] & 0xFFU;
  RespBytes = (volatile UINT8 *)(mUcd + UFS_UCD_RESPONSE_OFFSET);
  if (Ocs != 0 || RespBytes[6] != 0 || RespBytes[7] != 0) {
    return EFI_DEVICE_ERROR;
  }

  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
UfsBlockIoReset (
  IN EFI_BLOCK_IO_PROTOCOL  *This,
  IN BOOLEAN                ExtendedVerification
  )
{
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
UfsBlockIoReadBlocks (
  IN  EFI_BLOCK_IO_PROTOCOL  *This,
  IN  UINT32                 MediaId,
  IN  EFI_LBA                Lba,
  IN  UINTN                  BufferSize,
  OUT VOID                   *Buffer
  )
{
  UINT8       Cdb[10];
  UINTN       Remaining;
  UINT8       *Dst;
  EFI_LBA     CurrentLba;
  UINT32      MaxBlocksPerIo;
  UINT32      Blocks;
  UINT32      ChunkBytes;
  EFI_STATUS  Status;

  if (Buffer == NULL) {
    return EFI_INVALID_PARAMETER;
  }
  if (MediaId != mMedia.MediaId) {
    return EFI_MEDIA_CHANGED;
  }
  if (BufferSize == 0) {
    return EFI_SUCCESS;
  }
  if ((BufferSize % UFS_BLOCK_SIZE) != 0) {
    return EFI_BAD_BUFFER_SIZE;
  }
  if (Lba > mMedia.LastBlock ||
      (Lba + (BufferSize / UFS_BLOCK_SIZE) - 1) > mMedia.LastBlock) {
    return EFI_INVALID_PARAMETER;
  }

  MaxBlocksPerIo = 1U;
  Remaining = BufferSize;
  Dst = (UINT8 *)Buffer;
  CurrentLba = Lba;

  while (Remaining > 0) {
    Blocks = (UINT32)(Remaining / UFS_BLOCK_SIZE);
    if (Blocks > MaxBlocksPerIo) {
      Blocks = MaxBlocksPerIo;
    }
    ChunkBytes = Blocks * UFS_BLOCK_SIZE;

    ZeroMem (Cdb, sizeof (Cdb));
    Cdb[0] = 0x28; // READ(10)
    Cdb[2] = (UINT8)((CurrentLba >> 24) & 0xFFU);
    Cdb[3] = (UINT8)((CurrentLba >> 16) & 0xFFU);
    Cdb[4] = (UINT8)((CurrentLba >> 8) & 0xFFU);
    Cdb[5] = (UINT8)(CurrentLba & 0xFFU);
    Cdb[7] = (UINT8)((Blocks >> 8) & 0xFFU);
    Cdb[8] = (UINT8)(Blocks & 0xFFU);

    Status = UfsExecCommand (0, Cdb, 10, TRUE, ChunkBytes);
    if (EFI_ERROR (Status)) {
      return Status;
    }

    CopyMem (Dst, mBounce, ChunkBytes);
    Dst += ChunkBytes;
    CurrentLba += Blocks;
    Remaining -= ChunkBytes;
  }

  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
UfsBlockIoWriteBlocks (
  IN EFI_BLOCK_IO_PROTOCOL  *This,
  IN UINT32                 MediaId,
  IN EFI_LBA                Lba,
  IN UINTN                  BufferSize,
  IN VOID                   *Buffer
  )
{
  return EFI_WRITE_PROTECTED;
}

STATIC
EFI_STATUS
EFIAPI
UfsBlockIoFlushBlocks (
  IN EFI_BLOCK_IO_PROTOCOL  *This
  )
{
  return EFI_SUCCESS;
}

STATIC
VOID
EFIAPI
UfsExitBootServices (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  UINT32  IsVal;

  UfsWrite32 (UFS_REG_IE, 0);
  UfsWrite32 (UFS_REG_UTRLRSR, 0);
  IsVal = UfsRead32 (UFS_REG_IS);
  if (IsVal != 0) {
    UfsWrite32 (UFS_REG_IS, IsVal);
  }
}

STATIC VOID
UfsAddRamRegion (
  IN UINTN   Index,
  IN UINT64  Base,
  IN UINT64  Length
  )
{
  EFI_STATUS  Status;

  Status = ArmSetMemoryAttributes (Base, Length, EFI_MEMORY_WB, 0);
  DEBUG ((DEBUG_INFO, "UfsDxe: ArmSetMemoryAttributes[%u] %lx+%lx -> %r\n",
          (UINT32)Index, Base, Length, Status));

  Status = gDS->AddMemorySpace (EfiGcdMemoryTypeSystemMemory, Base, Length, EFI_MEMORY_WB);
  if (!EFI_ERROR (Status)) {
    gDS->SetMemorySpaceAttributes (Base, Length, EFI_MEMORY_WB);
  }
  DEBUG ((DEBUG_INFO, "UfsDxe: AddMemorySpace[%u] %lx+%lx -> %r\n",
          (UINT32)Index, Base, Length, Status));
}

EFI_STATUS
EFIAPI
UfsDxeInitialize (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS             Status;
  UINT32                 Ver;
  UINT32                 Hcs;
  UINTN                  Idx;
  UINT8                  SsuW[6]  = { 0x1B, 0x00, 0x00, 0x00, 0x10, 0x00 };
  UINT8                  Ssu0[6]  = { 0x1B, 0x00, 0x00, 0x00, 0x01, 0x00 };
  UINT8                  Cap16[16] = { 0x9E, 0x10, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 32, 0, 0 };
  UINT64                 LastLba;
  UINT32                 BlkSize;

  Ver = UfsRead32 (UFS_REG_VER);
  Hcs = UfsRead32 (UFS_REG_HCS);
  if (Ver != 0x210 || (Hcs & UFS_HCS_DP) == 0) {
    DEBUG ((DEBUG_WARN, "UfsDxe: unexpected Ver=%x Hcs=%x\n", Ver, Hcs));
    return EFI_NOT_FOUND;
  }

  mWorkspacePhys = 0xFFFFFFFFULL;
  Status = gBS->AllocatePages (
                  AllocateMaxAddress,
                  EfiBootServicesData,
                  UFS_WORKSPACE_PAGES,
                  &mWorkspacePhys
                  );
  if (EFI_ERROR (Status)) {
    return Status;
  }

  ZeroMem ((VOID *)(UINTN)mWorkspacePhys, EFI_PAGES_TO_SIZE (UFS_WORKSPACE_PAGES));
  WriteBackInvalidateDataCacheRange (
    (VOID *)(UINTN)mWorkspacePhys,
    EFI_PAGES_TO_SIZE (UFS_WORKSPACE_PAGES)
    );

  mUtrl   = (UINT8 *)(UINTN)mWorkspacePhys;
  mUtmrl  = mUtrl + 4096;
  mUcd    = mUtmrl + 4096;
  mBounce = mUcd + 4096;
  mUcdPhys    = mWorkspacePhys + 8192;
  mBouncePhys = mWorkspacePhys + 12288;

  UfsWrite32 (UFS_REG_IE, 0);
  UfsWrite32 (UFS_REG_IS, UfsRead32 (UFS_REG_IS));
  UfsWrite32 (UFS_REG_UTRLBA, (UINT32)(mWorkspacePhys & 0xFFFFFFFFULL));
  UfsWrite32 (UFS_REG_UTRLBAU, 0);
  UfsWrite32 (UFS_REG_UTMRLBA, (UINT32)((mWorkspacePhys + 4096ULL) & 0xFFFFFFFFULL));
  UfsWrite32 (UFS_REG_UTMRLBAU, 0);
  UfsWrite32 (UFS_REG_UTRLRSR, 1U);
  ArmDataSynchronizationBarrier ();

  for (Idx = 0; Idx < 10000; Idx++) {
    if ((UfsRead32 (UFS_REG_HCS) & UFS_HCS_UTRLRDY) != 0) {
      break;
    }
    gBS->Stall (10);
  }
  if ((UfsRead32 (UFS_REG_HCS) & UFS_HCS_UTRLRDY) == 0) {
    DEBUG ((DEBUG_ERROR, "UfsDxe: UTRLRDY timeout\n"));
    return EFI_DEVICE_ERROR;
  }

  for (Idx = 0; Idx < 3; Idx++) {
    Status = UfsExecCommand (0xD0, SsuW, 6, FALSE, 0);
    if (!EFI_ERROR (Status)) {
      break;
    }
    gBS->Stall (10000);
  }
  for (Idx = 0; Idx < 3; Idx++) {
    Status = UfsExecCommand (0x00, Ssu0, 6, FALSE, 0);
    if (!EFI_ERROR (Status)) {
      break;
    }
    gBS->Stall (10000);
  }

  Status = UfsExecCommand (0x00, Cap16, 16, TRUE, 32);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "UfsDxe: READ CAPACITY(16) failed: %r\n", Status));
    return Status;
  }

  LastLba = SwapBytes64 (*(UINT64 *)mBounce);
  BlkSize = SwapBytes32 (*(UINT32 *)(mBounce + 8));
  if (BlkSize != UFS_BLOCK_SIZE || LastLba == 0) {
    DEBUG ((DEBUG_ERROR, "UfsDxe: unexpected geometry BlkSize=%u LastLba=%lu\n", BlkSize, LastLba));
    return EFI_UNSUPPORTED;
  }

  DEBUG ((DEBUG_INFO, "UfsDxe: LUN0 ready, BlkSize=%u LastBlock=%lu\n", BlkSize, LastLba));

  {
    UINT8  Read1[10] = { 0x28, 0, 0, 0, 0, 1, 0, 0, 1, 0 };
    Status = UfsExecCommand (0x00, Read1, 10, TRUE, 4096);
    DEBUG ((DEBUG_INFO, "UfsDxe: LBA1 Status=%r bytes=%02x%02x%02x%02x%02x%02x%02x%02x\n",
            Status, mBounce[0], mBounce[1], mBounce[2], mBounce[3],
            mBounce[4], mBounce[5], mBounce[6], mBounce[7]));
    if (EFI_ERROR (Status) || mBounce[0] != 'E' || mBounce[1] != 'F' || mBounce[2] != 'I') {
      return EFI_DEVICE_ERROR;
    }
  }

  mMedia.MediaId          = 1;
  mMedia.RemovableMedia   = FALSE;
  mMedia.MediaPresent     = TRUE;
  mMedia.LogicalPartition = FALSE;
  mMedia.ReadOnly         = TRUE;
  mMedia.WriteCaching     = FALSE;
  mMedia.BlockSize        = UFS_BLOCK_SIZE;
  mMedia.IoAlign          = 1;
  mMedia.LastBlock        = LastLba;

  mBlockIo.Revision    = EFI_BLOCK_IO_PROTOCOL_REVISION;
  mBlockIo.Media       = &mMedia;
  mBlockIo.Reset       = UfsBlockIoReset;
  mBlockIo.ReadBlocks  = UfsBlockIoReadBlocks;
  mBlockIo.WriteBlocks = UfsBlockIoWriteBlocks;
  mBlockIo.FlushBlocks = UfsBlockIoFlushBlocks;

  Status = gBS->InstallMultipleProtocolInterfaces (
                  &mHandle,
                  &gEfiBlockIoProtocolGuid,
                  &mBlockIo,
                  &gEfiDevicePathProtocolGuid,
                  &mUfsDevicePath,
                  NULL
                  );
  if (EFI_ERROR (Status)) {
    return Status;
  }

  gBS->CreateEvent (
         EVT_SIGNAL_EXIT_BOOT_SERVICES,
         TPL_CALLBACK,
         UfsExitBootServices,
         NULL,
         &mExitBootEvent
         );

  {
    STATIC CONST struct {
      UINT64  Base;
      UINT64  Length;
    } mExtraRam[] = {
      // Bank 0 clean DRAM (skips UEFI 0x86000000..0x86800000, park page 0x8F000000,
      // ess/ramoops/sec_debug 0x91200000..0x92400000, ect 0xA0000000, tima 0xB1000000)
      { 0x0000000086800000ULL, 0x0000000008800000ULL }, // 136 MiB
      { 0x000000008F010000ULL, 0x00000000021F0000ULL }, // ~34 MiB
      { 0x0000000092400000ULL, 0x000000000DC00000ULL }, // 220 MiB
      { 0x00000000A0100000ULL, 0x0000000010F00000ULL }, // 271 MiB
      { 0x00000000B1200000ULL, 0x000000000B600000ULL }, // 182 MiB
      // Bank 1 clean DRAM (skips seclog, FB, secure_camera, uH 0xE0000000..0xE1900000,
      // video_stream/tui/abox 0xE3C00000..0xEAC00000, crypto/modem/cp/gnss 0xF3400000+)
      { 0x00000000C0100000ULL, 0x000000000BF00000ULL }, // 191 MiB
      { 0x00000000CD100000ULL, 0x0000000002F00000ULL }, // 47 MiB
      { 0x00000000D1400000ULL, 0x000000000EC00000ULL }, // 236 MiB
      { 0x00000000E1900000ULL, 0x0000000002300000ULL }, // 35 MiB
      { 0x00000000EAC00000ULL, 0x0000000008800000ULL }  // 136 MiB
    };
    UINTN    RIdx;
    BOOLEAN  StagedWinPe = (BOOLEAN)(CompareMem ((VOID *)(UINTN)EXYNOS8895_RAM_STAGE_ROOT, "EFIRAM02", 8) == 0);

    for (RIdx = 0; RIdx < ARRAY_SIZE (mExtraRam); RIdx++) {
      UfsAddRamRegion (RIdx, mExtraRam[RIdx].Base, mExtraRam[RIdx].Length);
    }

    if (!StagedWinPe) {
      // Bank 2 (0x880000000.., size from PlatformConfig.h) has no reserved
      // carveouts that Windows needs on dreamlte. On greatlte the bank is
      // 4 GiB and starts with the 350 MiB camera/ION carveout at its base
      // (0x880000000..0x895E00000, reference/greatlte.dt reserved-memory/camera).
      // It is published as a whole to stay identical to the dreamlte path the
      // project has already booted; if Windows ever faults in the low 350 MiB,
      // start this region at BASE + 0x15E00000 instead.
      // Only published when EFIRAM02 RAM-staged disk is not residing in Bank 2.
      UfsAddRamRegion (ARRAY_SIZE (mExtraRam), EXYNOS8895_DRAM_BANK2_BASE, EXYNOS8895_DRAM_BANK2_SIZE);
    }
  }

  return EFI_SUCCESS;
}
