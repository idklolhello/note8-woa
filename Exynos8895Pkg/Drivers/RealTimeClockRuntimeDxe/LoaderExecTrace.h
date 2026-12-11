/** Optional temporary instrumentation of the verified in-memory winload image.
    File bytes remain untouched. Only known instructions and zero executable
    padding are changed, with full register preservation tested in Unicorn.
    SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#include <Protocol/MemoryAttribute.h>
#include <Library/CacheMaintenanceLib.h>
#include "LoaderTraceCode.h"
#define WINLOAD_TRACE_CAVE 0x1B6A00U
STATIC BOOLEAN mWinloadTraceInstalled;
STATIC UINTN mTracedWinloadBase;

STATIC EFI_STATUS
InstallWinloadExecTrace (UINT8 *Image, UINTN Size)
{
  UINT64 Attributes[ARRAY_SIZE (mWinloadTracePages)];
  EFI_MEMORY_ATTRIBUTE_PROTOCOL *Memory;
  EFI_STATUS Status, Restore, Result;
  UINTN Index, Cleared;
  UINT32 Instruction, Branch;
  LOADER_SNAPSHOT Snapshot;
#if WINLOAD_TRACE_HAS_FREQUENCY_WORKAROUND && !EXYNOS_LOADER_COUNTER_WORKAROUND
  return EFI_UNSUPPORTED;
#endif
  if (((UINTN)Image & EFI_PAGE_MASK) != 0 ||
      !CaptureLoaderSnapshot (Image, Size, &Snapshot)) {
    return EFI_UNSUPPORTED;
  }
  for (Index = 0; Index < sizeof (mWinloadTraceCode); Index++) {
    if (Image[WINLOAD_TRACE_CAVE + Index] != 0) { return EFI_UNSUPPORTED; }
  }
  for (Index = 0; Index < ARRAY_SIZE (mWinloadTraceSites); Index++) {
    CopyMem (&Instruction, Image + mWinloadTraceSites[Index].Rva, sizeof (Instruction));
    if (Instruction != mWinloadTraceSites[Index].Original) { return EFI_UNSUPPORTED; }
  }
  Status = gBS->LocateProtocol (&gEfiMemoryAttributeProtocolGuid, NULL, (VOID **)&Memory);
  if (EFI_ERROR (Status)) { return Status; }
  for (Index = 0; Index < ARRAY_SIZE (mWinloadTracePages); Index++) {
    Status = Memory->GetMemoryAttributes (Memory, (UINTN)Image + mWinloadTracePages[Index],
                                          EFI_PAGE_SIZE, &Attributes[Index]);
    if (EFI_ERROR (Status)) { return Status; }
    if ((Attributes[Index] & (EFI_MEMORY_XP | EFI_MEMORY_RP)) != 0) {
      return EFI_UNSUPPORTED;
    }
  }
  Cleared = 0;
  for (Index = 0; Index < ARRAY_SIZE (mWinloadTracePages); Index++) {
    if ((Attributes[Index] & EFI_MEMORY_RO) != 0) {
      Status = Memory->ClearMemoryAttributes (Memory, (UINTN)Image + mWinloadTracePages[Index],
                                              EFI_PAGE_SIZE, EFI_MEMORY_RO);
      if (EFI_ERROR (Status)) { break; }
    }
    Cleared++;
  }
  if (Cleared == ARRAY_SIZE (mWinloadTracePages)) {
    CopyMem (Image + WINLOAD_TRACE_CAVE, mWinloadTraceCode, sizeof (mWinloadTraceCode));
    for (Index = 0; Index < ARRAY_SIZE (mWinloadTraceSites); Index++) {
      Branch = 0x14000000U | (((WINLOAD_TRACE_CAVE + mWinloadTraceSites[Index].StubOffset -
                 mWinloadTraceSites[Index].Rva) >> 2) & 0x03FFFFFFU);
      CopyMem (Image + mWinloadTraceSites[Index].Rva, &Branch, sizeof (Branch));
    }
    // Code is installed while executing a different, unmodified EFI thunk.
    // Clean D-cache before invalidating I-cache, including every modified page.
    for (Index = 0; Index < ARRAY_SIZE (mWinloadTracePages); Index++) {
      WriteBackDataCacheRange (Image + mWinloadTracePages[Index], EFI_PAGE_SIZE);
      InvalidateInstructionCacheRange (Image + mWinloadTracePages[Index], EFI_PAGE_SIZE);
    }
    mTracedWinloadBase = (UINTN)Image;
    mWinloadTraceInstalled = TRUE;
    Status = EFI_SUCCESS;
  }
  Result = Status;
  while (Cleared > 0) {
    Cleared--;
    if ((Attributes[Cleared] & EFI_MEMORY_RO) != 0) {
      Restore = Memory->SetMemoryAttributes (Memory, (UINTN)Image + mWinloadTracePages[Cleared],
                                             EFI_PAGE_SIZE, EFI_MEMORY_RO);
      if (EFI_ERROR (Restore)) { Result = Restore; }
    }
  }
  DEBUG ((DEBUG_INFO, "WLPATCH installed=%u protection_result=%r\n",
          (UINT32)mWinloadTraceInstalled, Result));
  // A failed protection restoration is reported; do not write rollback bytes
  // through pages already restored to RO. The temporary RAM trace remains
  // complete/consistent in that case, and a reset discards it.
  return Result;
}

STATIC VOID
RecordWinloadTraceMarker (CONST EFI_TIME *Time)
{
  UINTN Index;
  if (!mWinloadTraceInstalled || Time == NULL || Time->Year != 0xA55A) { return; }
  for (Index = 0; Index < ARRAY_SIZE (mWinloadTraceSites); Index++) {
    if (Time->Nanosecond == (UINT32)(mTracedWinloadBase + WINLOAD_TRACE_CAVE +
                                     mWinloadTraceSites[Index].StubOffset + 8)) {
      UINT64 Registers[6];
      CopyMem (Registers, (CONST UINT8 *)Time + 16, sizeof (Registers));
      DEBUG ((DEBUG_INFO, "WLEXEC reached site=%08X x9=%lX x10=%lX x11=%lX x21=%lX map0=%lX map1=%lX\n",
              mWinloadTraceSites[Index].Rva, Registers[0], Registers[1],
              Registers[2], Registers[3], Registers[4], Registers[5]));
      return;
    }
  }
}
