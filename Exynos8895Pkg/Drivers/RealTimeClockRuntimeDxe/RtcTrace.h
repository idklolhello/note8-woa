/** Pre-EBS diagnostics inside the actual runtime-owned RTC implementation.
    No runtime-service table wrapping. No logging after ExitBootServices.
    SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#if EXYNOS_RTC_TRACE
#include "LoaderSnapshot.h"
#if EXYNOS_LOADER_EXEC_TRACE
#include "LoaderExecTrace.h"
#if EXYNOS_LOADER_COUNTER_WORKAROUND
#include "KernelCounterPatch.h"
#endif
#endif
STATIC UINTN mRtcTraceCalls;
STATIC BOOLEAN mKernel26300Patched;

STATIC UINT8 mKernel26300Map[0x10000];

#if 0
STATIC VOID
TryPatchWinload22621 (UINTN Sequence)
{
  STATIC CONST struct {
    UINT32  Rva;
    UINT32  Orig;
    UINT8   Reg;
  } Sites[2] = {
    { 0x1E8F8U, 0xD53BE009U, 9 },
    { 0x3DA00U, 0xD53BE000U, 0 }
  };
  CONST UINT32 CaveRva = 0x1B6920U;
  EFI_MEMORY_ATTRIBUTE_PROTOCOL *Memory = NULL;
  UINT8 *Map = mKernel26300Map;
  UINTN Size = sizeof (mKernel26300Map), Key, Stride = 0, Offset, Idx;
  UINT32 Version;
  EFI_STATUS Status;

  if (mWinload22621Patched) {
    return;
  }
  if (EFI_ERROR (gBS->LocateProtocol (&gEfiMemoryAttributeProtocolGuid, NULL, (VOID **)&Memory))) {
    Memory = NULL;
  }
  Status = gBS->GetMemoryMap (&Size, (EFI_MEMORY_DESCRIPTOR *)Map, &Key, &Stride, &Version);
  if (EFI_ERROR (Status) || Version != EFI_MEMORY_DESCRIPTOR_VERSION || Stride < sizeof (EFI_MEMORY_DESCRIPTOR)) {
    return;
  }
  for (Offset = 0; Offset < Size; Offset += Stride) {
    EFI_MEMORY_DESCRIPTOR D;
    UINT64 Addr, End;
    CopyMem (&D, Map + Offset, sizeof (D));
    if (!KernelScanDescriptor (&D)) { continue; }
    End = D.PhysicalStart + (D.NumberOfPages << EFI_PAGE_SHIFT);
    for (Addr = D.PhysicalStart; Addr < End; Addr += EFI_PAGE_SIZE) {
      UINT8 *Img = (UINT8 *)(UINTN)Addr;
      UINT32 Pe, Ts, Ep, Szi;
      BOOLEAN Ok = TRUE;
      if (*(CONST UINT16 *)Img != 0x5A4D) { continue; }
      CopyMem (&Pe, Img + 0x3C, 4);
      if (Pe != 0xE8U) { continue; }
      CopyMem (&Ts, Img + Pe + 8, 4);
      CopyMem (&Ep, Img + Pe + 24 + 16, 4);
      CopyMem (&Szi, Img + Pe + 24 + 56, 4);
      if (Ts != 0xC6BAA074U || Ep != 0x7CC8U || Szi != 0x243000U) { continue; }
      if (!KernelReadableSpan (Map, Size, Stride, Addr, Szi)) { continue; }
      for (Idx = 0; Idx < 2; Idx++) {
        UINT32 Ins;
        CopyMem (&Ins, Img + Sites[Idx].Rva, 4);
        if (Ins != Sites[Idx].Orig) { Ok = FALSE; break; }
      }
      for (Idx = 0; Ok && Idx < 2 * 12; Idx++) {
        if (Img[CaveRva + Idx] != 0) { Ok = FALSE; break; }
      }
      if (!Ok) { continue; }
      if (Memory != NULL) {
        UINT32 Pages[3] = { CaveRva & ~0xFFFU, Sites[0].Rva & ~0xFFFU, Sites[1].Rva & ~0xFFFU };
        UINTN PIdx;
        for (PIdx = 0; PIdx < 3; PIdx++) {
          UINT64 Attr = 0;
          if (!EFI_ERROR (Memory->GetMemoryAttributes (Memory, (UINTN)Img + Pages[PIdx], EFI_PAGE_SIZE, &Attr)) &&
              (Attr & EFI_MEMORY_RO) != 0) {
            Memory->ClearMemoryAttributes (Memory, (UINTN)Img + Pages[PIdx], EFI_PAGE_SIZE, EFI_MEMORY_RO);
          }
        }
      }
      for (Idx = 0; Idx < 2; Idx++) {
        UINT32 TrampRva = CaveRva + (UINT32)(Idx * 12U);
        UINT32 Movz = 0xD2800000U | (0xBA80U << 5) | Sites[Idx].Reg;
        UINT32 Movk = 0xF2A00000U | (0x018CU << 5) | Sites[Idx].Reg;
        UINT32 BrCave = 0x14000000U | (((TrampRva - Sites[Idx].Rva) >> 2) & 0x03FFFFFFU);
        UINT32 BrBack = 0x14000000U | (((Sites[Idx].Rva + 4U - (TrampRva + 8U)) >> 2) & 0x03FFFFFFU);
        CopyMem (Img + TrampRva + 0, &Movz, 4);
        CopyMem (Img + TrampRva + 4, &Movk, 4);
        CopyMem (Img + TrampRva + 8, &BrBack, 4);
        CopyMem (Img + Sites[Idx].Rva, &BrCave, 4);
        WriteBackDataCacheRange (Img + TrampRva, 12);
        InvalidateInstructionCacheRange (Img + TrampRva, 12);
        WriteBackDataCacheRange (Img + Sites[Idx].Rva, 4);
        InvalidateInstructionCacheRange (Img + Sites[Idx].Rva, 4);
      }
      mWinload22621Patched = TRUE;
      DEBUG ((DEBUG_INFO, "WLPATCH22621 patched at %lX n=%u\n", (UINT64)(UINTN)Img, (UINT32)Sequence));
      return;
    }
  }
}
#endif

#define KERNEL_CNTFRQ_SITE(Rva, Reg)  { (Rva), (0xD53BE000U | (Reg)), (Reg), 0xBA80U, 0x018CU }

STATIC VOID
TryPatchKernel26300 (UINTN Sequence)
{
  STATIC CONST struct {
    UINT32  Rva;
    UINT32  Orig;
    UINT8   Reg;
    UINT16  Lo16;
    UINT16  Hi16;
  } Sites26300[7] = {
    KERNEL_CNTFRQ_SITE (0x366818U, 10),
    KERNEL_CNTFRQ_SITE (0x366E68U, 9),
    KERNEL_CNTFRQ_SITE (0x3671C4U, 10),
    KERNEL_CNTFRQ_SITE (0x370A0CU, 11),
    KERNEL_CNTFRQ_SITE (0x49D52CU, 9),
    KERNEL_CNTFRQ_SITE (0x49D8C8U, 9),
    KERNEL_CNTFRQ_SITE (0x49DE94U, 9)
  }, Sites22621_1265[4] = {
    KERNEL_CNTFRQ_SITE (0x4A8964U, 8),
    KERNEL_CNTFRQ_SITE (0x4A8C98U, 8),
    KERNEL_CNTFRQ_SITE (0x4A91C4U, 8),
    // Report uniform minimum 64B IminLine (0x84448004) in KiInitSystem cache check (A53=4, M2=5).
    { 0x9C52E0U, 0xD53B0028U, 8, 0x8004U, 0x8444U }
  }, Sites22621_1[4] = {
    KERNEL_CNTFRQ_SITE (0x44AE64U, 8),
    KERNEL_CNTFRQ_SITE (0x44B198U, 8),
    KERNEL_CNTFRQ_SITE (0x44B884U, 8),
    // Report uniform minimum 64B IminLine (0x84448004) in KiInitSystem cache check (A53=4, M2=5).
    { 0x99D560U, 0xD53B0028U, 8, 0x8004U, 0x8444U }
  };
  EFI_MEMORY_ATTRIBUTE_PROTOCOL *Memory = NULL;
  UINT8 *Map = mKernel26300Map;
  UINTN Size = sizeof (mKernel26300Map), Key, Stride = 0, Offset, Idx;
  UINT32 Version;
  EFI_STATUS Status;
  UINTN HdrHits = 0, SpanHits = 0;

  if (mKernel26300Patched) {
    return;
  }
  if (EFI_ERROR (gBS->LocateProtocol (&gEfiMemoryAttributeProtocolGuid, NULL, (VOID **)&Memory))) {
    Memory = NULL;
  }
  Status = gBS->GetMemoryMap (&Size, (EFI_MEMORY_DESCRIPTOR *)Map, &Key, &Stride, &Version);
  if (EFI_ERROR (Status) || Version != EFI_MEMORY_DESCRIPTOR_VERSION || Stride < sizeof (EFI_MEMORY_DESCRIPTOR)) {
    if (Sequence == 96 || Sequence == 9999) {
      DEBUG ((DEBUG_INFO, "NTPATCH26300 map_err n=%u st=%r sz=%u\n", (UINT32)Sequence, Status, (UINT32)Size));
    }
    return;
  }
  for (Offset = 0; Offset < Size; Offset += Stride) {
      EFI_MEMORY_DESCRIPTOR D;
      UINT64 Addr, End;
      CopyMem (&D, Map + Offset, sizeof (D));
      if (!KernelScanDescriptor (&D)) {
        continue;
      }
      End = D.PhysicalStart + (D.NumberOfPages << EFI_PAGE_SHIFT);
      for (Addr = D.PhysicalStart; Addr < End; Addr += EFI_PAGE_SIZE) {
        UINT8 *Img = (UINT8 *)(UINTN)Addr;
        UINT32 Pe, Ts, Ep, Szi, CaveRva, NumSites;
        CONST typeof (Sites26300[0]) *Sites;
        BOOLEAN Ok = TRUE;
        if (*(CONST UINT16 *)Img != 0x5A4D) { continue; }
        CopyMem (&Pe, Img + 0x3C, 4);
        if (Pe != 0x120U && Pe != 0x118U) { continue; }
        CopyMem (&Ts, Img + Pe + 8, 4);
        CopyMem (&Ep, Img + Pe + 24 + 16, 4);
        CopyMem (&Szi, Img + Pe + 24 + 56, 4);
        if (Pe == 0x120U && Ts == 0x409CE488U && Ep == 0xAA2B90U && Szi == 0x124A000U) {
          Sites = Sites26300; NumSites = 7; CaveRva = 0x6759A0U;
        } else if (Pe == 0x118U && Ts == 0x0A307F2CU && Ep == 0x9C50C0U && Szi == 0x103D000U) {
          Sites = Sites22621_1265; NumSites = 4; CaveRva = 0x5C7F00U;
        } else if (Pe == 0x118U && Ts == 0x86959503U && Ep == 0x99D340U && Szi == 0x103D000U) {
          Sites = Sites22621_1; NumSites = 4; CaveRva = 0x5A9C00U;
        } else {
          continue;
        }
        HdrHits++;
        if (!KernelReadableSpan (Map, Size, Stride, Addr, Szi)) { continue; }
        SpanHits++;
        for (Idx = 0; Idx < NumSites; Idx++) {
          UINT32 Ins;
          CopyMem (&Ins, Img + Sites[Idx].Rva, 4);
          if (Ins != Sites[Idx].Orig) { Ok = FALSE; break; }
        }
        if (!Ok) { continue; }
        for (Idx = 0; Idx < NumSites * 12; Idx++) {
          if (Img[CaveRva + Idx] != 0) { Ok = FALSE; break; }
        }
        if (!Ok) { continue; }

        // Clear RO on cave page and all site pages, patch.
        {
          if (Memory != NULL) {
            UINT32 PageList[16];
            UINTN PIdx, PCount = 0;
            PageList[PCount++] = CaveRva & ~0xFFFU;
            for (Idx = 0; Idx < NumSites && PCount < ARRAY_SIZE (PageList); Idx++) {
              PageList[PCount++] = Sites[Idx].Rva & ~0xFFFU;
            }
            for (PIdx = 0; PIdx < PCount; PIdx++) {
              UINT64 Attr = 0;
              if (!EFI_ERROR (Memory->GetMemoryAttributes (Memory, (UINTN)Img + PageList[PIdx], EFI_PAGE_SIZE, &Attr)) &&
                  (Attr & EFI_MEMORY_RO) != 0) {
                Memory->ClearMemoryAttributes (Memory, (UINTN)Img + PageList[PIdx], EFI_PAGE_SIZE, EFI_MEMORY_RO);
              }
            }
          }
          for (Idx = 0; Idx < NumSites; Idx++) {
            UINT32 TrampRva = CaveRva + (UINT32)(Idx * 12U);
            UINT32 Movz = 0xD2800000U | ((UINT32)Sites[Idx].Lo16 << 5) | Sites[Idx].Reg;
            UINT32 Movk = 0xF2A00000U | ((UINT32)Sites[Idx].Hi16 << 5) | Sites[Idx].Reg;
            UINT32 BrCave = 0x14000000U | (((TrampRva - Sites[Idx].Rva) >> 2) & 0x03FFFFFFU);
            UINT32 BrBack = 0x14000000U | (((Sites[Idx].Rva + 4U - (TrampRva + 8U)) >> 2) & 0x03FFFFFFU);
            CopyMem (Img + TrampRva + 0, &Movz, 4);
            CopyMem (Img + TrampRva + 4, &Movk, 4);
            CopyMem (Img + TrampRva + 8, &BrBack, 4);
            CopyMem (Img + Sites[Idx].Rva, &BrCave, 4);
            WriteBackDataCacheRange (Img + TrampRva, 12);
            InvalidateInstructionCacheRange (Img + TrampRva, 12);
            WriteBackDataCacheRange (Img + Sites[Idx].Rva, 4);
            InvalidateInstructionCacheRange (Img + Sites[Idx].Rva, 4);
          }
          mKernel26300Patched = TRUE;
          DEBUG ((DEBUG_INFO, "NTPATCH26300 patched at %lX n=%u\n", (UINT64)(UINTN)Img, (UINT32)Sequence));
        }
        break;
      }
      if (mKernel26300Patched) { break; }
    }
  if (!mKernel26300Patched && (Sequence == 96 || Sequence == 9999 || HdrHits > 0)) {
    DEBUG ((DEBUG_INFO, "NTPATCH26300 miss n=%u hdr=%u span=%u\n", (UINT32)Sequence, (UINT32)HdrHits, (UINT32)SpanHits));
  }
}

STATIC VOID EFIAPI
OnRtcExitBootServices (EFI_EVENT Event, VOID *Context)
{
  if (!mKernel26300Patched) {
    TryPatchKernel26300 (9999);
  }
}
STATIC EFI_STATUS
TraceRtcRead (EFI_TIME *Time, EFI_TIME_CAPABILITIES *Capabilities, UINTN Caller)
{
  EFI_STATUS Status;
  UINTN Sequence = 0;
  BOOLEAN Trace = FALSE;
  if (!EfiAtRuntime ()) {
    Sequence = ++mRtcTraceCalls;
    Trace = (BOOLEAN)(Sequence <= 96);
  }
  if (Trace) {
#if EXYNOS_LOADER_EXEC_TRACE
    RecordWinloadTraceMarker (Time);
#endif
    DEBUG ((DEBUG_INFO, "RTCTIME enter n=%u caller=%lX\n", (UINT32)Sequence,
            (UINT64)Caller));
  }
  Status = LibGetTime (Time, Capabilities);
  if (!EfiAtRuntime () && !mWinloadTraceInstalled &&
      Caller >= 0x80000000ULL + SNAPSHOT_GETTIME_RETURN_RVA) {
    UINTN Base = Caller - SNAPSHOT_GETTIME_RETURN_RVA;
    LOADER_SNAPSHOT Snapshot;
    BOOLEAN ValidWindow = (BOOLEAN)(
      (Base >= 0x80000000ULL && Base <= 0xBC800000ULL - SNAPSHOT_IMAGE_SIZE) ||
      (Base >= 0xC0000000ULL && Base <= 0xCC000000ULL - SNAPSHOT_IMAGE_SIZE) ||
      (Base >= 0xCD100000ULL && Base <= 0x100000000ULL - SNAPSHOT_IMAGE_SIZE) ||
      (Base >= 0x880000000ULL && Base <= 0x900000000ULL - SNAPSHOT_IMAGE_SIZE));
    if (ValidWindow && (Base & EFI_PAGE_MASK) == 0 &&
        CaptureLoaderSnapshot ((CONST UINT8 *)Base, SNAPSHOT_IMAGE_SIZE, &Snapshot)) {
#if EXYNOS_LOADER_EXEC_TRACE
      EFI_STATUS PatchStatus = InstallWinloadExecTrace ((UINT8 *)Base, SNAPSHOT_IMAGE_SIZE);
      DEBUG ((DEBUG_INFO, "WLPATCH result=%r\n", PatchStatus));
#if EXYNOS_LOADER_COUNTER_WORKAROUND
      if (Sequence == MAX_UINTN) { (VOID)InstallVerifiedKernelWorkaround (); }
      TryPatchKernel26300 (Sequence);
#endif
#endif
      DEBUG ((DEBUG_INFO, "WLSTATE matched base=%lX policy=%08X flags=%08X\n",
              (UINT64)Base, Snapshot.PolicyVersion, Snapshot.PolicyFlags));
      DEBUG ((DEBUG_INFO, "WLSTATE vsm_init=%u phase_byte=%u vsm_block=%lX\n",
              (UINT32)Snapshot.VsmInitialized, (UINT32)Snapshot.PhaseBranchByte,
              Snapshot.VsmLoaderBlock));
      DEBUG ((DEBUG_INFO, "WLSTATE loader_block=%lX osl_context=%lX\n",
              Snapshot.LoaderBlock, Snapshot.OslContext));
    } else {
      STATIC BOOLEAN mWlMismatchLogged = FALSE;
      if (!mWlMismatchLogged) {
        mWlMismatchLogged = TRUE;
        DEBUG ((DEBUG_INFO, "WLSTATE header did not match verified winload (caller=%lX)\n",
                (UINT64)Caller));
      }
    }
  }
  if (!EfiAtRuntime () && !mKernel26300Patched && (mWinloadTraceInstalled || Sequence >= 40)) {
    TryPatchKernel26300 (Sequence);
  }
  if (Trace && !EfiAtRuntime ()) {
    DEBUG ((DEBUG_INFO, "RTCTIME exit n=%u status=%r\n", (UINT32)Sequence, Status));
    if (!EFI_ERROR (Status) && Time != NULL) {
      DEBUG ((DEBUG_INFO, "RTCTIME value %u/%u/%u %u:%u:%u ns=%u tz=%d daylight=%u\n",
              (UINT32)Time->Year, (UINT32)Time->Month, (UINT32)Time->Day,
              (UINT32)Time->Hour, (UINT32)Time->Minute, (UINT32)Time->Second,
              Time->Nanosecond, (INT32)Time->TimeZone, (UINT32)Time->Daylight));
    }
  }
  return Status;
}
#else
#define TraceRtcRead(Time, Capabilities, Caller) LibGetTime (Time, Capabilities)
#endif
