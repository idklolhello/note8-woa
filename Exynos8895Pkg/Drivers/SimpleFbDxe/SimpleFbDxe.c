/** @file
  Graphics Output Protocol over the framebuffer that sboot leaves scanning out.

  DECON and the MIPI DSI link are already running when we take over: sboot has
  powered the s6e3ha6 panel, programmed the DECON windows and left a linear
  surface being refreshed. Re-initialising any of that from UEFI would mean
  reimplementing Samsung's display pipeline, so this driver does the cheap
  thing and just writes pixels into the buffer that is already live.

  Where that buffer sits is not in the device tree - the kernel never needs it,
  since DECON is reprogrammed from scratch on probe. It is, however, still in
  the hardware: the DMA channel feeding DECON_F holds the base address, the
  line pitch and the pixel format while sboot's image is on screen. So the
  driver reads its geometry straight out of the IDMA registers.

  PcdFrameBufferBase overrides the detection when it is non-zero, for the case
  where a firmware revision turns out to do something unexpected.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <PiDxe.h>

#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/DxeServicesTableLib.h>
#include <Library/IoLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PcdLib.h>
#include <Library/UefiBootManagerLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiDriverEntryPoint.h>
#include <Library/UefiLib.h>

#include <Protocol/Bds.h>
#include <Protocol/Capsule.h>
#include <Protocol/Cpu.h>
#include <Protocol/DevicePath.h>
#include <Protocol/GraphicsOutput.h>
#include <Protocol/Metronome.h>
#include <Protocol/MonotonicCounter.h>
#include <Protocol/RealTimeClock.h>
#include <Protocol/Reset.h>
#include <Protocol/Runtime.h>
#include <Protocol/Security.h>
#include <Protocol/Timer.h>
#include <Protocol/WatchdogTimer.h>

#include <PlatformConfig.h>

#define BYTES_PER_PIXEL  4

//
// The smallest console the graphics console driver will build.
//
// It draws 8x19 glyphs and asserts that at least the 80x25 text mode the UEFI
// spec requires of every output device fits on the screen, so a zoom that took
// the advertised resolution below this would leave the machine with no console
// at all.
//
#define MIN_CONSOLE_WIDTH   (80 * 8)
#define MIN_CONSOLE_HEIGHT  (25 * 19)

STATIC
VOID
BringUpBand (
  IN UINT32  Colour,
  IN UINTN   Index
  );

//
// Which architectural protocols have turned up.
//
// The DXE core only dispatches BDS once every architectural protocol exists.
// The symptom here is that ordinary drivers run - this one among them - and
// the boot manager never does, which is exactly what a missing one looks like.
// The interrupt controller is the first suspect: TimerDxe depends on it, and
// the GIC base addresses came from the device tree and have never been
// confirmed against the hardware.
//
// Each of these repaints one of the top bands, whose original contents stopped
// being interesting long before this point in the boot.
//
typedef struct {
  CONST EFI_GUID    *Protocol;
  UINTN             Band;
} ARCH_PROTOCOL_WATCH;

STATIC
VOID
EFIAPI
ArchProtocolArrived (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  CONST ARCH_PROTOCOL_WATCH  *Watch;
  VOID                       *Interface;
  EFI_STATUS                 Status;

  Watch = (CONST ARCH_PROTOCOL_WATCH *)Context;

  //
  // Check the protocol is really there before believing it.
  //
  // EfiCreateProtocolNotifyEvent runs its callback at least once when the
  // event is registered, whether or not any instance exists - so an earlier
  // version of this painted every band immediately and proved nothing at all.
  //
  Status = gBS->LocateProtocol ((EFI_GUID *)Watch->Protocol, NULL, &Interface);
  if (EFI_ERROR (Status)) {
    return;
  }

  //
  // Colour by band so neighbours can be told apart: blue, green, yellow, cyan.
  //
  STATIC CONST UINT32  Colours[] = {
    0x000000FF, 0x0000FF00, 0x00FFFF00, 0x0000FFFF
  };

  BringUpBand (Colours[Watch->Band % ARRAY_SIZE (Colours)], Watch->Band);
}

typedef struct {
  UINT32                          Signature;
  EFI_HANDLE                      Handle;
  EFI_GRAPHICS_OUTPUT_PROTOCOL    Gop;
  EFI_GRAPHICS_OUTPUT_MODE_INFORMATION    ModeInfo;
  EFI_GRAPHICS_OUTPUT_PROTOCOL_MODE       Mode;

  //
  // The real framebuffer, which is not what ModeInfo describes when the console
  // is zoomed - see PcdDisplayZoom.
  //
  EFI_PHYSICAL_ADDRESS            Base;
  UINT32                          StrideBytes;
  UINT32                          Zoom;
} SIMPLE_FB_INSTANCE;

//
// The framebuffer is not a discoverable device, so it gets a vendor-defined
// device path with the package GUID.
//
#pragma pack(1)
typedef struct {
  VENDOR_DEVICE_PATH          Vendor;
  EFI_DEVICE_PATH_PROTOCOL    End;
} SIMPLE_FB_DEVICE_PATH;
#pragma pack()

STATIC SIMPLE_FB_DEVICE_PATH  mDevicePath = {
  {
    { HARDWARE_DEVICE_PATH, HW_VENDOR_DP, { sizeof (VENDOR_DEVICE_PATH),       0 } },
    // gExynos8895TokenSpaceGuid
    { 0x7dbd2181, 0x9bc0, 0x4ed3, { 0x94, 0xe0, 0xdf, 0x69, 0x58, 0x8e, 0xcf, 0xd5 }
    }
  },
  { END_DEVICE_PATH_TYPE, END_ENTIRE_DEVICE_PATH_SUBTYPE, { sizeof (EFI_DEVICE_PATH_PROTOCOL), 0 } }
};

STATIC SIMPLE_FB_INSTANCE  mFb;

/**
  Let DECON's frame trigger through.

  sboot leaves the trigger masked once it has pushed its logo, which is why a
  freshly painted framebuffer changes nothing on screen. Clearing the mask and
  enabling the hardware trigger puts DECON back to sending a frame whenever the
  panel raises TE.
**/
STATIC
VOID
DeconEnableTrigger (
  VOID
  )
{
  UINT32  Control;

  Control  = MmioRead32 (EXYNOS8895_DECON_F_BASE + EXYNOS_DECON_HW_SW_TRIG_CONTROL);
  Control &= ~(UINT32)EXYNOS_DECON_HW_TRIG_MASK_DECON;
  Control |= EXYNOS_DECON_HW_TRIG_EN;
  MmioWrite32 (EXYNOS8895_DECON_F_BASE + EXYNOS_DECON_HW_SW_TRIG_CONTROL, Control);
}

