/** @file
  Boot manager policy for Exynos 8895.

  ArmPkg's version is built around a serial console and PCI root bridges. This
  device has neither: the only output is the panel behind SimpleFbDxe's Graphics
  Output Protocol, the only input is the four buttons behind GpioKeysDxe, and
  the serial port is deliberately left alone during bring-up. So this connects
  everything and names both of those as the console explicitly, rather than
  expecting the console variables to already say something useful - the variable
  store is emulated and starts empty on every boot.

  With a keyboard there is now something to answer a menu, so this also asks BDS
  to open the firmware UI rather than booting straight through to the Shell.

  It also paints bring-up bands, because until the console actually works there
  is no other way to tell whether the boot manager is running at all.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>
#include <IndustryStandard/ArmStdSmc.h>
#include <Library/ArmLib.h>
#include <Library/ArmSmcLib.h>
#include <IndustryStandard/Acpi65.h>
#include <IndustryStandard/RamStage.h>

#include <Guid/Acpi.h>
#include <Guid/EventGroup.h>
#include <Guid/GlobalVariable.h>

#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/DevicePathLib.h>
#include <Library/IoLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/SerialPortLib.h>
#include <Library/PlatformBootManagerLib.h>
#include <Library/UefiBootManagerLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Library/UefiLib.h>

#include <Protocol/GraphicsOutput.h>
#include <Protocol/LoadedImage.h>
#include <Protocol/SimpleTextIn.h>

#include <PlatformConfig.h>

#include "BootScreen.h"
#include "UsbProbe.h"
#include "FirmwareProbe.h"
#include "WlanProbe.h"
#include "GpuProbe.h"

//
// FILE_GUID of MdeModulePkg/Application/UiApp/UiApp.inf, declared in
// MdeModulePkg.dec as gUiAppFileGuid. This library uses it as the fallback
// boot option so BDS always has something to launch.
//
STATIC CONST EFI_GUID  mUiAppFileGuid = {
  0x462CAA21, 0x7614, 0x4503, { 0x83, 0x6E, 0x8A, 0xB6, 0xF4, 0x66, 0x23, 0x31 }
};

#define WINDOWS_LOADER_PATH L"\\EFI\\Microsoft\\Boot\\bootmgfw.efi"

//
// Bands, painted straight to the panel. The firmware's own bands run to 23;
// these carry on from there but reuse the top of the screen, which is already
// past being informative by this point in the boot.
//
#define BAND_PIXELS  EXYNOS8895_BAND_PIXELS
#define BAND_BYTES   EXYNOS8895_BAND_BYTES

/**
  Paint a band and make DECON show it.

  @param[in] Colour  BGRA pixel value.
  @param[in] Index   Band position from the top of the panel.
**/
STATIC
VOID
BringUpBand (
  IN UINT32  Colour,
  IN UINTN   Index
  )
{
#if EXYNOS_BOOT_DIAGNOSTICS
  UINT32  *Band;
  UINTN   Pixel;
  UINT32  Control;

  Band = (UINT32 *)(UINTN)(0xCC000000ULL + Index * BAND_BYTES);

  for (Pixel = 0; Pixel < BAND_PIXELS; Pixel++) {
    Band[Pixel] = Colour;
  }

  //
  // The panel is in MIPI command mode, so pixels alone change nothing.
  //
  Control  = MmioRead32 (EXYNOS8895_DECON_F_BASE + EXYNOS_DECON_HW_SW_TRIG_CONTROL);
  Control &= ~(UINT32)EXYNOS_DECON_HW_TRIG_MASK_DECON;
  Control |= EXYNOS_DECON_HW_TRIG_EN;
  MmioWrite32 (EXYNOS8895_DECON_F_BASE + EXYNOS_DECON_HW_SW_TRIG_CONTROL, Control);

  MmioWrite32 (
    EXYNOS8895_DECON_F_BASE + EXYNOS_DECON_SHADOW_REG_UPDATE_REQ,
    EXYNOS_DECON_SHADOW_UPDATE_GLOBAL
    );
#else
  (VOID)Colour;
  (VOID)Index;
#endif
}

/**
  Add every handle carrying a protocol to one of the console variables.

  Done by walking the handles rather than trusting a hardcoded device path, so
  it keeps working if the display or keyboard driver changes shape.

  Handles with no device path are skipped, which is what keeps ConSplitter's own
  virtual console - it carries the text input protocol too - from being named as
  one of its own children.

  @param[in] Protocol     What makes a handle interesting.
  @param[in] ConsoleType  Which console variable to add it to.
**/
STATIC
VOID
RegisterConsoleDevices (
  IN CONST EFI_GUID  *Protocol,
  IN CONSOLE_TYPE    ConsoleType
  )
{
  EFI_STATUS                Status;
  UINTN                     HandleCount;
  EFI_HANDLE                *Handles;
  UINTN                     Index;
  EFI_DEVICE_PATH_PROTOCOL  *DevicePath;

  Status = gBS->LocateHandleBuffer (
                  ByProtocol,
                  (EFI_GUID *)Protocol,
                  NULL,
                  &HandleCount,
                  &Handles
                  );
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "%a: nothing produces %g: %r\n", __func__, Protocol, Status));
    return;
  }

  for (Index = 0; Index < HandleCount; Index++) {
    DevicePath = DevicePathFromHandle (Handles[Index]);
    if (DevicePath == NULL) {
      continue;
    }

    EfiBootManagerUpdateConsoleVariable (ConsoleType, DevicePath, NULL);
  }

  gBS->FreePool (Handles);
}

