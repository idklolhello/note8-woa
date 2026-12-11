/** Exact Windows22621.1 loaded-kernel workaround for Samsung CNTFRQ=0.
    Patches RAM only; no Windows file, signature or policy changes.
    SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#include "KernelPatchCode.h"

STATIC BOOLEAN
KernelHeaderMatches (CONST UINT8 *Image)
{
  UINT32 Dword;
  UINT16 Word;
  CopyMem (&Word, Image, 2); if (Word != 0x5A4D) { return FALSE; }
  CopyMem (&Dword, Image+0x3C, 4); if (Dword != 0x118) { return FALSE; }
  CopyMem (&Dword, Image+0x118, 4); if (Dword != 0x4550) { return FALSE; }
  CopyMem (&Word, Image+0x11C, 2); if (Word != 0xAA64) { return FALSE; }
  CopyMem (&Dword, Image+0x120, 4); if (Dword != 0x86959503) { return FALSE; }
  CopyMem (&Word, Image+0x130, 2); if (Word != 0x20B) { return FALSE; }
  CopyMem (&Dword, Image+0x140, 4); if (Dword != KERNEL_ENTRY_RVA) { return FALSE; }
  CopyMem (&Dword, Image+0x168, 4); if (Dword != KERNEL_IMAGE_SIZE) { return FALSE; }
  CopyMem (&Dword, Image+0x170, 4); if (Dword != 0x9ABA98) { return FALSE; }
  return TRUE;
}

STATIC BOOLEAN
KernelPatchPreflight (CONST UINT8 *Image)
{
  UINTN Index;
  UINT32 Instruction;
  if (!KernelHeaderMatches (Image)) { return FALSE; }
  for (Index=0; Index<ARRAY_SIZE(mKernelFrequencySites); Index++) {
    CopyMem (&Instruction, Image+mKernelFrequencySites[Index], 4);
    if (Instruction != 0xD53BE008) { return FALSE; }
  }
  for (Index=0; Index<ARRAY_SIZE(mKernelTraceSites); Index++) {
    CopyMem (&Instruction,Image+mKernelTraceSites[Index].Rva,4);
    if (Instruction!=mKernelTraceSites[Index].Original) { return FALSE; }
  }
  for (Index=0; Index<sizeof(mKernelPatchCode); Index++) {
    if (Image[KERNEL_CAVE_RVA+Index] != 0) { return FALSE; }
  }
  return TRUE;
}

STATIC EFI_STATUS
PatchVerifiedKernel (UINT8 *Image, EFI_MEMORY_ATTRIBUTE_PROTOCOL *Memory)
{
  UINT64 Attributes[ARRAY_SIZE(mKernelPatchPages)];
  EFI_STATUS Status, Result, Restore;
  UINTN Index, Cleared=0;
  UINT32 Branch;
  if (((UINTN)Image & EFI_PAGE_MASK) || !KernelPatchPreflight(Image)) { return EFI_UNSUPPORTED; }
  for (Index=0; Index<ARRAY_SIZE(mKernelPatchPages); Index++) {
    Status=Memory->GetMemoryAttributes(Memory,(UINTN)Image+mKernelPatchPages[Index],EFI_PAGE_SIZE,&Attributes[Index]);
    if (EFI_ERROR(Status)) { return Status; }
    // Kernel code is not executed through the firmware's page tables. Preserve XP.
    if (Attributes[Index] & EFI_MEMORY_RP) { return EFI_UNSUPPORTED; }
  }
  Status=EFI_SUCCESS;
  for (Index=0; Index<ARRAY_SIZE(mKernelPatchPages); Index++) {
    if (Attributes[Index] & EFI_MEMORY_RO) {
      Status=Memory->ClearMemoryAttributes(Memory,(UINTN)Image+mKernelPatchPages[Index],EFI_PAGE_SIZE,EFI_MEMORY_RO);
      if (EFI_ERROR(Status)) { break; }
    }
    Cleared++;
  }
  if (Cleared==ARRAY_SIZE(mKernelPatchPages)) {
    CopyMem(Image+KERNEL_CAVE_RVA,mKernelPatchCode,sizeof(mKernelPatchCode));
    for (Index=0; Index<ARRAY_SIZE(mKernelFrequencySites); Index++) {
      Branch=0x14000000U|(((KERNEL_CAVE_RVA+Index*KERNEL_FREQ_STUB_SIZE-mKernelFrequencySites[Index])>>2)&0x3FFFFFFU);
      CopyMem(Image+mKernelFrequencySites[Index],&Branch,4);
    }
    for (Index=0; Index<ARRAY_SIZE(mKernelTraceSites); Index++) {
      Branch=0x14000000U|(((KERNEL_CAVE_RVA+mKernelTraceSites[Index].StubOffset-mKernelTraceSites[Index].Rva)>>2)&0x3FFFFFFU);
      CopyMem(Image+mKernelTraceSites[Index].Rva,&Branch,4);
    }
    for (Index=0; Index<ARRAY_SIZE(mKernelPatchPages); Index++) {
      WriteBackDataCacheRange(Image+mKernelPatchPages[Index],EFI_PAGE_SIZE);
      InvalidateInstructionCacheRange(Image+mKernelPatchPages[Index],EFI_PAGE_SIZE);
    }
    DEBUG((DEBUG_INFO,"NTPATCH installed base=%lX counter_sites=3 entry=%X\n",(UINT64)(UINTN)Image,KERNEL_ENTRY_RVA));
  }
  Result=Status;
  while (Cleared) {
    Cleared--;
    if (Attributes[Cleared] & EFI_MEMORY_RO) {
      Restore=Memory->SetMemoryAttributes(Memory,(UINTN)Image+mKernelPatchPages[Cleared],EFI_PAGE_SIZE,EFI_MEMORY_RO);
      if (EFI_ERROR(Restore)) { Result=Restore; }
    }
  }
  return Result;
}

STATIC BOOLEAN
KernelScanDescriptor (CONST EFI_MEMORY_DESCRIPTOR *D)
{
  UINT64 End;
  if (D->Type!=EfiLoaderCode && D->Type!=EfiLoaderData &&
      D->Type!=EfiBootServicesCode && D->Type!=EfiBootServicesData) { return FALSE; }
  if (!D->NumberOfPages || D->NumberOfPages>0x80000 ||
      (D->PhysicalStart & EFI_PAGE_MASK) || (D->Attribute & EFI_MEMORY_RP) ||
      !(D->Attribute & EFI_MEMORY_WB)) { return FALSE; }
  End=D->PhysicalStart+(D->NumberOfPages<<EFI_PAGE_SHIFT);
  if (End<D->PhysicalStart) { return FALSE; }
  return (BOOLEAN)((D->PhysicalStart>=0x80000000ULL && End<=0xBC800000ULL) ||
                   (D->PhysicalStart>=0xC0000000ULL && End<=0xCC000000ULL) ||
                   (D->PhysicalStart>=0xCD100000ULL && End<=0x100000000ULL) ||
                   (D->PhysicalStart>=0x880000000ULL && End<=0x900000000ULL));
}

STATIC BOOLEAN
KernelReadableSpan (CONST UINT8 *Map, UINTN MapSize, UINTN Stride, UINT64 Base, UINT64 Size)
{
  UINT64 Current=Base, End=Base+Size, Next;
  UINTN Offset;
  EFI_MEMORY_DESCRIPTOR D;
  if (End<Base || Stride<sizeof(D) || Stride>256 || MapSize%Stride || MapSize>0x40000) { return FALSE; }
  while (Current<End) {
    Next=Current;
    for (Offset=0; Offset<MapSize; Offset+=Stride) {
      CopyMem(&D,Map+Offset,sizeof(D));
      if (KernelScanDescriptor(&D) && D.PhysicalStart<=Current &&
          D.PhysicalStart+(D.NumberOfPages<<EFI_PAGE_SHIFT)>Current) {
        Next=D.PhysicalStart+(D.NumberOfPages<<EFI_PAGE_SHIFT); break;
      }
    }
    if (Next==Current) { return FALSE; }
    Current=Next;
  }
  return TRUE;
}

STATIC UINT8 *
FindVerifiedKernel (CONST UINT8 *Map, UINTN MapSize, UINTN Stride)
{
  UINTN Offset, Matches=0;
  UINT64 Address, End, Pages=0;
  UINT8 *Found=NULL;
  EFI_MEMORY_DESCRIPTOR D;
  if (Stride<sizeof(D) || Stride>256 || MapSize%Stride || MapSize>0x40000) { return NULL; }
  for (Offset=0; Offset<MapSize; Offset+=Stride) {
    CopyMem(&D,Map+Offset,sizeof(D));
    if (!KernelScanDescriptor(&D)) { continue; }
    if (D.NumberOfPages>0x80000-Pages) { return NULL; }
    Pages+=D.NumberOfPages;
    End=D.PhysicalStart+(D.NumberOfPages<<EFI_PAGE_SHIFT);
    for (Address=D.PhysicalStart; Address<End; Address+=EFI_PAGE_SIZE) {
      // A complete header fits within this mapped4KiB page. Never scan holes/MMIO.
      if (*(CONST UINT16 *)(UINTN)Address != 0x5A4D) { continue; }
      if (KernelHeaderMatches((CONST UINT8 *)(UINTN)Address) &&
          KernelReadableSpan(Map,MapSize,Stride,Address,KERNEL_IMAGE_SIZE) &&
          KernelPatchPreflight((CONST UINT8 *)(UINTN)Address)) {
        Found=(UINT8 *)(UINTN)Address; Matches++;
      }
    }
  }
  DEBUG((DEBUG_INFO,"NTPATCH scan_pages=%lu matches=%u\n",Pages,(UINT32)Matches));
  return Matches==1 ? Found : NULL;
}

STATIC EFI_STATUS
InstallVerifiedKernelWorkaround (VOID)
{
  UINT8 *Map=NULL, *Kernel;
  UINTN Size=0, Capacity, Key, Stride=0, Attempt;
  UINT32 Version;
  EFI_STATUS Status;
  EFI_MEMORY_ATTRIBUTE_PROTOCOL *Memory;
  Status=gBS->LocateProtocol(&gEfiMemoryAttributeProtocolGuid,NULL,(VOID **)&Memory);
  if (EFI_ERROR(Status)) { return Status; }
  Status=gBS->GetMemoryMap(&Size,NULL,&Key,&Stride,&Version);
  if (Status!=EFI_BUFFER_TOO_SMALL) { return EFI_UNSUPPORTED; }
  for (Attempt=0; Attempt<3; Attempt++) {
    if (Size>0x3F000) { return EFI_UNSUPPORTED; }
    Capacity=Size+0x1000;
    Status=gBS->AllocatePool(EfiBootServicesData,Capacity,(VOID **)&Map);
    if (EFI_ERROR(Status)) { return Status; }
    Size=Capacity;
    Status=gBS->GetMemoryMap(&Size,(EFI_MEMORY_DESCRIPTOR *)Map,&Key,&Stride,&Version);
    if (Status!=EFI_BUFFER_TOO_SMALL) { break; }
    gBS->FreePool(Map); Map=NULL;
  }
  if (Map==NULL) { return EFI_BUFFER_TOO_SMALL; }
  if (!EFI_ERROR(Status) && Version==EFI_MEMORY_DESCRIPTOR_VERSION && Size<=Capacity) {
    Kernel=FindVerifiedKernel(Map,Size,Stride);
    Status=Kernel!=NULL ? PatchVerifiedKernel(Kernel,Memory) : EFI_NOT_FOUND;
  } else if (!EFI_ERROR(Status)) { Status=EFI_UNSUPPORTED; }
  gBS->FreePool(Map);
  return Status;
}