/**
  Ask DECON to latch its shadow registers, which pushes the current framebuffer
  contents to the panel.

  Called after every Blt. One frame per Blt is wasteful when the console draws a
  character at a time, but correctness comes first: without it the screen never
  changes at all.
**/
STATIC
VOID
DeconRequestFrame (
  VOID
  )
{
  MmioWrite32 (
    EXYNOS8895_DECON_F_BASE + EXYNOS_DECON_SHADOW_REG_UPDATE_REQ,
    EXYNOS_DECON_SHADOW_UPDATE_GLOBAL
    );
}

/**
  Return information about a supported video mode.

  Only mode 0 exists: the geometry sboot already programmed.
**/
STATIC
EFI_STATUS
EFIAPI
SimpleFbQueryMode (
  IN  EFI_GRAPHICS_OUTPUT_PROTOCOL          *This,
  IN  UINT32                                ModeNumber,
  OUT UINTN                                 *SizeOfInfo,
  OUT EFI_GRAPHICS_OUTPUT_MODE_INFORMATION  **Info
  )
{
  EFI_GRAPHICS_OUTPUT_MODE_INFORMATION  *ModeInfo;

  if ((This == NULL) || (Info == NULL) || (SizeOfInfo == NULL) || (ModeNumber != 0)) {
    return EFI_INVALID_PARAMETER;
  }

  ModeInfo = AllocateCopyPool (
               sizeof (EFI_GRAPHICS_OUTPUT_MODE_INFORMATION),
               &mFb.ModeInfo
               );
  if (ModeInfo == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }

  *Info       = ModeInfo;
  *SizeOfInfo = sizeof (EFI_GRAPHICS_OUTPUT_MODE_INFORMATION);

  return EFI_SUCCESS;
}

