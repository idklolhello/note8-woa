/** @file
  Sexynos-WOA boot screen rendered through the platform GOP.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Protocol/GraphicsOutput.h>
#include <Protocol/HiiFont.h>

#include "BootScreen.h"

#define TEXT_WIDTH   256
#define TEXT_HEIGHT  24

//
// The credit line is redrawn on its own so it can shimmer without touching
// the rest of the frame.
//
#define CREDIT_TEXT       L"by idklolhello"
#define CREDIT_OFFSET_X   188
#define CREDIT_WIDTH      TEXT_WIDTH
#define CREDIT_HEIGHT     TEXT_HEIGHT
#define CREDIT_STEPS      8
#define SHIMMER_STEP_MS   60
//
// 50 steps of 60 ms is three seconds: the menu boots Windows by itself
// after that, unless the user moved the selection.
//
#define AUTO_BOOT_STEPS   50

typedef struct {
  EFI_GRAPHICS_OUTPUT_PROTOCOL   *Gop;
  EFI_HII_FONT_PROTOCOL          *Font;
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL  *Frame;
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL  *Text;
  UINTN                          Width;
  UINTN                          Height;
  UINTN                          Unit;
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL  *Credit;
  UINTN                          CreditX;
  UINTN                          CreditY;
  UINTN                          CreditWidth;
  UINTN                          CreditHeight;
} BOOT_SCREEN;

STATIC CONST EFI_GRAPHICS_OUTPUT_BLT_PIXEL mInk        = { 0xF4, 0xF6, 0xF7, 0 };
STATIC CONST EFI_GRAPHICS_OUTPUT_BLT_PIXEL mMuted      = { 0x9A, 0x97, 0x97, 0 };
STATIC CONST EFI_GRAPHICS_OUTPUT_BLT_PIXEL mAccent     = { 0x86, 0xBF, 0xFF, 0 };
STATIC CONST EFI_GRAPHICS_OUTPUT_BLT_PIXEL mWindows    = { 0xFF, 0xB5, 0x63, 0 };
STATIC CONST EFI_GRAPHICS_OUTPUT_BLT_PIXEL mLine       = { 0x29, 0x26, 0x25, 0 };
STATIC CONST EFI_GRAPHICS_OUTPUT_BLT_PIXEL mFocus      = { 0x1B, 0x18, 0x17, 0 };
STATIC CONST EFI_GRAPHICS_OUTPUT_BLT_PIXEL mWindowsFocus = { 0x44, 0x2C, 0x15, 0 };

//
// Colours the credit line cycles through. Each one blends into the next.
//
STATIC CONST EFI_GRAPHICS_OUTPUT_BLT_PIXEL mCreditColors[] = {
  { 0x86, 0xBF, 0xFF, 0 },  // sky
  { 0xA8, 0x9E, 0xFF, 0 },  // violet
  { 0xFF, 0x9E, 0xD2, 0 },  // pink
  { 0xFF, 0xC4, 0x9E, 0 },  // peach
  { 0xB8, 0xFF, 0xC8, 0 },  // mint
  { 0x86, 0xD8, 0xFF, 0 }   // cyan
};

#define CHOICE_WIDTH   288
#define CHOICE_HEIGHT   48
#define LAYOUT_HEIGHT  270

typedef struct {
  CONST CHAR16   *Label;
  CONST CHAR16   *Status;
  UINT8          Icon[8];
} BOOT_CHOICE;

STATIC CONST BOOT_CHOICE mChoices[BootScreenActionCount] = {
  { L"Windows",      L"Starting Windows",  { 0x00, 0x77, 0x77, 0x77, 0x00, 0x77, 0x77, 0x77 } },
  { L"UEFI Settings", L"Opening settings", { 0x18, 0x5A, 0x7E, 0xE7, 0xE7, 0x7E, 0x5A, 0x18 } },
  { L"Reboot to TWRP", L"Rebooting to TWRP", { 0x08, 0x1C, 0x3F, 0x09, 0x01, 0x81, 0x42, 0x3C } }
};

STATIC VOID
FillRect (
  IN BOOT_SCREEN                    *Screen,
  IN UINTN                          X,
  IN UINTN                          Y,
  IN UINTN                          Width,
  IN UINTN                          Height,
  IN EFI_GRAPHICS_OUTPUT_BLT_PIXEL  Color
  )
{
  UINTN  Row;
  UINT32 Packed;

  CopyMem (&Packed, &Color, sizeof (Packed));
  for (Row = 0; Row < Height; Row++) {
    SetMem32 (Screen->Frame + (Y + Row) * Screen->Width + X,
              Width * sizeof (Color), Packed);
  }
}

STATIC VOID
DrawText (
  IN BOOT_SCREEN                    *Screen,
  IN CONST CHAR16                   *Text,
  IN UINTN                          X,
  IN UINTN                          Y,
  IN UINTN                          Scale,
  IN EFI_GRAPHICS_OUTPUT_BLT_PIXEL  Color
  )
{
  EFI_IMAGE_OUTPUT               Image;
  EFI_IMAGE_OUTPUT               *Output;
  EFI_FONT_DISPLAY_INFO          FontInfo;
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL  Pixel;
  UINTN                          Row;
  UINTN                          Col;

  ZeroMem (&FontInfo, sizeof (FontInfo));
  FontInfo.ForegroundColor = mInk;
  FontInfo.FontInfoMask = EFI_FONT_INFO_SYS_FONT | EFI_FONT_INFO_SYS_SIZE |
                          EFI_FONT_INFO_SYS_STYLE;
  ZeroMem (Screen->Text, TEXT_WIDTH * TEXT_HEIGHT * sizeof (Pixel));

  Image.Width = TEXT_WIDTH;
  Image.Height = TEXT_HEIGHT;
  Image.Image.Bitmap = Screen->Text;
  Output = &Image;
  if (EFI_ERROR (Screen->Font->StringToImage (
                                 Screen->Font,
                                 EFI_HII_OUT_FLAG_CLIP | EFI_HII_OUT_FLAG_TRANSPARENT,
                                 (EFI_STRING)Text, &FontInfo, &Output, 0, 0,
                                 NULL, NULL, NULL
                                 ))) {
    return;
  }

  for (Row = 0; Row < TEXT_HEIGHT && Y + (Row + 1) * Scale <= Screen->Height; Row++) {
    for (Col = 0; Col < TEXT_WIDTH && X + (Col + 1) * Scale <= Screen->Width; Col++) {
      Pixel = Screen->Text[Row * TEXT_WIDTH + Col];
      if (Pixel.Green != 0) {
        FillRect (Screen, X + Col * Scale, Y + Row * Scale, Scale, Scale, Color);
      }
    }
  }
}

STATIC UINT8
BlendChannel (
  IN UINT8  From,
  IN UINT8  To,
  IN UINTN  Step
  )
{
  return (UINT8)((INTN)From + ((INTN)To - (INTN)From) * (INTN)Step / CREDIT_STEPS);
}

STATIC VOID
SaveCreditBackground (
  IN BOOT_SCREEN  *Screen
  )
{
  UINTN  Row;

  if (Screen->Credit == NULL) {
    return;
  }

  for (Row = 0; Row < Screen->CreditHeight; Row++) {
    CopyMem (Screen->Credit + Row * Screen->CreditWidth,
             Screen->Frame + (Screen->CreditY + Row) * Screen->Width + Screen->CreditX,
             Screen->CreditWidth * sizeof (*Screen->Frame));
  }
}

//
// Restore the background under the credit line, draw the text in the colour
// for this phase and push only that strip to the panel.
//
STATIC VOID
DrawCredit (
  IN BOOT_SCREEN  *Screen,
  IN UINTN        Phase
  )
{
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL  Color;
  UINTN                          Row;
  UINTN                          Index;
  UINTN                          Step;
  UINTN                          Count;

  if (Screen->Credit == NULL) {
    return;
  }

  for (Row = 0; Row < Screen->CreditHeight; Row++) {
    CopyMem (Screen->Frame + (Screen->CreditY + Row) * Screen->Width + Screen->CreditX,
             Screen->Credit + Row * Screen->CreditWidth,
             Screen->CreditWidth * sizeof (*Screen->Frame));
  }

  Count = ARRAY_SIZE (mCreditColors);
  Index = (Phase / CREDIT_STEPS) % Count;
  Step  = Phase % CREDIT_STEPS;
  Color.Red      = BlendChannel (mCreditColors[Index].Red,
                                 mCreditColors[(Index + 1) % Count].Red, Step);
  Color.Green    = BlendChannel (mCreditColors[Index].Green,
                                 mCreditColors[(Index + 1) % Count].Green, Step);
  Color.Blue     = BlendChannel (mCreditColors[Index].Blue,
                                 mCreditColors[(Index + 1) % Count].Blue, Step);
  Color.Reserved = 0;

  DrawText (Screen, CREDIT_TEXT, Screen->CreditX, Screen->CreditY, Screen->Unit, Color);
}

//
// Push the whole frame. The panel is only ever written this way: a partial
// blit is the one thing the working build never did.
//
STATIC VOID
BlitFull (
  IN BOOT_SCREEN  *Screen
  )
{
  Screen->Gop->Blt (Screen->Gop, Screen->Frame, EfiBltBufferToVideo,
                    0, 0, 0, 0, Screen->Width, Screen->Height,
                    Screen->Width * sizeof (*Screen->Frame));
}

STATIC VOID
DrawChoice (
  IN BOOT_SCREEN       *Screen,
  IN UINTN             X,
  IN UINTN             Y,
  IN BOOT_SCREEN_ACTION Action,
  IN BOOLEAN           Selected,
  IN BOOLEAN           Confirmed
  )
{
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL Accent;
  UINTN Unit;
  UINTN Row;
  UINTN Col;

  Unit = Screen->Unit;
  Accent = Selected ? (Action == BootScreenWindows ? mWindows : mAccent) : mMuted;

  FillRect (Screen, X, Y, CHOICE_WIDTH * Unit, Unit, mLine);
  if (Selected) {
    FillRect (Screen, X, Y + Unit, CHOICE_WIDTH * Unit, (CHOICE_HEIGHT - 1) * Unit,
              Action == BootScreenWindows ? mWindowsFocus : mFocus);
    FillRect (Screen, X, Y + 15 * Unit, Unit, 18 * Unit, Accent);
  }

  for (Row = 0; Row < 8; Row++) {
    for (Col = 0; Col < 8; Col++) {
      if ((mChoices[Action].Icon[Row] & (0x80U >> Col)) != 0) {
        FillRect (Screen, X + (14 + 2 * Col) * Unit, Y + (16 + 2 * Row) * Unit,
                  2 * Unit, 2 * Unit, Accent);
      }
    }
  }

  DrawText (Screen, Confirmed ? mChoices[Action].Status : mChoices[Action].Label,
            X + 44 * Unit, Y + 15 * Unit, Unit, mInk);
  if (Selected && !Confirmed) {
    DrawText (Screen, L">", X + (CHOICE_WIDTH - 24) * Unit, Y + 15 * Unit, Unit, Accent);
  }
}

STATIC EFI_STATUS
DrawScreen (
  IN BOOT_SCREEN        *Screen,
  IN BOOT_SCREEN_ACTION Selected,
  IN BOOLEAN            Confirmed
  )
{
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL Background;
  UINTN Unit;
  UINTN X;
  UINTN Y;
  UINTN Row;
  UINTN Remaining;
  BOOT_SCREEN_ACTION Action;

  Unit = Screen->Unit;
  X = (Screen->Width - CHOICE_WIDTH * Unit) / 2;
  Y = (Screen->Height - LAYOUT_HEIGHT * Unit) / 2;
  // Indigo at the top, fading to near-black below the controls.
  for (Row = 0; Row < Screen->Height; Row++) {
    Remaining = Screen->Height - 1 - Row;
    Background = (EFI_GRAPHICS_OUTPUT_BLT_PIXEL){
      (UINT8)(0x0D + 0x2E * Remaining / Screen->Height),
      (UINT8)(0x08 + 0x13 * Remaining / Screen->Height),
      (UINT8)(0x09 + 0x1C * Remaining / Screen->Height),
      0
    };
    FillRect (Screen, 0, Row, Screen->Width, 1, Background);
  }

  // Keep a clean copy of the strip behind the credit line; the animation
  // restores it before drawing each new colour.
  SaveCreditBackground (Screen);

  DrawText (Screen, L"Sexynos-WOA", X, Y, 2 * Unit, mInk);
#if EXYNOS_PLATFORM_GREATLTE
  DrawText (Screen, L"Galaxy Note8 (greatlte)", X, Y + 41 * Unit, Unit, mMuted);
#else
  DrawText (Screen, L"Galaxy S8 (dreamlte)", X, Y + 41 * Unit, Unit, mMuted);
#endif
  DrawText (Screen, CREDIT_TEXT, Screen->CreditX, Screen->CreditY, Unit, mAccent);

  if (Confirmed) {
    DrawChoice (Screen, X, Y + 68 * Unit, Selected, TRUE, TRUE);
  } else {
    for (Action = BootScreenWindows; Action < BootScreenActionCount; Action++) {
      DrawChoice (Screen, X, Y + (68 + Action * CHOICE_HEIGHT) * Unit,
                  Action, Action == Selected, FALSE);
    }
    FillRect (Screen, X, Y + (68 + BootScreenActionCount * CHOICE_HEIGHT) * Unit,
              CHOICE_WIDTH * Unit, Unit, mLine);
    DrawText (Screen, L"Volume: move   Power: select", X, Y + 228 * Unit, Unit, mMuted);
    DrawText (Screen, L"Bixby: settings", X, Y + 248 * Unit, Unit, mMuted);
  }

  return Screen->Gop->Blt (Screen->Gop, Screen->Frame, EfiBltBufferToVideo,
                           0, 0, 0, 0, Screen->Width, Screen->Height,
                           Screen->Width * sizeof (*Screen->Frame));
}

BOOT_SCREEN_ACTION
ShowBootScreen (
  VOID
  )
{
  BOOT_SCREEN       Screen;
  EFI_EVENT         Events[2];
  EFI_INPUT_KEY     Key;
  UINTN             Phase;
  UINTN             X;
  UINTN             Y;
  UINTN             EventIndex;
  BOOT_SCREEN_ACTION Selected;
  BOOLEAN           AutoBoot;

  ZeroMem (&Screen, sizeof (Screen));
  if (gST->ConIn == NULL ||
      EFI_ERROR (gBS->LocateProtocol (&gEfiGraphicsOutputProtocolGuid, NULL, (VOID **)&Screen.Gop)) ||
      EFI_ERROR (gBS->LocateProtocol (&gEfiHiiFontProtocolGuid, NULL, (VOID **)&Screen.Font)) ||
      Screen.Gop->Mode == NULL || Screen.Gop->Mode->Info == NULL) {
    return BootScreenWindows;
  }

  Screen.Width  = Screen.Gop->Mode->Info->HorizontalResolution;
  Screen.Height = Screen.Gop->Mode->Info->VerticalResolution;
  Screen.Unit   = MIN (Screen.Width / 320, Screen.Height / 300);
  if (Screen.Unit == 0 || Screen.Width > 4096 || Screen.Height > 4096) {
    return BootScreenWindows;
  }

  X = (Screen.Width - CHOICE_WIDTH * Screen.Unit) / 2;
  Y = (Screen.Height - LAYOUT_HEIGHT * Screen.Unit) / 2;
  Screen.CreditX      = X + CREDIT_OFFSET_X * Screen.Unit;
  Screen.CreditY      = Y + 41 * Screen.Unit;
  Screen.CreditWidth  = MIN (CREDIT_WIDTH * Screen.Unit, Screen.Width - Screen.CreditX);
  Screen.CreditHeight = CREDIT_HEIGHT * Screen.Unit;

  Screen.Frame  = AllocatePool (Screen.Width * Screen.Height * sizeof (*Screen.Frame));
  Screen.Text   = AllocatePool (TEXT_WIDTH * TEXT_HEIGHT * sizeof (*Screen.Text));
  Screen.Credit = AllocatePool (Screen.CreditWidth * Screen.CreditHeight *
                                sizeof (*Screen.Credit));
  Selected = BootScreenWindows;
  if (Screen.Frame != NULL && Screen.Text != NULL && Screen.Credit != NULL &&
      !EFI_ERROR (DrawScreen (&Screen, Selected, FALSE))) {
    //
    // A periodic timer only marks the beat. The credit line is redrawn and
    // pushed from this wait loop, never from the notification function, and
    // the whole frame is sent, as in the build that booted Windows.
    //
    Events[0] = gST->ConIn->WaitForKey;
    if (!EFI_ERROR (gBS->CreateEvent (EVT_TIMER, TPL_CALLBACK, NULL, NULL, &Events[1]))) {
      if (!EFI_ERROR (gBS->SetTimer (Events[1], TimerPeriodic, SHIMMER_STEP_MS * 10000ULL))) {
        AutoBoot = TRUE;
        Phase    = 0;
        for (;;) {
          if (EFI_ERROR (gBS->WaitForEvent (2, Events, &EventIndex))) {
            Selected = BootScreenWindows;
            break;
          }
          if (EventIndex == 1) {
            Phase = (Phase + 1) % (CREDIT_STEPS * ARRAY_SIZE (mCreditColors));
            DrawCredit (&Screen, Phase);
            BlitFull (&Screen);
            if (AutoBoot && Phase >= AUTO_BOOT_STEPS) {
              Selected = BootScreenWindows;
              break;
            }
            continue;
          }
          if (EFI_ERROR (gST->ConIn->ReadKeyStroke (gST->ConIn, &Key))) {
            continue;
          }
          if (Key.ScanCode == SCAN_ESC) {
            Selected = BootScreenSettings;
            break;
          }
          if (Key.UnicodeChar == CHAR_CARRIAGE_RETURN) {
            break;
          }
          if (Key.ScanCode == SCAN_UP || Key.ScanCode == SCAN_DOWN) {
            if (Key.ScanCode == SCAN_UP) {
              Selected = Selected == BootScreenWindows ? BootScreenRecovery : Selected - 1;
            } else {
              Selected = Selected == BootScreenRecovery ? BootScreenWindows : Selected + 1;
            }
            AutoBoot = FALSE;
            DrawScreen (&Screen, Selected, FALSE);
          }
        }
        gBS->SetTimer (Events[1], TimerCancel, 0);
      }
      gBS->CloseEvent (Events[1]);
    }
    DrawScreen (&Screen, Selected, TRUE);
  }

  if (Screen.Frame != NULL) {
    FreePool (Screen.Frame);
  }
  if (Screen.Text != NULL) {
    FreePool (Screen.Text);
  }
  if (Screen.Credit != NULL) {
    FreePool (Screen.Credit);
  }
  return Selected;
}
