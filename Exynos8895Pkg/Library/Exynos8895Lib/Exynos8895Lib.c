/** @file
  ArmPlatformLib for Exynos 8895.

  sboot has already brought up DRAM, clocks, the PMIC and the display pipeline
  by the time it jumps to us, so platform init is mostly a matter of not
  undoing any of it.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Library/ArmLib.h>
#include <Library/ArmPlatformLib.h>
#include <Library/DebugLib.h>
#include <Library/HobLib.h>
#include <PlatformConfig.h>
#include "RamLogMemory.h"

#include <Ppi/ArmMpCoreInfo.h>

//
// Bring-up progress markers, painted straight to the panel. See
// Exynos8895Helper.S - the screen is the only debug channel that has actually
// proved to work on this device. Drop these calls once the firmware boots.
//
//   RED    reached the payload's first instruction (ArmPlatformPeiBootAction)
//   BLUE   reached ArmPlatformInitialize, i.e. inside CEntryPoint
//   GREEN  reached the virtual memory map, i.e. MMU setup is starting
//
VOID
Exynos8895PaintBand (
  IN UINT32  Colour,
  IN UINT32  BandIndex
  );

#define MARKER_BLUE  0x000000FF

//
// Exynos 8895 is 4x Cortex-A53 + 4x Mongoose M2. The boot cluster is the A53
// one: exynos8895.dtsi gives cpu@100 logical-id 0 and the BOOTCL idle state,
// while the Mongoose cores start at MPIDR 0x0. So the core sboot hands us is
// Aff1=1 Aff0=0, i.e. MPIDR 0x100 - which is why PcdArmPrimaryCore must be
// 0x100 and not the usual 0.
//
// Only the boot core is described here; the secondaries stay parked in the
// secure world until something brings them up over PSCI.
//
STATIC ARM_CORE_INFO  mPlatformCoreInfoTable[] = {
  {
    // Cluster 1 (A53 boot cluster), Core 0
    0x100,
  },
};

/**
  Timer constructor.

  ArmArchTimerLib expects this symbol; the architected timer is already
  counting when sboot hands over, so there is nothing to program.

  @retval EFI_SUCCESS  Always.
**/
EFI_STATUS
EFIAPI
TimerConstructor (
  VOID
  )
{
  return EFI_SUCCESS;
}

/**
  Return the boot mode of the platform.

  @retval BOOT_WITH_FULL_CONFIGURATION  Always; there is no S3 path here.
**/
EFI_BOOT_MODE
ArmPlatformGetBootMode (
  VOID
  )
{
  return BOOT_WITH_FULL_CONFIGURATION;
}

/**
  Initialise controllers that must be set up in the normal world.

  @param[in] MpId  MPIDR value of the calling core.

  @retval EFI_SUCCESS  Always.
**/
EFI_STATUS
ArmPlatformInitialize (
  IN  UINTN  MpId
  )
{
  // Band 17: reached CEntryPoint's first statement.
  Exynos8895PaintBand (MARKER_BLUE, 17);

  return EFI_SUCCESS;
}

/**
  Retrieve the MP core information table.

  @param[out] CoreCount     Number of entries in the table.
  @param[out] ArmCoreTable  The table itself.

  @retval EFI_SUCCESS      Table returned.
  @retval EFI_UNSUPPORTED  Running on a uniprocessor configuration.
**/
EFI_STATUS
PrePeiCoreGetMpCoreInfo (
  OUT UINTN          *CoreCount,
  OUT ARM_CORE_INFO  **ArmCoreTable
  )
{
  if (!ArmIsMpCore ()) {
    return EFI_UNSUPPORTED;
  }

  *CoreCount    = ARRAY_SIZE (mPlatformCoreInfoTable);
  *ArmCoreTable = mPlatformCoreInfoTable;

  return EFI_SUCCESS;
}

STATIC ARM_MP_CORE_INFO_PPI  mMpCoreInfoPpi = { PrePeiCoreGetMpCoreInfo };

STATIC EFI_PEI_PPI_DESCRIPTOR  gPlatformPpiTable[] = {
  {
    EFI_PEI_PPI_DESCRIPTOR_PPI,
    &gArmMpCoreInfoPpiGuid,
    &mMpCoreInfoPpi
  }
};

/**
  Return the platform-specific PPI list.

  @param[out] PpiListSize  Size of the PPI list in bytes.
  @param[out] PpiList      The PPI list.
**/
VOID
ArmPlatformGetPlatformPpiList (
  OUT UINTN                   *PpiListSize,
  OUT EFI_PEI_PPI_DESCRIPTOR  **PpiList
  )
{
  //
  // Band 19, VIOLET: called from SecMain, which runs after MemoryPeim has
  // turned the MMU on. Reaching this proves the MMU came up - and the
  // framebuffer is mapped uncached specifically so this marker is still
  // visible once it has.
  //
  Exynos8895PaintBand (0x008000FF, 19);

  // PeilessSec calls this after MemoryPeim, while the HOB list is writable.
  DeclareRamLogMemory ();

  if (ArmIsMpCore ()) {
    *PpiListSize = sizeof (gPlatformPpiTable);
    *PpiList     = gPlatformPpiTable;
  } else {
    *PpiListSize = 0;
    *PpiList     = NULL;
  }
}