/**
  Set the video mode.

  There is only one mode and it is already active, so this succeeds without
  touching the hardware.
**/
STATIC
EFI_STATUS
EFIAPI
SimpleFbSetMode (
  IN EFI_GRAPHICS_OUTPUT_PROTOCOL  *This,
  IN UINT32                        ModeNumber
  )
{
  if ((This == NULL) || (ModeNumber != 0)) {
    return EFI_UNSUPPORTED;
  }

  return EFI_SUCCESS;
}

/**
  Where a console pixel lands in the real framebuffer.

  With PcdDisplayZoom at 1 this is the plain "base + row * stride + column"; the
  interesting case is a zoomed console, where every pixel the caller draws
  covers a Zoom x Zoom square of real ones and a row of them covers Zoom real
  rows.

  @param[in] Row     Row in the coordinates the GOP advertises.
  @param[in] SubRow  Which of the Zoom real rows that row expands into.
  @param[in] Column  Column in the coordinates the GOP advertises.

  @return  Address of the first real pixel of that console pixel.
**/
STATIC
UINT32 *
ScreenAddress (
  IN UINTN  Row,
  IN UINTN  SubRow,
  IN UINTN  Column
  )
{
  return (UINT32 *)((UINT8 *)(UINTN)mFb.Base
                    + (Row * mFb.Zoom + SubRow) * mFb.StrideBytes
                    + Column * mFb.Zoom * BYTES_PER_PIXEL);
}

