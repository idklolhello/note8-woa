/** @file
  Virtual memory map for Exynos 8895 (dreamlte / dream2lte).

  DRAM on this SoC is not one contiguous block: the kernel device tree declares
  three separate banks with a hole between the first two that holds bootloader
  and secure-world carve-outs. Mapping that hole would let UEFI hand memory to
  the OS that the secure world still owns, so each bank gets its own descriptor.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Base.h>
#include <Library/ArmLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PcdLib.h>

#include <PlatformConfig.h>

// Bring-up progress marker, painted to the panel. See Exynos8895Helper.S.
VOID
Exynos8895PaintBand (
  IN UINT32  Colour,
  IN UINT32  BandIndex
  );

// Three DRAM banks, the peripheral window, the framebuffer, one terminator.
#define MAX_VIRTUAL_MEMORY_MAP_DESCRIPTORS  6

//
// The framebuffer sboot leaves scanning out, rounded up to cover
// 1440 x 2960 x 4 bytes.
//
#define FRAMEBUFFER_BASE  0x00000000CC000000ULL
#define FRAMEBUFFER_SIZE  0x0000000001100000ULL

/**
  Return the virtual memory map of the platform.

  Used by MemoryInitPei to set up the MMU. The mapping is flat: virtual equals
  physical throughout.

  @param[out] VirtualMemoryMap  Zero-terminated array of region descriptors.
                                The allocation is never freed.
**/
VOID
ArmPlatformGetVirtualMemoryMap (
  OUT ARM_MEMORY_REGION_DESCRIPTOR  **VirtualMemoryMap
  )
{
  ARM_MEMORY_REGION_DESCRIPTOR  *Table;
  UINTN                         Index;

  //
  // Band 18, GREEN: MMU setup is starting. See Exynos8895Helper.S.
  //
  Exynos8895PaintBand (0x0000FF00, 18);

  ASSERT (VirtualMemoryMap != NULL);

  Table = AllocatePool (
            sizeof (ARM_MEMORY_REGION_DESCRIPTOR) * MAX_VIRTUAL_MEMORY_MAP_DESCRIPTORS
            );
  if (Table == NULL) {
    DEBUG ((DEBUG_ERROR, "%a: AllocatePool failed\n", __func__));
    return;
  }

  Index = 0;

  // DRAM bank 0 - memory@80000000. Holds the firmware image itself.
  Table[Index].PhysicalBase = EXYNOS8895_DRAM_BANK0_BASE;
  Table[Index].VirtualBase  = EXYNOS8895_DRAM_BANK0_BASE;
  Table[Index].Length       = EXYNOS8895_DRAM_BANK0_SIZE;
  Table[Index].Attributes   = ARM_MEMORY_REGION_ATTRIBUTE_WRITE_BACK;
  Index++;

  // DRAM bank 1 - memory@C0000000.
  Table[Index].PhysicalBase = EXYNOS8895_DRAM_BANK1_BASE;
  Table[Index].VirtualBase  = EXYNOS8895_DRAM_BANK1_BASE;
  Table[Index].Length       = EXYNOS8895_DRAM_BANK1_SIZE;
  Table[Index].Attributes   = ARM_MEMORY_REGION_ATTRIBUTE_WRITE_BACK;
  Index++;

  // DRAM bank 2 - memory@880000000, above the 4 GiB boundary.
  Table[Index].PhysicalBase = EXYNOS8895_DRAM_BANK2_BASE;
  Table[Index].VirtualBase  = EXYNOS8895_DRAM_BANK2_BASE;
  Table[Index].Length       = EXYNOS8895_DRAM_BANK2_SIZE;
  Table[Index].Attributes   = ARM_MEMORY_REGION_ATTRIBUTE_WRITE_BACK;
  Index++;

  // SoC peripherals: GIC, UART, DECON/DSIM, CMU.
  Table[Index].PhysicalBase = EXYNOS8895_PERIPH_BASE;
  Table[Index].VirtualBase  = EXYNOS8895_PERIPH_BASE;
  Table[Index].Length       = EXYNOS8895_PERIPH_SIZE;
  Table[Index].Attributes   = ARM_MEMORY_REGION_ATTRIBUTE_DEVICE;
  Index++;

  //
  // The framebuffer, carved back out of bank 1 as uncached.
  //
  // This entry has to come after the bank that contains it: ArmConfigureMmu
  // walks the table in order, so a later descriptor wins. Left as write-back,
  // every write to the framebuffer would sit in the cache where DECON, which
  // reads DRAM directly, will never see it - the screen would simply stop
  // updating the moment the MMU came on.
  //
  Table[Index].PhysicalBase = FRAMEBUFFER_BASE;
  Table[Index].VirtualBase  = FRAMEBUFFER_BASE;
  Table[Index].Length       = FRAMEBUFFER_SIZE;
  Table[Index].Attributes   = ARM_MEMORY_REGION_ATTRIBUTE_UNCACHED_UNBUFFERED;
  Index++;

  ZeroMem (&Table[Index], sizeof (ARM_MEMORY_REGION_DESCRIPTOR));

  *VirtualMemoryMap = Table;
}