/**
  Allow boot-protocol USB keyboards to join ConIn when enumeration finishes.

  UsbBusDxe enumerates on a timer, so the first ConnectAll/handle scan may see
  only the buttons. ConPlatformDxe matches USB class short-form paths when a
  keyboard arrives; registering this before connecting drivers avoids relying
  on discovery timing or a particular physical port/device identity.
**/
STATIC
VOID
RegisterUsbKeyboardConsole (
  VOID
  )
{
  struct {
    USB_CLASS_DEVICE_PATH     Usb;
    EFI_DEVICE_PATH_PROTOCOL  End;
  } KeyboardPath;
  EFI_STATUS  Status;

  ZeroMem (&KeyboardPath, sizeof (KeyboardPath));
  KeyboardPath.Usb.Header.Type    = MESSAGING_DEVICE_PATH;
  KeyboardPath.Usb.Header.SubType = MSG_USB_CLASS_DP;
  SetDevicePathNodeLength (&KeyboardPath.Usb.Header, sizeof (KeyboardPath.Usb));
  KeyboardPath.Usb.VendorId       = 0xFFFF;
  KeyboardPath.Usb.ProductId      = 0xFFFF;
  KeyboardPath.Usb.DeviceClass    = 0x03; // HID
  KeyboardPath.Usb.DeviceSubClass = 0x01; // Boot interface
  KeyboardPath.Usb.DeviceProtocol = 0x01; // Keyboard
  SetDevicePathEndNode (&KeyboardPath.End);
  Status = EfiBootManagerUpdateConsoleVariable (
             ConIn, &KeyboardPath.Usb.Header, NULL);
  DEBUG ((DEBUG_INFO, "%a: USB keyboard ConIn policy: %r\n", __func__, Status));
}

/**
  Name the panel and the buttons as the console.
**/
STATIC
VOID
RegisterConsoles (
  VOID
  )
{
  RegisterConsoleDevices (&gEfiGraphicsOutputProtocolGuid, ConOut);
  RegisterConsoleDevices (&gEfiGraphicsOutputProtocolGuid, ErrOut);
  RegisterConsoleDevices (&gEfiSimpleTextInProtocolGuid, ConIn);
}

/**
  Give a proper name to anything with a default loader on it.

  BDS makes a boot option for every block device by itself, but names them from
  the device path, and a vendor node it cannot classify comes out as "UEFI
  Non-Block Boot Device" - three of them once the Ventoy disk has an MBR and two
  partitions, with nothing to say which is which.

  So each file system that actually carries \EFI\BOOT\BOOTAA64.EFI gets an
  option of its own with a name someone can read. This is not Ventoy-specific:
  a USB stick with a loader on it will get the same treatment once USB works.

  @param[in] Description  What to call it in the menu.
**/
STATIC
VOID
RegisterLoaderBootOptions (
  IN CHAR16  *Description
  )
{
  EFI_STATUS                       Status;
  UINTN                            HandleCount;
  EFI_HANDLE                       *Handles;
  UINTN                            Index;
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL  *FileSystem;
  EFI_FILE_PROTOCOL                *Root;
  EFI_FILE_PROTOCOL                *File;
  EFI_DEVICE_PATH_PROTOCOL         *DevicePath;
  EFI_BOOT_MANAGER_LOAD_OPTION     Option;
  EFI_BOOT_MANAGER_LOAD_OPTION     *Existing;
  UINTN                            ExistingCount;

  Status = gBS->LocateHandleBuffer (
                  ByProtocol,
                  &gEfiSimpleFileSystemProtocolGuid,
                  NULL,
                  &HandleCount,
                  &Handles
                  );
  if (EFI_ERROR (Status)) {
    return;
  }

  for (Index = 0; Index < HandleCount; Index++) {
    Status = gBS->HandleProtocol (
                    Handles[Index],
                    &gEfiSimpleFileSystemProtocolGuid,
                    (VOID **)&FileSystem
                    );
    if (EFI_ERROR (Status)) {
      continue;
    }

    Status = FileSystem->OpenVolume (FileSystem, &Root);
    if (EFI_ERROR (Status)) {
      continue;
    }

    Status = Root->Open (Root, &File, WINDOWS_LOADER_PATH, EFI_FILE_MODE_READ, 0);
    if (EFI_ERROR (Status)) {
      Root->Close (Root);
      continue;
    }

    File->Close (File);
    Root->Close (Root);

    DevicePath = FileDevicePath (Handles[Index], WINDOWS_LOADER_PATH);
    if (DevicePath == NULL) {
      continue;
    }

    Status = EfiBootManagerInitializeLoadOption (
               &Option,
               LoadOptionNumberUnassigned,
               LoadOptionTypeBoot,
               LOAD_OPTION_ACTIVE,
               Description,
               DevicePath,
               NULL,
               0
               );
    FreePool (DevicePath);

    if (EFI_ERROR (Status)) {
      continue;
    }

    Existing = EfiBootManagerGetLoadOptions (&ExistingCount, LoadOptionTypeBoot);
    if (EfiBootManagerFindLoadOption (&Option, Existing, ExistingCount) < 0) {
      EfiBootManagerAddLoadOptionVariable (&Option, MAX_UINTN);
      DEBUG ((DEBUG_INFO, "%a: registered \"%s\"\n", __func__, Description));
    }

    EfiBootManagerFreeLoadOptions (Existing, ExistingCount);
    EfiBootManagerFreeLoadOption (&Option);
  }

  gBS->FreePool (Handles);
}