/**
  Block transfer to, from, or within the framebuffer.
**/
STATIC
EFI_STATUS
EFIAPI
SimpleFbBlt (
  IN     EFI_GRAPHICS_OUTPUT_PROTOCOL       *This,
  IN OUT EFI_GRAPHICS_OUTPUT_BLT_PIXEL      *BltBuffer  OPTIONAL,
  IN     EFI_GRAPHICS_OUTPUT_BLT_OPERATION  BltOperation,
  IN     UINTN                              SourceX,
  IN     UINTN                              SourceY,
  IN     UINTN                              DestinationX,
  IN     UINTN                              DestinationY,
  IN     UINTN                              Width,
  IN     UINTN                              Height,
  IN     UINTN                              Delta
  )
{
  UINTN    BltStride;
  UINTN    Row;
  UINTN    Column;
  UINTN    SubRow;
  UINTN    SubColumn;
  UINTN    Zoom;
  UINT32   *DestLine;
  UINT32   *SourceLine;
  UINT32   Pixel;
  UINTN    ScreenWidth;
  UINTN    ScreenHeight;
  EFI_TPL  OriginalTpl;

  if ((This == NULL) || (BltOperation >= EfiGraphicsOutputBltOperationMax)) {
    return EFI_INVALID_PARAMETER;
  }

  if ((Width == 0) || (Height == 0)) {
    return EFI_SUCCESS;
  }

  if ((BltBuffer == NULL) && (BltOperation != EfiBltVideoToVideo)) {
    return EFI_INVALID_PARAMETER;
  }

  Zoom         = mFb.Zoom;
  ScreenWidth  = mFb.ModeInfo.HorizontalResolution;
  ScreenHeight = mFb.ModeInfo.VerticalResolution;

  // Delta of 0 means the blt buffer is exactly Width pixels wide.
  BltStride = (Delta == 0) ? Width * sizeof (EFI_GRAPHICS_OUTPUT_BLT_PIXEL) : Delta;

  //
  // Bounds checks. Callers get this wrong often enough that silently clipping
  // would hide real bugs, so reject instead.
  //
  switch (BltOperation) {
    case EfiBltVideoFill:
    case EfiBltBufferToVideo:
      if ((DestinationX + Width > ScreenWidth) || (DestinationY + Height > ScreenHeight)) {
        return EFI_INVALID_PARAMETER;
      }

      break;

    case EfiBltVideoToBltBuffer:
      if ((SourceX + Width > ScreenWidth) || (SourceY + Height > ScreenHeight)) {
        return EFI_INVALID_PARAMETER;
      }

      break;

    case EfiBltVideoToVideo:
      if (  (SourceX + Width > ScreenWidth) || (SourceY + Height > ScreenHeight)
         || (DestinationX + Width > ScreenWidth) || (DestinationY + Height > ScreenHeight))
      {
        return EFI_INVALID_PARAMETER;
      }

      break;

    default:
      return EFI_INVALID_PARAMETER;
  }

  //
  // Raise TPL so a timer callback cannot repaint the screen underneath us.
  //
  OriginalTpl = gBS->RaiseTPL (TPL_NOTIFY);

  switch (BltOperation) {
    case EfiBltVideoFill:
      Pixel = *(UINT32 *)BltBuffer;
      for (Row = 0; Row < Height; Row++) {
        for (SubRow = 0; SubRow < Zoom; SubRow++) {
          DestLine = ScreenAddress (DestinationY + Row, SubRow, DestinationX);
          for (Column = 0; Column < Width * Zoom; Column++) {
            DestLine[Column] = Pixel;
          }
        }
      }

      break;

    case EfiBltBufferToVideo:
      for (Row = 0; Row < Height; Row++) {
        SourceLine = (UINT32 *)((UINT8 *)BltBuffer + (SourceY + Row) * BltStride
                                + SourceX * sizeof (EFI_GRAPHICS_OUTPUT_BLT_PIXEL));

        for (SubRow = 0; SubRow < Zoom; SubRow++) {
          DestLine = ScreenAddress (DestinationY + Row, SubRow, DestinationX);

          for (Column = 0; Column < Width; Column++) {
            for (SubColumn = 0; SubColumn < Zoom; SubColumn++) {
              DestLine[Column * Zoom + SubColumn] = SourceLine[Column];
            }
          }
        }
      }

      break;

    case EfiBltVideoToBltBuffer:
      //
      // Reading back a zoomed screen takes one real pixel out of each square
      // rather than averaging them: every square was painted from a single
      // pixel in the first place, so the sample is exact.
      //
      for (Row = 0; Row < Height; Row++) {
        SourceLine = ScreenAddress (SourceY + Row, 0, SourceX);
        DestLine   = (UINT32 *)((UINT8 *)BltBuffer + (DestinationY + Row) * BltStride
                                + DestinationX * sizeof (EFI_GRAPHICS_OUTPUT_BLT_PIXEL));

        for (Column = 0; Column < Width; Column++) {
          DestLine[Column] = SourceLine[Column * Zoom];
        }
      }

      break;

    case EfiBltVideoToVideo:
      //
      // Both ends are real pixels here, so this moves Height * Zoom rows.
      //
      // Copy bottom-up when the regions overlap and the destination is below
      // the source, so rows are not overwritten before they are read.
      //
      if (DestinationY > SourceY) {
        for (Row = Height * Zoom; Row > 0; Row--) {
          CopyMem (
            ScreenAddress (0, DestinationY * Zoom + Row - 1, DestinationX),
            ScreenAddress (0, SourceY * Zoom + Row - 1, SourceX),
            Width * Zoom * BYTES_PER_PIXEL
            );
        }
      } else {
        for (Row = 0; Row < Height * Zoom; Row++) {
          CopyMem (
            ScreenAddress (0, DestinationY * Zoom + Row, DestinationX),
            ScreenAddress (0, SourceY * Zoom + Row, SourceX),
            Width * Zoom * BYTES_PER_PIXEL
            );
        }
      }

      break;

    default:
      break;
  }

  gBS->RestoreTPL (OriginalTpl);

  //
  // Nothing is visible until DECON pushes a frame - see DeconRequestFrame.
  //
  DeconRequestFrame ();

  return EFI_SUCCESS;
}

