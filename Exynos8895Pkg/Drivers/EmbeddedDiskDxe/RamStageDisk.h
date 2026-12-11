/** Read-only disk and verified spare memory supplied by the recovery stager. */
#ifndef EXYNOS_RAM_STAGE_DISK_H_
#define EXYNOS_RAM_STAGE_DISK_H_
#include <IndustryStandard/RamStage.h>
#include <Library/DxeServicesTableLib.h>
#include <Pi/PiDxeCis.h>
STATIC CONST EFI_GUID mRamStageReportGuid = RAM_STAGE_REPORT_GUID;
STATIC RAM_STAGE_REPORT mRamStageReport;
STATIC EFI_STATUS
LoadStagedDisk (VOID **Image, UINT64 *LogicalSize)
{
  RAM_STAGE_RECORD Record;
  UINT32 Crc;
  UINT32 Expected;
  EFI_STATUS Status;
  CopyMem (&Record, (VOID *)(UINTN)EXYNOS8895_RAM_STAGE_ROOT, sizeof (Record));
  if (CompareMem (Record.Magic, "EFIRAM02", 8) != 0) { return EFI_NOT_FOUND; }
  ZeroMem (&mRamStageReport, sizeof (mRamStageReport));
  mRamStageReport.HeaderStatus = EFI_NOT_STARTED;
  mRamStageReport.DiskStatus = EFI_NOT_STARTED;
  mRamStageReport.HeapStatus = EFI_NOT_STARTED;
  CopyMem (&mRamStageReport.Record, &Record, sizeof (Record));
  gBS->InstallConfigurationTable ((EFI_GUID *)&mRamStageReportGuid, &mRamStageReport);
  Expected = Record.HeaderCrc;
  Record.HeaderCrc = 0;
  Status = gBS->CalculateCrc32 (&Record, sizeof (Record), &Crc);
  if (EFI_ERROR (Status) || Crc != Expected || !RamStageRecordBoundsValid (&Record)) {
    mRamStageReport.HeaderStatus = EFI_COMPROMISED_DATA;
    return EFI_COMPROMISED_DATA;
  }
  mRamStageReport.HeaderStatus = EFI_SUCCESS;
  DEBUG ((DEBUG_INFO, "RAM stage: verifying %lu bytes at %lX\n", Record.DiskSize, Record.DiskPhysical));
  Status = gBS->CalculateCrc32 ((VOID *)(UINTN)Record.DiskPhysical, (UINTN)Record.DiskSize, &Crc);
  mRamStageReport.Reserved = Crc;
  if (EFI_ERROR (Status) || Crc != Record.DiskCrc) {
    mRamStageReport.DiskStatus = EFI_CRC_ERROR;
    return EFI_CRC_ERROR;
  }
  mRamStageReport.DiskStatus = EFI_SUCCESS;
  Status = gBS->CalculateCrc32 ((VOID *)(UINTN)Record.HeapPhysical, EFI_PAGE_SIZE, &Crc);
  if (EFI_ERROR (Status) || Crc != Record.HeapFirstCrc) {
    mRamStageReport.HeapStatus = EFI_CRC_ERROR;
    return EFI_CRC_ERROR;
  }
  Status = gBS->CalculateCrc32 ((VOID *)(UINTN)(Record.HeapPhysical + Record.HeapSize - EFI_PAGE_SIZE), EFI_PAGE_SIZE, &Crc);
  if (EFI_ERROR (Status) || Crc != Record.HeapLastCrc) {
    mRamStageReport.HeapStatus = EFI_CRC_ERROR;
    return EFI_CRC_ERROR;
  }
  // Do not move SEC's stack or broaden the firmware's original low window.
  // Only publish the disjoint high-bank range allocated/pinned by the stager.
  Status = gDS->AddMemorySpace (EfiGcdMemoryTypeSystemMemory,
                               Record.HeapPhysical, Record.HeapSize, EFI_MEMORY_WB);
  if (!EFI_ERROR (Status)) {
    Status = gDS->SetMemorySpaceAttributes (Record.HeapPhysical, Record.HeapSize, EFI_MEMORY_WB);
  }
  mRamStageReport.HeapStatus = Status;
  DEBUG ((DEBUG_INFO, "RAM stage: heap %lX size %lX status %r\n", Record.HeapPhysical, Record.HeapSize, Status));
  if (EFI_ERROR (Status)) { return Status; }
  *Image = (VOID *)(UINTN)Record.DiskPhysical;
  *LogicalSize = Record.DiskSize;
  return EFI_SUCCESS;
}
#endif