/** Read-only verification of a kernel-owned RAM block across warm reboot. */
STATIC BOOLEAN
ProbeRamCanary (VOID)
{
  struct {
    UINT8 Magic[8]; UINT32 Version; UINT32 Size;
    UINT64 Physical; UINT64 Length; UINT32 DataCrc; UINT32 HeaderCrc;
  } Record;
  UINT32 Expected;
  UINT32 Actual;
  EFI_STATUS Status;
  CopyMem (&Record, (VOID *)(UINTN)EXYNOS8895_RAM_STAGE_ROOT, sizeof (Record));
  if (CompareMem (Record.Magic, "EFIRAM01", 8) != 0) {
    Print (L"RAM handoff: no marker\r\n");
    return FALSE;
  }
  Expected = Record.HeaderCrc;
  Record.HeaderCrc = 0;
  Status = gBS->CalculateCrc32 (&Record, sizeof (Record), &Actual);
  if (EFI_ERROR (Status) || Actual != Expected || Record.Version != 1 ||
      Record.Size != sizeof (Record) || Record.Length != SIZE_1MB ||
      Record.Physical > MAX_UINT64 - SIZE_1MB ||
      Record.Physical % EFI_PAGE_SIZE != 0 ||
      !((Record.Physical >= 0x90000000ULL && Record.Physical + SIZE_1MB <= 0xBC800000ULL) ||
        (Record.Physical >= 0xCD100000ULL && Record.Physical + SIZE_1MB <= 0x100000000ULL) ||
        (Record.Physical >= 0x880000000ULL && Record.Physical + SIZE_1MB <= 0x900000000ULL))) {
    Print (L"RAM handoff: invalid marker\r\n");
    return TRUE;
  }
  Status = gBS->CalculateCrc32 ((VOID *)(UINTN)Record.Physical, SIZE_1MB, &Actual);
  Print (L"RAM handoff: %s at %lX CRC %08X expected %08X\r\n",
         !EFI_ERROR (Status) && Actual == Record.DataCrc ? L"PASS" : L"FAIL",
         Record.Physical, Actual, Record.DataCrc);
  DEBUG ((DEBUG_INFO, "RAM handoff physical %lX CRC %08X expected %08X status %r\n",
          Record.Physical, Actual, Record.DataCrc, Status));
  return TRUE;
}

/** Keep the staging result visible alongside the Windows launch result. */
STATIC BOOLEAN
PrintRamStageReport (VOID)
{
  STATIC CONST EFI_GUID Guid = RAM_STAGE_REPORT_GUID;
  RAM_STAGE_REPORT *Report;
  EFI_STATUS Status;
  UINT8 Magic[8];
  CopyMem (Magic, (VOID *)(UINTN)EXYNOS8895_RAM_STAGE_ROOT, sizeof (Magic));
  if (CompareMem (Magic, "EFIRAM02", 8) != 0) { return TRUE; }
  Status = EfiGetSystemConfigurationTable ((EFI_GUID *)&Guid, (VOID **)&Report);
  if (EFI_ERROR (Status)) {
    Print (L"WinPE RAM stage: driver report missing %r\r\n", Status);
    return FALSE;
  }
  Print (L"WinPE RAM stage: header %r disk %r heap %r\r\n",
         (EFI_STATUS)Report->HeaderStatus, (EFI_STATUS)Report->DiskStatus,
         (EFI_STATUS)Report->HeapStatus);
  Print (L"disk %lX bytes %lu CRC %08X expected %08X\r\n",
         Report->Record.DiskPhysical, Report->Record.DiskSize,
         (UINT32)Report->Reserved, Report->Record.DiskCrc);
  Print (L"extra RAM %lX bytes %lu\r\n", Report->Record.HeapPhysical, Report->Record.HeapSize);
  return !EFI_ERROR ((EFI_STATUS)Report->HeaderStatus) &&
         !EFI_ERROR ((EFI_STATUS)Report->DiskStatus) &&
         !EFI_ERROR ((EFI_STATUS)Report->HeapStatus);
}

