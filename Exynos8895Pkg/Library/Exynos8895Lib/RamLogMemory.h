/** Describe the existing persistent log as reserved runtime data.
    Called in PeilessSec after MemoryPeim/HobConstructor, before DXE allocation.
    Reserve the whole ARM64 runtime granule; ring payload remains32KiB.
    Do not clear or allocate from the ring: its bytes already contain this boot.
    SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#if EXYNOS_LOADER_EXEC_TRACE
STATIC VOID
DeclareRamLogMemory (VOID)
{
  STATIC BOOLEAN Declared;
  CONST UINT64 Length = ALIGN_VALUE (2 * EXYNOS8895_RAMLOG_ZONE_SIZE,
                                     RUNTIME_PAGE_ALLOCATION_GRANULARITY);
  STATIC_ASSERT ((EXYNOS8895_RAMLOG_ZONE0 &
    (RUNTIME_PAGE_ALLOCATION_GRANULARITY - 1)) == 0, "Runtime log base alignment");
  if (Declared) { return; }
  BuildResourceDescriptorHob (
    EFI_RESOURCE_SYSTEM_MEMORY,
    EFI_RESOURCE_ATTRIBUTE_PRESENT | EFI_RESOURCE_ATTRIBUTE_INITIALIZED |
    EFI_RESOURCE_ATTRIBUTE_TESTED | EFI_RESOURCE_ATTRIBUTE_WRITE_BACK_CACHEABLE,
    EXYNOS8895_RAMLOG_ZONE0, Length);
  BuildMemoryAllocationHob (EXYNOS8895_RAMLOG_ZONE0,
    Length, EfiRuntimeServicesData);
  Declared = TRUE;
}
#else
#define DeclareRamLogMemory() ((VOID)0)
#endif