/**
  Paint a bring-up band straight to the panel.

  The bands from SEC stop at 19 and are painted by the platform library, which
  is not linked into DXE drivers, so this driver paints its own. They say how
  far it got, which matters while the console still does not work - once it
  does, this and its callers can go.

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

  Band = (UINT32 *)(UINTN)(0xCC000000ULL + Index * EXYNOS8895_BAND_BYTES);

  for (Pixel = 0; Pixel < EXYNOS8895_BAND_PIXELS; Pixel++) {
    Band[Pixel] = Colour;
  }

  DeconEnableTrigger ();
  DeconRequestFrame ();
#else
  (VOID)Colour;
  (VOID)Index;
#endif
}

typedef struct {
  EFI_PHYSICAL_ADDRESS         Base;
  UINT32                       Width;
  UINT32                       Height;
  UINT32                       StrideBytes;
  EFI_GRAPHICS_PIXEL_FORMAT    Format;
} FB_INFO;

/**
  Check that a buffer lies wholly inside one of the three DRAM banks.

  The DPU sits behind an IOMMU. If sboot left that IOMMU enabled, the address
  in the DMA register is an IO virtual address and pointing the CPU at it would
  land somewhere arbitrary - which this check catches, because IOVAs handed out
  by the Exynos sysmmu do not look like physical DRAM.

  @param[in] Address  Start of the buffer.
  @param[in] Size     Length of the buffer in bytes.

  @retval TRUE   The whole buffer is inside a DRAM bank.
  @retval FALSE  It is not.
**/
STATIC
BOOLEAN
IsWithinDram (
  IN UINT64  Address,
  IN UINT64  Size
  )
{
  STATIC CONST struct {
    UINT64    Base;
    UINT64    Size;
  } Banks[] = {
    { EXYNOS8895_DRAM_BANK0_BASE, EXYNOS8895_DRAM_BANK0_SIZE },
    { EXYNOS8895_DRAM_BANK1_BASE, EXYNOS8895_DRAM_BANK1_SIZE },
    { EXYNOS8895_DRAM_BANK2_BASE, EXYNOS8895_DRAM_BANK2_SIZE },
  };
  UINTN  Index;

  if ((Size == 0) || (Address + Size < Address)) {
    return FALSE;
  }

  for (Index = 0; Index < ARRAY_SIZE (Banks); Index++) {
    if ((Address >= Banks[Index].Base) &&
        (Address + Size <= Banks[Index].Base + Banks[Index].Size))
    {
      return TRUE;
    }
  }

  return FALSE;
}

/**
  Translate an IDMA pixel format into the UEFI equivalent.

  Only the 32-bit formats are of interest; sboot has no reason to paint a boot
  logo in anything narrower.

  The naming convention in regs-dpp.h lists components from the most
  significant byte of the 32-bit word down, so ARGB8888 means a little-endian
  word 0xAARRGGBB, i.e. bytes B, G, R, A in memory - which is exactly UEFI's
  PixelBlueGreenRedReserved8BitPerColor. If the first boot comes up with red
  and blue swapped, this mapping is where the convention was misread.

  @param[in]  RegisterValue  Contents of IDMA_IN_CON.
  @param[out] Format         The matching UEFI pixel format.

  @retval TRUE   The format is a supported 32-bit layout.
  @retval FALSE  It is not something we can drive.
**/
STATIC
BOOLEAN
TranslatePixelFormat (
  IN  UINT32                     RegisterValue,
  OUT EFI_GRAPHICS_PIXEL_FORMAT  *Format
  )
{
  UINT32  Raw;

  Raw = (RegisterValue >> EXYNOS_IDMA_IMG_FORMAT_SHIFT) & EXYNOS_IDMA_IMG_FORMAT_MASK;

  switch (Raw) {
    case EXYNOS_IDMA_FORMAT_ARGB8888:
    case EXYNOS_IDMA_FORMAT_XRGB8888:
    case EXYNOS_IDMA_FORMAT_BGRA8888:
    case EXYNOS_IDMA_FORMAT_BGRX8888:
      *Format = PixelBlueGreenRedReserved8BitPerColor;
      return TRUE;

    case EXYNOS_IDMA_FORMAT_ABGR8888:
    case EXYNOS_IDMA_FORMAT_XBGR8888:
    case EXYNOS_IDMA_FORMAT_RGBA8888:
    case EXYNOS_IDMA_FORMAT_RGBX8888:
      *Format = PixelRedGreenBlueReserved8BitPerColor;
      return TRUE;

    default:
      DEBUG ((DEBUG_ERROR, "%a: unsupported IDMA pixel format %u\n", __func__, Raw));
      return FALSE;
  }
}