// Loader handoff notification: do not replace boot/runtime service entries.
// In particular, a runtime GetTime callback must remain in runtime memory
// throughout loading, not merely be restored just before ExitBootServices.
STATIC VOID EFIAPI
LoaderExitNotify (EFI_EVENT Event, VOID *Context)
{
  STATIC CONST CHAR8 Marker[] = "\nLoaderHandoff EXIT_BOOT_SERVICES_EVENT\n";
  // Fixed pstore ring only: no allocations, console calls or boot services.
  SerialPortWrite ((UINT8 *)Marker, sizeof (Marker) - 1);
}

STATIC BOOLEAN
IsEmbeddedDiskHandle (
  IN EFI_HANDLE  Handle
  )
{
  STATIC CONST EFI_GUID  EmbeddedGuid = {
    0x8c1f6f6a, 0x5d2b, 0x4a7e, { 0xb3, 0x4c, 0x21, 0x9e, 0x77, 0x0a, 0x5d, 0x62 }
  };
  EFI_DEVICE_PATH_PROTOCOL  *DevPath;
  VENDOR_DEVICE_PATH        *Vendor;

  DevPath = DevicePathFromHandle (Handle);
  if (DevPath == NULL ||
      DevicePathType (DevPath) != HARDWARE_DEVICE_PATH ||
      DevicePathSubType (DevPath) != HW_VENDOR_DP ||
      DevicePathNodeLength (DevPath) < sizeof (VENDOR_DEVICE_PATH)) {
    return FALSE;
  }
  Vendor = (VENDOR_DEVICE_PATH *)DevPath;
  return CompareGuid (&Vendor->Guid, &EmbeddedGuid);
}

// The Windows loader owns the framebuffer after StartImage.
STATIC VOID
ClearWindowsBootFrame (
  VOID
  )
{
  EFI_GRAPHICS_OUTPUT_PROTOCOL   *Gop;
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL  Black = { 0, 0, 0, 0 };

  if (gST->ConOut != NULL) {
    gST->ConOut->EnableCursor (gST->ConOut, FALSE);
  }

  if (!EFI_ERROR (gBS->LocateProtocol (&gEfiGraphicsOutputProtocolGuid, NULL, (VOID **)&Gop)) &&
      Gop->Mode != NULL && Gop->Mode->Info != NULL &&
      !EFI_ERROR (Gop->Blt (Gop, &Black, EfiBltVideoFill, 0, 0, 0, 0,
                           Gop->Mode->Info->HorizontalResolution,
                           Gop->Mode->Info->VerticalResolution, 0))) {
    return;
  }

  if (gST->ConOut != NULL) {
    gST->ConOut->ClearScreen (gST->ConOut);
  }
}

