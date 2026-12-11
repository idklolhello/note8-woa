/** Standalone G3D / Mali-G71 probe launcher for recovery-only diagnostic builds.
    SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#if EXYNOS_GPU_PROBE_ONLY
#include "../../../out/gpu-probe/GpuProbeImage.h"

STATIC EFI_TEXT_STRING mGpuProbeOutputString;

STATIC
EFI_STATUS
EFIAPI
GpuProbeOutputString (
  IN EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL  *This,
  IN CHAR16                           *String
  )
{
  CHAR8 Byte;

  while (*String != L'\0') {
    Byte = (*String <= 0x7F) ? (CHAR8)*String : '?';
    SerialPortWrite ((UINT8 *)&Byte, sizeof (Byte));
    String++;
  }

  return EFI_SUCCESS;
}

STATIC
VOID
RunGpuProbe (
  VOID
  )
{
  EFI_HANDLE Image;
  EFI_STATUS Status;

  if (!RecoveryResetAvailable ()) {
    DEBUG ((DEBUG_ERROR, "GPUPROBE skipped: DFD active\n"));
    return;
  }

  DEBUG ((DEBUG_INFO, "GPUPROBE loading\n"));
  Status = gBS->LoadImage (
                  FALSE,
                  gImageHandle,
                  NULL,
                  (VOID *)mGpuProbeImage,
                  sizeof (mGpuProbeImage),
                  &Image
                  );
  if (!EFI_ERROR (Status)) {
    mGpuProbeOutputString = gST->ConOut->OutputString;
    gST->ConOut->OutputString = GpuProbeOutputString;
    Status = gBS->StartImage (Image, NULL, NULL);
    gST->ConOut->OutputString = mGpuProbeOutputString;
  }
  DEBUG ((DEBUG_INFO, "GPUPROBE result=%r\n", Status));
  ResetToRecovery (TRUE);
}
#endif