/**
  Read the live framebuffer geometry out of the DPU DMA channel.

  @param[out] Info  Framebuffer description, valid only on success.

  @retval EFI_SUCCESS    The channel describes a usable framebuffer.
  @retval EFI_NOT_FOUND  The registers do not describe anything we can use.
**/
STATIC
EFI_STATUS
DetectFramebuffer (
  OUT FB_INFO  *Info
  )
{
  UINT32  Control;
  UINT32  SrcSize;
  UINT32  ImgSize;
  UINT32  Pitch;
  UINT64  Base;
  UINT64  Size;

  Base    = MmioRead32 (EXYNOS8895_IDMA_G0_BASE + EXYNOS_IDMA_IN_BASE_ADDR_Y);
  Control = MmioRead32 (EXYNOS8895_IDMA_G0_BASE + EXYNOS_IDMA_IN_CON);
  SrcSize = MmioRead32 (EXYNOS8895_IDMA_G0_BASE + EXYNOS_IDMA_SRC_SIZE);
  ImgSize = MmioRead32 (EXYNOS8895_IDMA_G0_BASE + EXYNOS_IDMA_IMG_SIZE);

  DEBUG ((
    DEBUG_INFO,
    "%a: IDMA_G0 base=0x%lX con=0x%08X src=0x%08X img=0x%08X\n",
    __func__,
    Base,
    Control,
    SrcSize,
    ImgSize
    ));

  Info->Width  = EXYNOS_IDMA_IMG_WIDTH (ImgSize);
  Info->Height = EXYNOS_IDMA_IMG_HEIGHT (ImgSize);

  // SRC_WIDTH is the buffer's line pitch in pixels, which is what the stride
  // is derived from; IMG_* is only the rectangle being displayed.
  Pitch = EXYNOS_IDMA_SRC_WIDTH (SrcSize);
  if (Pitch < Info->Width) {
    Pitch = Info->Width;
  }

  Info->StrideBytes = Pitch * BYTES_PER_PIXEL;
  Info->Base        = Base;

  if ((Info->Width == 0) || (Info->Height == 0)) {
    DEBUG ((DEBUG_ERROR, "%a: DECON reports an empty window\n", __func__));
    return EFI_NOT_FOUND;
  }

  if (!TranslatePixelFormat (Control, &Info->Format)) {
    return EFI_NOT_FOUND;
  }

  Size = (UINT64)Info->StrideBytes * Info->Height;
  if (!IsWithinDram (Base, Size)) {
    DEBUG ((
      DEBUG_ERROR,
      "%a: buffer 0x%lX+0x%lX is not inside DRAM - the DPU IOMMU is probably "
      "still enabled, so this is an IO virtual address\n",
      __func__,
      Base,
      Size
      ));
    return EFI_NOT_FOUND;
  }

  return EFI_SUCCESS;
}