/**
  Keep the Windows loader's return status visible during bring-up.

  Boot Manager redraws immediately when an application returns. This temporary
  diagnostic launches the embedded loader after the USB screen, prints both
  firmware and application status, then waits before allowing menu redraw.
**/
STATIC
VOID
ProbeWindowsLoader (
  IN BOOLEAN  DiagnosticBoot
  )
{
  EFI_STATUS  Status;
  EFI_HANDLE  *Handles;
  EFI_HANDLE  LoadedImage;
  EFI_EVENT   ExitEvent;
  UINTN       Count;
  UINTN       Index;
  UINTN       Pass;
  UINTN       ExitDataSize;
  UINTN       Character;
  BOOLEAN     FoundLoader;
  BOOLEAN     StagedWinPe;
  CHAR16      *ExitData;
  EFI_DEVICE_PATH_PROTOCOL  *Path;
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL  *Fs;
  EFI_FILE_PROTOCOL  *Root;
  EFI_FILE_PROTOCOL  *File;

  FoundLoader = FALSE;
  StagedWinPe = (CompareMem ((CONST VOID *)(UINTN)EXYNOS8895_RAM_STAGE_ROOT, "EFIRAM02", 8) == 0);
  if (DiagnosticBoot) {
    Print (L"\r\nWindows loader diagnostic (staged=%u)\r\n", (UINT32)StagedWinPe);
  }
  Status = gBS->LocateHandleBuffer (ByProtocol,
                  &gEfiSimpleFileSystemProtocolGuid, NULL, &Count, &Handles);
  if (EFI_ERROR (Status)) {
    Print (L"Find filesystem: %r\r\n", Status);
  } else {
    Status = EFI_NOT_FOUND;
    for (Pass = 0; Pass < (StagedWinPe ? 1U : 2U) && !FoundLoader; Pass++) {
      BOOLEAN WantEmbedded = StagedWinPe ? TRUE : (Pass == 1);
      for (Index = 0; Index < Count; Index++) {
        if (IsEmbeddedDiskHandle (Handles[Index]) != WantEmbedded) {
          continue;
        }
        if (EFI_ERROR (gBS->HandleProtocol (Handles[Index],
                         &gEfiSimpleFileSystemProtocolGuid, (VOID **)&Fs))) {
          continue;
        }
        if (EFI_ERROR (Fs->OpenVolume (Fs, &Root))) {
          continue;
        }
        Status = Root->Open (Root, &File, WINDOWS_LOADER_PATH,
                             EFI_FILE_MODE_READ, 0);
        Root->Close (Root);
        if (EFI_ERROR (Status)) {
          continue;
        }
        File->Close (File);
        FoundLoader = TRUE;
        DEBUG ((DEBUG_INFO, "WINLOAD launching handle=%u embedded=%u staged=%u\n",
                (UINT32)Index, (UINT32)WantEmbedded, (UINT32)StagedWinPe));
        Path = FileDevicePath (Handles[Index], WINDOWS_LOADER_PATH);
        if (Path == NULL) {
          Status = EFI_OUT_OF_RESOURCES;
          break;
        }
        LoadedImage = NULL;
        Status = gBS->LoadImage (FALSE, gImageHandle, Path, NULL, 0, &LoadedImage);
        FreePool (Path);
        if (DiagnosticBoot || EFI_ERROR (Status)) {
          if (!DiagnosticBoot) {
            gST->ConOut->ClearScreen (gST->ConOut);
          }
          Print (L"LoadImage: %r\r\n", Status);
        }
        DEBUG ((DEBUG_INFO, "%a: LoadImage: %r\n", __func__, Status));
        if (!EFI_ERROR (Status)) {
          ExitData = NULL;
          ExitDataSize = 0;
          ExitEvent = NULL;
          Status = gBS->CreateEventEx (EVT_NOTIFY_SIGNAL, TPL_NOTIFY, LoaderExitNotify,
                                      NULL, &gEfiEventExitBootServicesGuid, &ExitEvent);
          DEBUG ((DEBUG_INFO, "LoaderHandoff notification registration: %r\n", Status));
          if (!DiagnosticBoot) {
            ClearWindowsBootFrame ();
          }
          Status = gBS->StartImage (LoadedImage, &ExitDataSize, &ExitData);
          if (ExitEvent != NULL) { gBS->CloseEvent (ExitEvent); }
          if (!DiagnosticBoot) {
            gST->ConOut->ClearScreen (gST->ConOut);
          }
          Print (L"\r\nStartImage returned: %r\r\n", Status);
          DEBUG ((DEBUG_INFO, "%a: StartImage: %r\n", __func__, Status));
          if (ExitData != NULL) {
            // ExitData starts with a CHAR16 string; use the returned buffer size
            // to bound printing even if an application omitted its terminator.
            Print (L"ExitData: ");
            for (Character = 0; Character < ExitDataSize / sizeof (CHAR16); Character++) {
              if (ExitData[Character] == L'\0') {
                break;
              }
              Print (L"%c", ExitData[Character]);
            }
            Print (L"\r\n");
            FreePool (ExitData);
          }
        }
        break;
      }
    }
    gBS->FreePool (Handles);
    if (!FoundLoader) {
      if (!DiagnosticBoot) {
        gST->ConOut->ClearScreen (gST->ConOut);
      }
      Print (L"Windows loader file not found.\r\n");
    }
  }
  Print (L"Press a key for the menu (or wait 30 seconds).\r\n");
  WaitForKeyOrTimeout ();
}

/**
  Ask BDS to open the firmware UI on this boot.

  EFI_OS_INDICATIONS_BOOT_TO_FW_UI is the architectural way in - it is what an
  operating system sets to mean "reboot into setup" - and BdsEntry reads it
  immediately after this library's AfterConsole hook returns, launches the boot
  manager menu, and clears the bit again.

  Going through the variable rather than calling EfiBootManagerBoot on the menu
  from here keeps BDS in charge of the order things happen in: the menu comes up
  before the boot timeout starts counting, and everything after it - SysPrep
  options, BootOrder, the Shell - still runs exactly as it would have.

  The bit does not survive: this variable store is the emulated one, so it is
  set again on every boot, and any boot where the menu is not wanted is a matter
  of taking this call out.
**/
STATIC
VOID
RequestFirmwareUi (
  VOID
  )
{
  EFI_STATUS  Status;
  UINT64      OsIndications;

  OsIndications = EFI_OS_INDICATIONS_BOOT_TO_FW_UI;

  Status = gRT->SetVariable (
                  EFI_OS_INDICATIONS_VARIABLE_NAME,
                  &gEfiGlobalVariableGuid,
                  EFI_VARIABLE_NON_VOLATILE | EFI_VARIABLE_BOOTSERVICE_ACCESS |
                  EFI_VARIABLE_RUNTIME_ACCESS,
                  sizeof (OsIndications),
                  &OsIndications
                  );
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "%a: cannot ask for the firmware UI: %r\n", __func__, Status));
  }
}

