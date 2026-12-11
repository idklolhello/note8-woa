/** Standalone WLAN probe launcher for recovery-only diagnostic builds.
    SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#if EXYNOS_WLAN_PROBE_ONLY
#include "../../../out/wlan-probe/WlanProbeImage.h"

STATIC EFI_TEXT_STRING mWlanProbeOutputString;

STATIC
EFI_STATUS
EFIAPI
WlanProbeOutputString (
  IN EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL  *This,
  IN CHAR16                           *String
  )
{
  // Preserve the standalone application's console output across the warm reset.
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
RunWlanProbe (
  VOID
  )
{
  EFI_HANDLE Image;
  EFI_STATUS Status;

  if (!RecoveryResetAvailable ()) {
    DEBUG ((DEBUG_ERROR, "WLANPROBE skipped: DFD active\n"));
    return;
  }

  DEBUG ((DEBUG_INFO, "WLANPROBE loading\n"));
  Status = gBS->LoadImage (
                  FALSE,
                  gImageHandle,
                  NULL,
                  (VOID *)mWlanProbeImage,
                  sizeof (mWlanProbeImage),
                  &Image
                  );
  if (!EFI_ERROR (Status)) {
    mWlanProbeOutputString = gST->ConOut->OutputString;
    gST->ConOut->OutputString = WlanProbeOutputString;
    Status = gBS->StartImage (Image, NULL, NULL);
    gST->ConOut->OutputString = mWlanProbeOutputString;
  }
  DEBUG ((DEBUG_INFO, "WLANPROBE result=%r\n", Status));
  ResetToRecovery (TRUE);
}
#endif