/**
  Driver entry point.

  @param[in] ImageHandle  Image handle of this driver.
  @param[in] SystemTable  Pointer to the system table.

  @retval EFI_SUCCESS    GOP installed on a new handle.
  @retval EFI_NOT_FOUND  PcdFrameBufferBase has not been set for this build.
**/
EFI_STATUS
EFIAPI
SimpleFbDxeInitialize (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS            Status;
  FB_INFO               Fb;
  EFI_PHYSICAL_ADDRESS  Override;
  UINTN                 FbSize;
  UINT32                Zoom;

  //
  // Band 20: DXE got as far as dispatching this driver.
  //
  // The bring-up bands from SEC stop at 19, which is the MMU coming up. What
  // follows - decompressing the volume, loading the DXE core, dispatching
  // drivers - has had no marker at all, so this is the first sign of life from
  // the DXE phase. Painted by hand rather than through the platform library,
  // which is only linked into SEC. Drop it once the console works.
  //
  BringUpBand (0x00FFFFFF, 20);

  //
  // Watch for the architectural protocols BDS is waiting on. Bands 0 to 3, top
  // of the screen, repainting the earliest SEC markers.
  //
  {
    //
    // Every architectural protocol BDS waits on. The first three were already
    // confirmed present, so the missing one is further down this list.
    //
    STATIC CONST ARCH_PROTOCOL_WATCH  Watches[] = {
      { &gEfiTimerArchProtocolGuid,            0 },  // needs the GIC driver
      { &gEfiWatchdogTimerArchProtocolGuid,    1 },  // needs the timer
      { &gEfiCpuArchProtocolGuid,              2 },
      { &gEfiResetArchProtocolGuid,            3 },  // PSCI over SMC
      { &gEfiRealTimeClockArchProtocolGuid,    4 },
      { &gEfiMonotonicCounterArchProtocolGuid, 5 },
      { &gEfiCapsuleArchProtocolGuid,          6 },
      { &gEfiSecurityArchProtocolGuid,         7 },
      { &gEfiRuntimeArchProtocolGuid,          8 },
      { &gEfiMetronomeArchProtocolGuid,        9 },
      { &gEfiBdsArchProtocolGuid,             10 },  // installed by BdsDxe
    };
    VOID   *Registration;
    UINTN  Which;

    for (Which = 0; Which < ARRAY_SIZE (Watches); Which++) {
      EfiCreateProtocolNotifyEvent (
        (EFI_GUID *)Watches[Which].Protocol,
        TPL_CALLBACK,
        ArchProtocolArrived,
        (VOID *)&Watches[Which],
        &Registration
        );
    }
  }

  Status = DetectFramebuffer (&Fb);

  //
  // A non-zero PcdFrameBufferBase wins over whatever the hardware said, and
  // also rescues the case where detection failed outright.
  //
  Override = (EFI_PHYSICAL_ADDRESS)PcdGet64 (PcdFrameBufferBase);
  if (Override != 0) {
    DEBUG ((
      DEBUG_WARN,
      "%a: overriding detected framebuffer with PcdFrameBufferBase 0x%lX\n",
      __func__,
      Override
      ));

    Fb.Base   = Override;
    Fb.Width  = PcdGet32 (PcdFrameBufferWidth);
    Fb.Height = PcdGet32 (PcdFrameBufferHeight);

    Fb.StrideBytes = PcdGet32 (PcdFrameBufferStride);
    if (Fb.StrideBytes == 0) {
      Fb.StrideBytes = Fb.Width * BYTES_PER_PIXEL;
    }

    if (EFI_ERROR (Status)) {
      Fb.Format = PixelBlueGreenRedReserved8BitPerColor;
    }

    Status = EFI_SUCCESS;
  }

  if (EFI_ERROR (Status)) {
    // Band 21, RED: bailing out without a framebuffer.
    BringUpBand (0x00FF0000, 21);
    DEBUG ((
      DEBUG_ERROR,
      "%a: no usable framebuffer found, not installing a GOP. See "
      "Docs/Framebuffer.md.\n",
      __func__
      ));
    return Status;
  }

  // Band 21, YELLOW: geometry settled, about to touch the GCD.
  BringUpBand (0x00FFFF00, 21);

  FbSize = (UINTN)Fb.StrideBytes * Fb.Height;

  DEBUG ((
    DEBUG_INFO,
    "%a: framebuffer at 0x%lX, %ux%u, stride %u bytes\n",
    __func__,
    Fb.Base,
    Fb.Width,
    Fb.Height,
    Fb.StrideBytes
    ));

  //
  // The framebuffer lives in DRAM that MemoryInitPei mapped write-back. Mark
  // it uncached so writes reach the panel without an explicit cache clean.
  //
  Status = gDS->SetMemorySpaceAttributes (Fb.Base, FbSize, EFI_MEMORY_UC);
  if (EFI_ERROR (Status)) {
    DEBUG ((
      DEBUG_WARN,
      "%a: could not mark the framebuffer uncached (%r); output may lag\n",
      __func__,
      Status
      ));
  }

  //
  // How much of the panel one console pixel is worth.
  //
  // 1440x2960 of 8x19 glyphs is 180 columns by 155 rows of text a third of a
  // millimetre wide on a 5.8 inch panel - present, legible under a magnifier,
  // and of no use to anyone driving a menu. Painting each console pixel as a
  // Zoom x Zoom square costs nothing (the same panel gets filled either way)
  // and buys a console that can be read at arm's length.
  //
  Zoom = PcdGet32 (PcdDisplayZoom);
  if (Zoom == 0) {
    Zoom = 1;
  }

  while ((Zoom > 1) &&
         (((Fb.Width / Zoom) < MIN_CONSOLE_WIDTH) ||
          ((Fb.Height / Zoom) < MIN_CONSOLE_HEIGHT)))
  {
    DEBUG ((
      DEBUG_WARN,
      "%a: zoom %u leaves less than %ux%u for the console, backing off\n",
      __func__,
      Zoom,
      MIN_CONSOLE_WIDTH,
      MIN_CONSOLE_HEIGHT
      ));
    Zoom--;
  }

  mFb.Base        = Fb.Base;
  mFb.StrideBytes = Fb.StrideBytes;
  mFb.Zoom        = Zoom;

  mFb.ModeInfo.Version              = 0;
  mFb.ModeInfo.HorizontalResolution = Fb.Width / Zoom;
  mFb.ModeInfo.VerticalResolution   = Fb.Height / Zoom;
  mFb.ModeInfo.PixelFormat          = Fb.Format;
  mFb.ModeInfo.PixelsPerScanLine    = mFb.ModeInfo.HorizontalResolution;

  mFb.Mode.MaxMode    = 1;
  mFb.Mode.Mode       = 0;
  mFb.Mode.Info       = &mFb.ModeInfo;
  mFb.Mode.SizeOfInfo = sizeof (EFI_GRAPHICS_OUTPUT_MODE_INFORMATION);

  if (Zoom == 1) {
    mFb.ModeInfo.PixelsPerScanLine = Fb.StrideBytes / BYTES_PER_PIXEL;
    mFb.Mode.FrameBufferBase       = Fb.Base;
    mFb.Mode.FrameBufferSize       = FbSize;
  } else {
    //
    // Nothing in memory is laid out the way the mode above describes, so no
    // address is handed out. Callers that want pixels have to go through Blt,
    // which is the only thing that knows about the zoom; QemuVideoDxe reports
    // its non-linear modes the same way.
    //
    mFb.Mode.FrameBufferBase = 0;
    mFb.Mode.FrameBufferSize = 0;
  }

  DEBUG ((
    DEBUG_INFO,
    "%a: console is %ux%u at zoom %u\n",
    __func__,
    mFb.ModeInfo.HorizontalResolution,
    mFb.ModeInfo.VerticalResolution,
    Zoom
    ));

  // Band 22, CYAN: past the GCD call, which is the one step here that reaches
  // outside this driver.
  BringUpBand (0x0000FFFF, 22);

  DeconEnableTrigger ();

  mFb.Gop.QueryMode = SimpleFbQueryMode;
  mFb.Gop.SetMode   = SimpleFbSetMode;
  mFb.Gop.Blt       = SimpleFbBlt;
  mFb.Gop.Mode      = &mFb.Mode;

  Status = gBS->InstallMultipleProtocolInterfaces (
                  &mFb.Handle,
                  &gEfiGraphicsOutputProtocolGuid,
                  &mFb.Gop,
                  &gEfiDevicePathProtocolGuid,
                  &mDevicePath,
                  NULL
                  );
  if (EFI_ERROR (Status)) {
    // Band 23, RED: the GOP did not install.
    BringUpBand (0x00FF0000, 23);
    DEBUG ((DEBUG_ERROR, "%a: failed to install GOP: %r\n", __func__, Status));
  } else {
    // Band 23, GREEN: the GOP is on a handle.
    BringUpBand (0x0000FF00, 23);

    //
    // Put ourselves in the console variables, or nothing will ever draw on us.
    //
    // BDS connects whatever ConOut names, and a Graphics Output Protocol does
    // not volunteer itself. ArmPkg's PlatformBootManagerLib populates the
    // variables with a serial console, which this build deliberately leaves
    // out, so without this the screen keeps whatever was last painted on it -
    // exactly the symptom: the driver reports success and the bring-up bands
    // simply stay up.
    //
    // The variable store is the emulated one and starts empty on every boot,
    // so this has to run every time rather than being a one-off setup step.
    //
    EfiBootManagerUpdateConsoleVariable (
      ConOut,
      (EFI_DEVICE_PATH_PROTOCOL *)&mDevicePath,
      NULL
      );
    EfiBootManagerUpdateConsoleVariable (
      ErrOut,
      (EFI_DEVICE_PATH_PROTOCOL *)&mDevicePath,
      NULL
      );

    // Band 23 again, MAGENTA: the console variables were written. Green means
    // the GOP installed but the write never happened; magenta means both.
    BringUpBand (0x00FF00FF, 23);
  }

  return Status;
}