/**
  Create a boot option for a file in the firmware volume this driver came from.

  BDS boots what the BootOrder variable names, and nothing else. A volume with
  no boot option at all makes the boot manager run to the end of an empty list
  and give up with "Nothing to boot. Firmware is up", so the setup application
  is registered as a last resort.

  The variable store is emulated and starts empty on every boot, so this has to
  happen on every boot too, not once at first run.

  @param[in] FileGuid     Name GUID of the file inside the volume.
  @param[in] Description  Label shown in the boot menu.

  @retval EFI_SUCCESS  The option exists, whether it was just added or already
                       present.
**/
STATIC
EFI_STATUS
RegisterFvBootOption (
  IN CONST EFI_GUID  *FileGuid,
  IN CHAR16          *Description
  )
{
  EFI_STATUS                         Status;
  EFI_BOOT_MANAGER_LOAD_OPTION       NewOption;
  EFI_BOOT_MANAGER_LOAD_OPTION       *BootOptions;
  UINTN                              BootOptionCount;
  MEDIA_FW_VOL_FILEPATH_DEVICE_PATH  FileNode;
  EFI_LOADED_IMAGE_PROTOCOL          *LoadedImage;
  EFI_DEVICE_PATH_PROTOCOL           *DevicePath;
  INTN                               OptionIndex;

  //
  // Build the path as "the volume this driver was loaded from" plus the file
  // name. BdsDxe and the Shell live in the same volume, so its device handle
  // is the right root and nothing has to be hardcoded.
  //
  Status = gBS->HandleProtocol (
                  gImageHandle,
                  &gEfiLoadedImageProtocolGuid,
                  (VOID **)&LoadedImage
                  );
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "%a: no loaded image: %r\n", __func__, Status));
    return Status;
  }

  EfiInitializeFwVolDevicepathNode (&FileNode, FileGuid);

  DevicePath = DevicePathFromHandle (LoadedImage->DeviceHandle);
  if (DevicePath == NULL) {
    DEBUG ((DEBUG_ERROR, "%a: the firmware volume has no device path\n", __func__));
    return EFI_NOT_FOUND;
  }

  DevicePath = AppendDevicePathNode (
                 DevicePath,
                 (EFI_DEVICE_PATH_PROTOCOL *)&FileNode
                 );
  if (DevicePath == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }

  Status = EfiBootManagerInitializeLoadOption (
             &NewOption,
             LoadOptionNumberUnassigned,
             LoadOptionTypeBoot,
             LOAD_OPTION_ACTIVE,
             Description,
             DevicePath,
             NULL,
             0
             );
  FreePool (DevicePath);

  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "%a: cannot build the load option: %r\n", __func__, Status));
    return Status;
  }

  BootOptions = EfiBootManagerGetLoadOptions (&BootOptionCount, LoadOptionTypeBoot);
  OptionIndex = EfiBootManagerFindLoadOption (&NewOption, BootOptions, BootOptionCount);

  if (OptionIndex < 0) {
    Status = EfiBootManagerAddLoadOptionVariable (&NewOption, MAX_UINTN);
    DEBUG ((DEBUG_INFO, "%a: registered \"%s\": %r\n", __func__, Description, Status));
  } else {
    Status = EFI_SUCCESS;
  }

  EfiBootManagerFreeLoadOption (&NewOption);
  EfiBootManagerFreeLoadOptions (BootOptions, BootOptionCount);

  return Status;
}

/**
  Called before the console devices are connected.
**/
VOID
EFIAPI
PlatformBootManagerBeforeConsole (
  VOID
  )
{
  if (MmioRead32 (EXYNOS8895_PMU_BASE + 0x0810) == 0x57445452U) {
    STATIC CONST CHAR8 WdtMsg[] = "\nWDT_AUTO_RECOVERY: rebooting to TWRP\n";
    MmioWrite32 (EXYNOS8895_PMU_BASE + 0x0810, 0U);
    SerialPortWrite ((UINT8 *)WdtMsg, sizeof (WdtMsg) - 1);
    MmioWrite32 (EXYNOS8895_PMU_BASE + 0x0808, 0x12345678U);
    MmioWrite32 (EXYNOS8895_PMU_BASE + 0x080C, 0x12345674U);
    MemoryFence ();
    MmioWrite32 (EXYNOS8895_PMU_BASE + 0x0400, 1U);
    while (TRUE) {
    }
  }

  // Band 26, BLUE: the boot manager is running. Painted well below the SEC and
  // DXE markers so nothing else can be mistaken for it - the earlier attempt
  // used band 0, which the architectural-protocol watchers also repaint.
  BringUpBand (0x000000FF, 26);

  //
  // Say that DXE is over, before anything tries to load an image.
  //
  // Nothing else does it: BdsDxe never signals this group, it is left to the
  // platform, and this library did not. The cost is not obvious until something
  // outside the firmware volume is loaded, because SecurityStubDxe defers every
  // third-party image until the event arrives - Defer3rdPartyImageLoad returns
  // EFI_ACCESS_DENIED and the image never runs at all.
  //
  // Which is exactly what happened to both loaders that were tried here. Images
  // built into the firmware volume were never affected, because those are not
  // third-party by that definition, so the firmware looked entirely healthy
  // while refusing to start anything it had not built itself.
  //
  EfiEventGroupSignal (&gEfiEndOfDxeEventGroupGuid);

  //
  // Bind drivers to everything. GraphicsConsoleDxe only attaches to a graphics
  // device once something connects it, and with no PCI bus and no serial there
  // is nothing else here to do the connecting.
  //
  RegisterUsbKeyboardConsole ();
  EfiBootManagerConnectAll ();

  RegisterConsoles ();

  // Band 1: consoles registered, about to hand back to BDS.
  BringUpBand (0x0000FF00, 27);
}

