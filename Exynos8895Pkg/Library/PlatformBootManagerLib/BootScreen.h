/** @file
  The graphical entry point for the Exynos 8895 boot manager.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#ifndef EXYNOS_BOOT_SCREEN_H
#define EXYNOS_BOOT_SCREEN_H

typedef enum {
  BootScreenWindows,
  BootScreenSettings,
  BootScreenRecovery,
  BootScreenActionCount
} BOOT_SCREEN_ACTION;

// Failure to draw falls back to normal boot.
BOOT_SCREEN_ACTION
ShowBootScreen (
  VOID
  );

#endif
