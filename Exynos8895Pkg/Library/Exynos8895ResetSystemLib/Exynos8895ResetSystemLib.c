// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <PiDxe.h>
#include <Guid/EventGroup.h>
#include <IndustryStandard/ArmStdSmc.h>
#include <Library/ArmLib.h>
#include <Library/ArmMonitorLib.h>
#include <Library/DxeServicesTableLib.h>
#include <Library/IoLib.h>
#include <Library/ResetSystemLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <PlatformConfig.h>

#define PMU_INFORM2        0x808
#define PMU_INFORM3        0x80C
#define SEC_POWER_RESET    0x12345678
#define SEC_REBOOT_NORMAL  0x12345670

STATIC VOID  *mPmu;

STATIC
VOID
EFIAPI
ResetVirtualAddressChange (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  if (EFI_ERROR (gRT->ConvertPointer (0, &mPmu))) {
    mPmu = NULL;
  }
}

EFI_STATUS
EFIAPI
Exynos8895ResetSystemLibConstructor (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_GCD_MEMORY_SPACE_DESCRIPTOR  Descriptor;
  EFI_EVENT                        Event;
  EFI_STATUS                       Status;
  UINT64                           Attributes;

  Attributes = EFI_MEMORY_UC | EFI_MEMORY_RUNTIME;
  Status = gDS->GetMemorySpaceDescriptor (EXYNOS8895_PMU_BASE, &Descriptor);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  if (Descriptor.GcdMemoryType == EfiGcdMemoryTypeNonExistent) {
    Status = gDS->AddMemorySpace (
                    EfiGcdMemoryTypeMemoryMappedIo,
                    EXYNOS8895_PMU_BASE,
                    EFI_PAGE_SIZE,
                    Attributes
                    );
    if (EFI_ERROR (Status)) {
      return Status;
    }
  } else if (Descriptor.GcdMemoryType != EfiGcdMemoryTypeMemoryMappedIo) {
    return EFI_UNSUPPORTED;
  }

  Status = gDS->SetMemorySpaceAttributes (EXYNOS8895_PMU_BASE, EFI_PAGE_SIZE, Attributes);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  mPmu = (VOID *)(UINTN)EXYNOS8895_PMU_BASE;
  return gBS->CreateEventEx (
                EVT_NOTIFY_SIGNAL,
                TPL_NOTIFY,
                ResetVirtualAddressChange,
                NULL,
                &gEfiEventVirtualAddressChangeGuid,
                &Event
                );
}

VOID
EFIAPI
ResetCold (
  VOID
  )
{
  ARM_MONITOR_ARGS  Args = { 0 };
  UINTN             Pmu;

  if (mPmu != NULL) {
    Pmu = (UINTN)mPmu;
    MmioWrite32 (Pmu + PMU_INFORM2, SEC_POWER_RESET);
    MmioWrite32 (Pmu + PMU_INFORM3, SEC_REBOOT_NORMAL);
    ArmDataSynchronizationBarrier ();
    MmioWrite32 (Pmu + EXYNOS_PMU_SWRESET, EXYNOS_PMU_SWRESET_VALUE);
    ArmDataSynchronizationBarrier ();
  }

  Args.Arg0 = ARM_SMC_ID_PSCI_SYSTEM_RESET;
  ArmMonitorCall (&Args);
}

VOID
EFIAPI
ResetWarm (
  VOID
  )
{
  ResetCold ();
}

VOID
EFIAPI
ResetShutdown (
  VOID
  )
{
  ARM_MONITOR_ARGS  Args = { 0 };

  Args.Arg0 = ARM_SMC_ID_PSCI_SYSTEM_OFF;
  ArmMonitorCall (&Args);
}

VOID
EFIAPI
ResetPlatformSpecific (
  IN UINTN  DataSize,
  IN VOID   *ResetData
  )
{
  ResetCold ();
}

VOID
EFIAPI
ResetSystem (
  IN EFI_RESET_TYPE  ResetType,
  IN EFI_STATUS      ResetStatus,
  IN UINTN           DataSize,
  IN VOID            *ResetData OPTIONAL
  )
{
  switch (ResetType) {
    case EfiResetCold:
    case EfiResetWarm:
    case EfiResetPlatformSpecific:
      ResetCold ();
      break;
    case EfiResetShutdown:
      ResetShutdown ();
      break;
    default:
      break;
  }
}