/** Display the core ACPI publication before the USB bring-up screen. */
STATIC
VOID
PrintAcpiSummary (
  VOID
  )
{
  EFI_STATUS Status;
  EFI_ACPI_6_5_ROOT_SYSTEM_DESCRIPTION_POINTER *Rsdp;
  EFI_ACPI_DESCRIPTION_HEADER *Xsdt;
  EFI_ACPI_DESCRIPTION_HEADER *Table;
  UINT64 Address;
  UINTN Count;
  UINTN Index;
  CHAR8 Signature[5];

  Status = EfiGetSystemConfigurationTable (&gEfiAcpi20TableGuid, (VOID **)&Rsdp);
  if (EFI_ERROR (Status) || (Rsdp == NULL) || (Rsdp->XsdtAddress == 0)) {
    Print (L"ACPI: no published XSDT (%r)\r\n", Status);
    DEBUG ((DEBUG_ERROR, "ACPI-LATE no XSDT %r\n", Status));
    return;
  }

  Xsdt = (VOID *)(UINTN)Rsdp->XsdtAddress;
  if ((Xsdt->Signature != EFI_ACPI_6_5_EXTENDED_SYSTEM_DESCRIPTION_TABLE_SIGNATURE) ||
      (Xsdt->Length < sizeof (*Xsdt)) || (Xsdt->Length > SIZE_64KB) ||
      (((Xsdt->Length - sizeof (*Xsdt)) % sizeof (Address)) != 0)) {
    Print (L"ACPI: malformed XSDT\r\n");
    return;
  }

  Count = (Xsdt->Length - sizeof (*Xsdt)) / sizeof (Address);
  DEBUG ((DEBUG_INFO, "ACPI-LATE XSDT=%lX count=%u\n", Rsdp->XsdtAddress, (UINT32)Count));
  Print (L"ACPI XSDT: %u table(s):", (UINT32)Count);
  for (Index = 0; Index < Count; Index++) {
    CopyMem (&Address, (UINT8 *)Xsdt + sizeof (*Xsdt) + Index * sizeof (Address), sizeof (Address));
    if (Address == 0) {
      Print (L" NULL");
      continue;
    }

    Table = (VOID *)(UINTN)Address;
    CopyMem (Signature, &Table->Signature, 4);
    Signature[4] = 0;
    Print (L" %a", Signature);
    DEBUG ((DEBUG_INFO, "ACPI-LATE table=%a address=%lX length=%u\n",
            Signature, Address, Table->Length));
    if (Table->Signature == EFI_ACPI_6_5_MULTIPLE_APIC_DESCRIPTION_TABLE_SIGNATURE &&
        Table->Length >= sizeof (EFI_ACPI_6_5_MULTIPLE_APIC_DESCRIPTION_TABLE_HEADER)) {
      UINTN   Off = sizeof (EFI_ACPI_6_5_MULTIPLE_APIC_DESCRIPTION_TABLE_HEADER);
      UINT32  TotalCpus = 0, EnabledCpus = 0, EnabledMask = 0;
      while (Off + 2 <= Table->Length) {
        UINT8  *Rec = (UINT8 *)Table + Off;
        UINT8   RecLen = Rec[1];
        if (RecLen < 2 || Off + RecLen > Table->Length) {
          break;
        }
        if (Rec[0] == EFI_ACPI_6_5_GIC && RecLen >= sizeof (EFI_ACPI_6_5_GIC_STRUCTURE)) {
          EFI_ACPI_6_5_GIC_STRUCTURE  *Gic = (EFI_ACPI_6_5_GIC_STRUCTURE *)Rec;
          if ((Gic->Flags & EFI_ACPI_6_5_GIC_ENABLED) != 0 && TotalCpus < 32) {
            EnabledCpus++;
            EnabledMask |= (1U << TotalCpus);
          }
          TotalCpus++;
        }
        Off += RecLen;
      }
      DEBUG ((DEBUG_INFO, "ACPI-LATE CPUs=%u/%u mask=%02X\n",
              EnabledCpus, TotalCpus, EnabledMask));
      Print (L"(CPUs:%u/%u)", EnabledCpus, TotalCpus);
    }
  }

  Print (L"\r\n");
}

