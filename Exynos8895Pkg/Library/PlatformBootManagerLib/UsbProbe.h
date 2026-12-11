/** @file
  Bring-up scaffolding: report what state sboot leaves the USB block in.

  Temporary. It exists to answer one question - how much of the USB controller
  is already alive when UEFI takes over - and should be deleted once the host
  driver either works or is known not to need it.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#ifndef USB_PROBE_H_
#define USB_PROBE_H_

/**
  Read the USB registers and print what they say to the console.

  Reads only. Any register that is not answering - which is what an unclocked
  block on this SoC does - is reported as such rather than taking the firmware
  down with it.

  Waits for a key afterwards so the numbers can be read off the panel, since
  the alternative is a reboot into recovery for the pstore log.
**/
VOID
UsbProbeReport (
  VOID
  );

/**
  Wait for a key, or thirty seconds, whichever comes first.

  Shared with the loader scaffolding in PlatformBootManager.c, which needs the
  screen to stay as a loader left it.
**/
VOID
WaitForKeyOrTimeout (
  VOID
  );

#endif // USB_PROBE_H_