/**
  Called after the console devices are connected.
**/
VOID
EFIAPI
PlatformBootManagerAfterConsole (
  VOID
  )
{
  BOOLEAN      DiagnosticBoot;
  CONST VOID   *Handoff;

  // Band 2: the console stack is up. If this appears and the screen still does
  // not clear, the problem is inside GraphicsConsole rather than around it.
  BringUpBand (0x00FFFF00, 28);
  Handoff = (CONST VOID *)(UINTN)EXYNOS8895_RAM_STAGE_ROOT;
  DiagnosticBoot = EXYNOS_BOOT_DIAGNOSTICS || EXYNOS_PROBE_ONLY ||
                   EXYNOS_WLAN_PROBE_ONLY || EXYNOS_GPU_PROBE_ONLY ||
                   CompareMem (Handoff, "EFIRAM01", 8) == 0 ||
                   CompareMem (Handoff, "EFIRAM02", 8) == 0;
  if (DiagnosticBoot) {
    gST->ConOut->ClearScreen (gST->ConOut);
    Print (L"Sexynos-WOA - Galaxy S8 diagnostics\r\n");
    Print (L"Firmware relocated to 0x%lX\r\n", (UINT64)EXYNOS8895_UEFI_LOAD_ADDRESS);
    Print (L"Panel %ux%u via DECON in command mode\r\n",
           EXYNOS8895_PANEL_WIDTH, EXYNOS8895_PANEL_HEIGHT);
    PrintAcpiSummary ();
  }
#if EXYNOS_PROBE_ONLY
  RunFirmwareProbe ();
#endif
#if EXYNOS_WLAN_PROBE_ONLY
  RunWlanProbe ();
#endif
#if EXYNOS_GPU_PROBE_ONLY
  RunGpuProbe ();
#endif

  //
  // Give BDS something to boot. Without this the boot order is empty and the
  // firmware stops at PlatformBootManagerUnableToBoot.
  //
  RegisterFvBootOption (&mUiAppFileGuid, L"UEFI Settings");

  //
  // Turn whatever is plugged in into boot options.
  //
  // This is the platform's job, not BDS's - BdsEntry never calls it, it only
  // boots what BootOrder already names. Without it a USB stick with
  // \EFI\BOOT\BOOTAA64.EFI on it enumerates, gets a file system, appears in the
  // device manager, and still cannot be booted from, which is a confusing way
  // for the USB work to look broken when it is not.
  //
  RegisterLoaderBootOptions (L"Windows Boot Manager");

  EfiBootManagerRefreshAllBootOption ();

  if (!DiagnosticBoot) {
    switch (ShowBootScreen ()) {
      case BootScreenRecovery:
        if (RecoveryResetAvailable ()) {
          ResetToRecovery (FALSE);
        }
        gST->ConOut->ClearScreen (gST->ConOut);
        Print (L"TWRP reboot did not complete. Press a key for setup.\r\n");
        WaitForKeyOrTimeout ();
        break;
      case BootScreenSettings:
        gST->ConOut->ClearScreen (gST->ConOut);
        break;
      default:
        ProbeWindowsLoader (FALSE);
        break;
    }
    RequestFirmwareUi ();
    return;
  }

  //
  // Print the key map before the menu paints over it. There is nowhere else it
  // could be learned from: the buttons are not labelled with what they do here,
  // and the setup browser's own help line has no idea it is being driven by
  // four keys.
  //
  Print (L"\r\nVolume Up / Down    move\r\n");
  Print (L"Power               select\r\n");
  Print (L"Bixby               back\r\n");
  Print (L"Bixby + Vol Up/Down left / right\r\n");

  //
  // Bring-up scaffolding, and the reason this screen waits for a key rather
  // than counting down. Delete it, and its call, once USB is settled.
  //
  UsbProbeReport ();

  if (ProbeRamCanary ()) {
    Print (L"Photograph the RAM handoff result; key for menu.\r\n");
    WaitForKeyOrTimeout ();
  } else if (PrintRamStageReport ()) {
    ProbeWindowsLoader (TRUE);
  } else {
    Print (L"RAM stage failed; key for menu.\r\n");
    WaitForKeyOrTimeout ();
  }

  RequestFirmwareUi ();
}

/**
  Called while the boot timeout counts down.

  @param[in] TimeoutRemain  Seconds left.
**/
VOID
EFIAPI
PlatformBootManagerWaitCallback (
  IN UINT16  TimeoutRemain
  )
{
}

/**
  Called when nothing could be booted.
**/
VOID
EFIAPI
PlatformBootManagerUnableToBoot (
  VOID
  )
{
  BringUpBand (0x00FF0000, 29);

  Print (L"\r\nNothing to boot. Firmware is up; there is just no boot option.\r\n");

  CpuDeadLoop ();
}
