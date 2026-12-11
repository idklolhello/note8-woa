/** @file
  The volume, power and Bixby keys as a UEFI keyboard.

  There is no USB stack here and no PS/2 controller, so without this driver the
  console has no input device at all: ConSplitter's virtual ConIn exists with no
  children behind it, every ReadKeyStroke returns EFI_NOT_READY forever, and any
  menu that gets drawn can never be answered. What the device does have is four
  buttons wired straight to GPIO pins in the always-on domain.

  The four are enough to drive the setup browser, which asks for up, down,
  select and back:

    Volume Up      Up          (auto-repeats when held)
    Volume Down    Down        (auto-repeats when held)
    Power          Enter
    Bixby          Esc, on release

  Bixby doubles as a modifier, the way a laptop's Fn key does, because two of
  the browser's controls - ordered lists and numeric fields - are changed with
  left and right and there is no third and fourth key to give them:

    Bixby + Volume Up      Left
    Bixby + Volume Down    Right

  Holding Bixby therefore emits nothing by itself; the Esc is emitted when it is
  released, and only if it was not used as a modifier in the meantime.

  Sampling is by timer rather than by interrupt. The pins can raise external
  interrupts, but that would mean programming the ALIVE interrupt controller and
  routing its lines through the GIC, and a 20 ms poll is indistinguishable from
  an interrupt at the speed a thumb moves.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <PiDxe.h>

#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/IoLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootManagerLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiDriverEntryPoint.h>
#include <Library/UefiLib.h>

#include <Protocol/DevicePath.h>
#include <Protocol/SimpleTextIn.h>
#include <Protocol/SimpleTextInEx.h>

#include <PlatformConfig.h>

//
// How often the pins are sampled, in milliseconds.
//
// Also the debounce window: a level has to survive two consecutive samples
// before it counts, so a contact that rattles for the usual few milliseconds
// cannot produce a keystroke.
//
#define GPIO_KEYS_POLL_PERIOD_MS  20

// gBS->SetTimer counts in 100 ns units.
#define GPIO_KEYS_POLL_PERIOD_100NS  (GPIO_KEYS_POLL_PERIOD_MS * 10000)

//
// Auto-repeat, in polls. Half a second before the first repeat, then ten a
// second - the rates a text console usually uses, and enough to get through a
// long boot option list without lifting a thumb.
//
#define GPIO_KEYS_REPEAT_DELAY   (500 / GPIO_KEYS_POLL_PERIOD_MS)
#define GPIO_KEYS_REPEAT_PERIOD  (100 / GPIO_KEYS_POLL_PERIOD_MS)

#define GPIO_KEYS_QUEUE_SIZE  32

#define GPIO_KEYS_NOTIFY_SIGNATURE  SIGNATURE_32 ('G', 'k', 'e', 'y')

typedef struct {
  UINTN                      Signature;
  EFI_KEY_DATA               KeyData;
  EFI_KEY_NOTIFY_FUNCTION    KeyNotificationFn;
  LIST_ENTRY                 NotifyEntry;
} GPIO_KEYS_NOTIFY;

//
// What a button did between one poll and the next.
//
typedef enum {
  KeyUnchanged,
  KeyPressed,
  KeyReleased
} GPIO_KEY_CHANGE;

//
// One button.
//
// The first block describes the hardware and what the button means; the second
// is the state the poll keeps between samples.
//
typedef struct {
  CONST CHAR8        *Name;
  UINT64             Bank;             // MMIO base of the GPIO bank
  UINT32             Pin;              // bit within it
  UINT16             ScanCode;         // pressed on its own
  CHAR16             UnicodeChar;
  UINT16             ChordScanCode;    // pressed while the modifier is held
  BOOLEAN            AutoRepeat;
  BOOLEAN            IsModifier;

  BOOLEAN            Down;             // debounced state
  BOOLEAN            Held;             // down, and the press itself was seen
  BOOLEAN            LastSample;       // raw level from the previous poll
  GPIO_KEY_CHANGE    Change;           // what this poll made of it
  UINT32             HeldPolls;        // polls since Down became TRUE
  UINT32             NextRepeat;       // HeldPolls at which to repeat next
  BOOLEAN            ChordUsed;        // modifier only: a chord fired while held
} GPIO_KEY;

//
// Volume up above volume down, because that is the order they sit in on the
// side of the phone and the order the poll reports them in the log.
//
STATIC GPIO_KEY  mKeys[] = {
  {
    "VolumeUp",   EXYNOS8895_GPA0_BASE, EXYNOS8895_KEY_VOLUME_UP_PIN,
    SCAN_UP,      CHAR_NULL,            SCAN_LEFT,    TRUE,  FALSE,
    FALSE,        FALSE,                FALSE,        KeyUnchanged, 0, 0, FALSE
  },
  {
    "VolumeDown", EXYNOS8895_GPA0_BASE, EXYNOS8895_KEY_VOLUME_DOWN_PIN,
    SCAN_DOWN,    CHAR_NULL,            SCAN_RIGHT,   TRUE,  FALSE,
    FALSE,        FALSE,                FALSE,        KeyUnchanged, 0, 0, FALSE
  },
  {
    "Power",      EXYNOS8895_GPA2_BASE, EXYNOS8895_KEY_POWER_PIN,
    SCAN_NULL,    CHAR_CARRIAGE_RETURN, SCAN_NULL,    FALSE, FALSE,
    FALSE,        FALSE,                FALSE,        KeyUnchanged, 0, 0, FALSE
  },
  {
    "Bixby",      EXYNOS8895_GPA0_BASE, EXYNOS8895_KEY_BIXBY_PIN,
    SCAN_ESC,     CHAR_NULL,            SCAN_NULL,    FALSE, TRUE,
    FALSE,        FALSE,                FALSE,        KeyUnchanged, 0, 0, FALSE
  },
};

//
// Not a discoverable device, so a vendor-defined device path with a GUID of its
// own. Deliberately not the package GUID SimpleFbDxe uses: two handles carrying
// the same device path would be indistinguishable to ConPlatform, which decides
// what is a console by matching the ConIn and ConOut variables against exactly
// this.
//
#pragma pack(1)
typedef struct {
  VENDOR_DEVICE_PATH          Vendor;
  EFI_DEVICE_PATH_PROTOCOL    End;
} GPIO_KEYS_DEVICE_PATH;
#pragma pack()

STATIC GPIO_KEYS_DEVICE_PATH  mDevicePath = {
  {
    { HARDWARE_DEVICE_PATH, HW_VENDOR_DP, { sizeof (VENDOR_DEVICE_PATH), 0 } },
    { 0x428c85d3, 0x6946, 0x4124, { 0x92, 0xf8, 0x74, 0x96, 0x06, 0xac, 0x19, 0xc8 }
    }
  },
  { END_DEVICE_PATH_TYPE, END_ENTIRE_DEVICE_PATH_SUBTYPE, { sizeof (EFI_DEVICE_PATH_PROTOCOL), 0 } }
};

STATIC EFI_HANDLE                         mHandle;
STATIC EFI_SIMPLE_TEXT_INPUT_PROTOCOL     mTextIn;
STATIC EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL  mTextInEx;
STATIC EFI_EVENT                          mPollEvent;
STATIC EFI_EVENT                          mNotifyEvent;
STATIC EFI_KEY_TOGGLE_STATE               mKeyToggleState = EFI_TOGGLE_STATE_VALID;

//
// Keys waiting to be read, oldest at Head. One slot is always left empty so a
// full queue can be told from an empty one without a separate count.
//
STATIC EFI_KEY_DATA  mQueue[GPIO_KEYS_QUEUE_SIZE];
STATIC UINTN         mQueueHead;
STATIC UINTN         mQueueTail;

//
// Keys waiting to be handed to registered notification functions.
//
// Separate from the queue above because the two are drained by different
// people: the reader takes from one whenever it feels like it, while these have
// to be delivered whether anyone reads or not.
//
STATIC EFI_KEY_DATA  mNotifyQueue[GPIO_KEYS_QUEUE_SIZE];
STATIC UINTN         mNotifyHead;
STATIC UINTN         mNotifyTail;

STATIC LIST_ENTRY  mNotifyList = INITIALIZE_LIST_HEAD_VARIABLE (mNotifyList);

/**
  Read one button.

  @param[in] Key  The button.

  @retval TRUE   It is pressed.
  @retval FALSE  It is not.
**/
STATIC
BOOLEAN
SampleKey (
  IN CONST GPIO_KEY  *Key
  )
{
  //
  // Pressed is low: the button shorts the pad to ground against a pull-up on
  // the board.
  //
  return (BOOLEAN)((MmioRead32 (Key->Bank + EXYNOS_GPIO_DAT) & (1u << Key->Pin)) == 0);
}

/**
  Make sure a key pin is an input, so its level can be read from GPxDAT.

  sboot samples these same pins for the download-mode combination, and the
  kernel's pinctrl node asks for pad function 0xF - the wakeup interrupt - so
  the pins arrive configured one way or another. Only the plain input function
  is guaranteed to show up in the data register on this family, so anything else
  is switched, and only that pin's nibble is touched.

  Nothing is done to the pull configuration: all four buttons have
  samsung,pin-pud = <0> in the device tree because the pull-up is a resistor on
  the board, and adding an internal one on top would fight it. The kernel
  reapplies its own pinctrl when it probes, so this does not outlive UEFI.

  @param[in] Key  The button.
**/
STATIC
VOID
ConfigureKeyPin (
  IN CONST GPIO_KEY  *Key
  )
{
  UINT32  Control;
  UINT32  Function;

  Control  = MmioRead32 (Key->Bank + EXYNOS_GPIO_CON);
  Function = (Control >> EXYNOS_GPIO_CON_SHIFT (Key->Pin)) & EXYNOS_GPIO_CON_PIN_MASK;

  if (Function == EXYNOS_GPIO_CON_INPUT) {
    return;
  }

  DEBUG ((
    DEBUG_INFO,
    "%a: %a arrived in pad function 0x%X, switching it to input\n",
    __func__,
    Key->Name,
    Function
    ));

  Control &= ~(EXYNOS_GPIO_CON_PIN_MASK << EXYNOS_GPIO_CON_SHIFT (Key->Pin));
  MmioWrite32 (Key->Bank + EXYNOS_GPIO_CON, Control);
}

/**
  Put one keystroke on the queues.

  Called from the poll, at TPL_NOTIFY.

  @param[in] ScanCode     EFI scan code, or SCAN_NULL.
  @param[in] UnicodeChar  Character, or CHAR_NULL.
**/
STATIC
VOID
EnqueueKey (
  IN UINT16  ScanCode,
  IN CHAR16  UnicodeChar
  )
{
  EFI_KEY_DATA  KeyData;
  UINTN         Next;

  ZeroMem (&KeyData, sizeof (KeyData));
  KeyData.Key.ScanCode            = ScanCode;
  KeyData.Key.UnicodeChar         = UnicodeChar;
  KeyData.KeyState.KeyShiftState  = EFI_SHIFT_STATE_VALID;
  KeyData.KeyState.KeyToggleState = mKeyToggleState;

  Next = (mQueueTail + 1) % GPIO_KEYS_QUEUE_SIZE;
  if (Next == mQueueHead) {
    //
    // Nobody is reading. Drop the oldest rather than the newest, so a console
    // that starts reading again sees what was pressed most recently.
    //
    mQueueHead = (mQueueHead + 1) % GPIO_KEYS_QUEUE_SIZE;
  }

  mQueue[mQueueTail] = KeyData;
  mQueueTail         = Next;

  if (!IsListEmpty (&mNotifyList)) {
    Next = (mNotifyTail + 1) % GPIO_KEYS_QUEUE_SIZE;
    if (Next != mNotifyHead) {
      mNotifyQueue[mNotifyTail] = KeyData;
      mNotifyTail               = Next;
      gBS->SignalEvent (mNotifyEvent);
    }
  }

  DEBUG ((
    DEBUG_VERBOSE,
    "%a: scan 0x%02X char 0x%04X\n",
    __func__,
    ScanCode,
    UnicodeChar
    ));
}

/**
  Sample every button and turn the changes into keystrokes.

  @param[in] Event    The polling timer.
  @param[in] Context  Unused.
**/
STATIC
VOID
EFIAPI
GpioKeysPoll (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  UINTN     Index;
  GPIO_KEY  *Key;
  GPIO_KEY  *Modifier;
  BOOLEAN   Sample;
  UINT16    ScanCode;
  CHAR16    UnicodeChar;

  //
  // First pass: debounce every button, and only then decide what any of them
  // meant.
  //
  // Doing both in one pass would make a chord depend on the order the table
  // happens to be in: Bixby is last, so a Bixby and volume up pressed inside
  // the same 20 ms window would have been read against a modifier that this
  // poll had not yet noticed, and come out as a plain up.
  //
  Modifier = NULL;

  for (Index = 0; Index < ARRAY_SIZE (mKeys); Index++) {
    Key    = &mKeys[Index];
    Sample = SampleKey (Key);

    if (Key->IsModifier) {
      Modifier = Key;
    }

    //
    // A level counts only once it has been seen twice running.
    //
    if (Sample != Key->LastSample) {
      Key->LastSample = Sample;
      Key->Change     = KeyUnchanged;
      continue;
    }

    if (Sample == Key->Down) {
      Key->Change = KeyUnchanged;
      continue;
    }

    Key->Down       = Sample;
    Key->Change     = Sample ? KeyPressed : KeyReleased;
    Key->HeldPolls  = 0;
    Key->NextRepeat = GPIO_KEYS_REPEAT_DELAY;

    //
    // Held means the press itself was seen, which is not the same as being
    // down: a key that was already down when the driver started is down and
    // not held, and stays that way until it is released. That is what keeps a
    // pin that reads low for any other reason from repeating forever.
    //
    Key->Held = Sample;

    if (Key->IsModifier && Sample) {
      Key->ChordUsed = FALSE;
    }
  }

  //
  // Second pass: turn presses, releases and held keys into keystrokes.
  //
  for (Index = 0; Index < ARRAY_SIZE (mKeys); Index++) {
    Key = &mKeys[Index];

    if (Key->IsModifier) {
      //
      // The modifier only speaks for itself when it is let go without having
      // modified anything.
      //
      if ((Key->Change == KeyReleased) && !Key->ChordUsed) {
        EnqueueKey (Key->ScanCode, Key->UnicodeChar);
      }

      continue;
    }

    if (Key->Change == KeyUnchanged) {
      //
      // Nothing happened, so the only thing left to do is repeat a held key.
      //
      if (!Key->Held || !Key->AutoRepeat) {
        continue;
      }

      Key->HeldPolls++;
      if (Key->HeldPolls < Key->NextRepeat) {
        continue;
      }

      Key->NextRepeat = Key->HeldPolls + GPIO_KEYS_REPEAT_PERIOD;
    } else if (Key->Change == KeyReleased) {
      continue;
    }

    //
    // A press, or a repeat of one. Which key it is depends on the modifier as
    // it stands right now, so taking hold of Bixby part way through a repeat
    // run switches it from up and down to left and right.
    //
    ScanCode    = Key->ScanCode;
    UnicodeChar = Key->UnicodeChar;

    if ((Modifier != NULL) && Modifier->Held && (Key->ChordScanCode != SCAN_NULL)) {
      ScanCode            = Key->ChordScanCode;
      UnicodeChar         = CHAR_NULL;
      Modifier->ChordUsed = TRUE;
    }

    EnqueueKey (ScanCode, UnicodeChar);
  }
}

/**
  Hand queued keystrokes to whoever registered for them.

  Runs at TPL_CALLBACK rather than from the poll itself, because a notification
  function is someone else's code and has no reason to expect TPL_NOTIFY.

  @param[in] Event    The signal event.
  @param[in] Context  Unused.
**/
STATIC
VOID
EFIAPI
GpioKeysNotifyHandler (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  EFI_TPL           OldTpl;
  EFI_KEY_DATA      KeyData;
  LIST_ENTRY        *Link;
  GPIO_KEYS_NOTIFY  *Notify;

  for ( ; ;) {
    OldTpl = gBS->RaiseTPL (TPL_NOTIFY);
    if (mNotifyHead == mNotifyTail) {
      gBS->RestoreTPL (OldTpl);
      return;
    }

    KeyData     = mNotifyQueue[mNotifyHead];
    mNotifyHead = (mNotifyHead + 1) % GPIO_KEYS_QUEUE_SIZE;
    gBS->RestoreTPL (OldTpl);

    for (Link = GetFirstNode (&mNotifyList);
         !IsNull (&mNotifyList, Link);
         Link = GetNextNode (&mNotifyList, Link))
    {
      Notify = CR (Link, GPIO_KEYS_NOTIFY, NotifyEntry, GPIO_KEYS_NOTIFY_SIGNATURE);

      if ((Notify->KeyData.Key.ScanCode == KeyData.Key.ScanCode) &&
          (Notify->KeyData.Key.UnicodeChar == KeyData.Key.UnicodeChar))
      {
        Notify->KeyNotificationFn (&KeyData);
      }
    }
  }
}

/**
  Signal the caller's wait event if there is a key to be had.

  @param[in] Event    The event being waited on.
  @param[in] Context  Unused.
**/
STATIC
VOID
EFIAPI
GpioKeysWaitForKey (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  EFI_TPL  OldTpl;

  OldTpl = gBS->RaiseTPL (TPL_NOTIFY);

  if (mQueueHead != mQueueTail) {
    gBS->SignalEvent (Event);
  }

  gBS->RestoreTPL (OldTpl);
}

/**
  Take the oldest keystroke off the queue.

  @param[out] KeyData  Where to put it.

  @retval EFI_SUCCESS    A keystroke was returned.
  @retval EFI_NOT_READY  The queue is empty.
**/
STATIC
EFI_STATUS
DequeueKey (
  OUT EFI_KEY_DATA  *KeyData
  )
{
  EFI_TPL  OldTpl;

  OldTpl = gBS->RaiseTPL (TPL_NOTIFY);

  if (mQueueHead == mQueueTail) {
    gBS->RestoreTPL (OldTpl);
    return EFI_NOT_READY;
  }

  *KeyData   = mQueue[mQueueHead];
  mQueueHead = (mQueueHead + 1) % GPIO_KEYS_QUEUE_SIZE;

  gBS->RestoreTPL (OldTpl);

  return EFI_SUCCESS;
}

/**
  Throw away anything queued.
**/
STATIC
VOID
FlushQueue (
  VOID
  )
{
  EFI_TPL  OldTpl;

  OldTpl = gBS->RaiseTPL (TPL_NOTIFY);

  mQueueHead  = 0;
  mQueueTail  = 0;
  mNotifyHead = 0;
  mNotifyTail = 0;

  gBS->RestoreTPL (OldTpl);
}

/**
  Simple Text Input: reset.

  There is no hardware state to reset, so this only drops whatever was queued
  while the caller was not looking.
**/
STATIC
EFI_STATUS
EFIAPI
GpioKeysReset (
  IN EFI_SIMPLE_TEXT_INPUT_PROTOCOL  *This,
  IN BOOLEAN                         ExtendedVerification
  )
{
  FlushQueue ();
  return EFI_SUCCESS;
}

/**
  Simple Text Input: read one keystroke.
**/
STATIC
EFI_STATUS
EFIAPI
GpioKeysReadKeyStroke (
  IN EFI_SIMPLE_TEXT_INPUT_PROTOCOL  *This,
  OUT EFI_INPUT_KEY                  *Key
  )
{
  EFI_STATUS    Status;
  EFI_KEY_DATA  KeyData;

  if (Key == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  Status = DequeueKey (&KeyData);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  *Key = KeyData.Key;

  return EFI_SUCCESS;
}

/**
  Simple Text Input Ex: reset.
**/
STATIC
EFI_STATUS
EFIAPI
GpioKeysResetEx (
  IN EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL  *This,
  IN BOOLEAN                            ExtendedVerification
  )
{
  FlushQueue ();
  return EFI_SUCCESS;
}

/**
  Simple Text Input Ex: read one keystroke, with its shift and toggle state.
**/
STATIC
EFI_STATUS
EFIAPI
GpioKeysReadKeyStrokeEx (
  IN EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL  *This,
  OUT EFI_KEY_DATA                      *KeyData
  )
{
  if (KeyData == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  return DequeueKey (KeyData);
}

/**
  Simple Text Input Ex: set the toggle state.

  There are no lock keys and no indicators to drive, so the state is only
  remembered and handed back with the next keystroke. It is accepted rather than
  refused because ConSplitter passes the call to every input device it has and
  gives up on the first one that objects.
**/
STATIC
EFI_STATUS
EFIAPI
GpioKeysSetState (
  IN EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL  *This,
  IN EFI_KEY_TOGGLE_STATE               *KeyToggleState
  )
{
  if (KeyToggleState == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  if (((*KeyToggleState) & EFI_TOGGLE_STATE_VALID) != EFI_TOGGLE_STATE_VALID) {
    return EFI_UNSUPPORTED;
  }

  mKeyToggleState = *KeyToggleState;

  return EFI_SUCCESS;
}

/**
  Simple Text Input Ex: ask to be called when a particular key is pressed.
**/
STATIC
EFI_STATUS
EFIAPI
GpioKeysRegisterKeyNotify (
  IN EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL  *This,
  IN EFI_KEY_DATA                       *KeyData,
  IN EFI_KEY_NOTIFY_FUNCTION            KeyNotificationFunction,
  OUT VOID                              **NotifyHandle
  )
{
  GPIO_KEYS_NOTIFY  *Notify;
  LIST_ENTRY        *Link;
  EFI_TPL           OldTpl;

  if ((KeyData == NULL) || (NotifyHandle == NULL) || (KeyNotificationFunction == NULL)) {
    return EFI_INVALID_PARAMETER;
  }

  //
  // An identical registration hands back the one that already exists, as the
  // spec requires.
  //
  for (Link = GetFirstNode (&mNotifyList);
       !IsNull (&mNotifyList, Link);
       Link = GetNextNode (&mNotifyList, Link))
  {
    Notify = CR (Link, GPIO_KEYS_NOTIFY, NotifyEntry, GPIO_KEYS_NOTIFY_SIGNATURE);

    if ((Notify->KeyData.Key.ScanCode == KeyData->Key.ScanCode) &&
        (Notify->KeyData.Key.UnicodeChar == KeyData->Key.UnicodeChar) &&
        (Notify->KeyNotificationFn == KeyNotificationFunction))
    {
      *NotifyHandle = Notify;
      return EFI_SUCCESS;
    }
  }

  Notify = AllocateZeroPool (sizeof (GPIO_KEYS_NOTIFY));
  if (Notify == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }

  Notify->Signature         = GPIO_KEYS_NOTIFY_SIGNATURE;
  Notify->KeyData           = *KeyData;
  Notify->KeyNotificationFn = KeyNotificationFunction;

  OldTpl = gBS->RaiseTPL (TPL_NOTIFY);
  InsertTailList (&mNotifyList, &Notify->NotifyEntry);
  gBS->RestoreTPL (OldTpl);

  *NotifyHandle = Notify;

  return EFI_SUCCESS;
}

/**
  Simple Text Input Ex: cancel a registration.
**/
STATIC
EFI_STATUS
EFIAPI
GpioKeysUnregisterKeyNotify (
  IN EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL  *This,
  IN VOID                               *NotificationHandle
  )
{
  GPIO_KEYS_NOTIFY  *Notify;
  LIST_ENTRY        *Link;
  EFI_TPL           OldTpl;

  if (NotificationHandle == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  for (Link = GetFirstNode (&mNotifyList);
       !IsNull (&mNotifyList, Link);
       Link = GetNextNode (&mNotifyList, Link))
  {
    Notify = CR (Link, GPIO_KEYS_NOTIFY, NotifyEntry, GPIO_KEYS_NOTIFY_SIGNATURE);

    if (Notify == NotificationHandle) {
      OldTpl = gBS->RaiseTPL (TPL_NOTIFY);
      RemoveEntryList (&Notify->NotifyEntry);
      gBS->RestoreTPL (OldTpl);

      FreePool (Notify);
      return EFI_SUCCESS;
    }
  }

  return EFI_INVALID_PARAMETER;
}

/**
  Driver entry point.

  @param[in] ImageHandle  Image handle of this driver.
  @param[in] SystemTable  Pointer to the system table.

  @retval EFI_SUCCESS  The keyboard is on a handle and is being polled.
**/
EFI_STATUS
EFIAPI
GpioKeysDxeInitialize (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS  Status;
  UINTN       Index;

  DEBUG ((
    DEBUG_INFO,
    "%a: gpa0 con=0x%08X dat=0x%08X, gpa2 con=0x%08X dat=0x%08X\n",
    __func__,
    MmioRead32 (EXYNOS8895_GPA0_BASE + EXYNOS_GPIO_CON),
    MmioRead32 (EXYNOS8895_GPA0_BASE + EXYNOS_GPIO_DAT),
    MmioRead32 (EXYNOS8895_GPA2_BASE + EXYNOS_GPIO_CON),
    MmioRead32 (EXYNOS8895_GPA2_BASE + EXYNOS_GPIO_DAT)
    ));

  for (Index = 0; Index < ARRAY_SIZE (mKeys); Index++) {
    ConfigureKeyPin (&mKeys[Index]);
  }

  //
  // Start from whatever the buttons say right now rather than from "released".
  //
  // Anything held while this runs - a thumb still on volume down from the boot
  // combination, or a pin that reads low because it is not what we think it is
  // - starts out as already pressed, which means no keystroke until it is
  // released and pressed again. A pin stuck low can then never produce the
  // endless stream of keys that would make every menu unusable.
  //
  for (Index = 0; Index < ARRAY_SIZE (mKeys); Index++) {
    mKeys[Index].Down       = SampleKey (&mKeys[Index]);
    mKeys[Index].LastSample = mKeys[Index].Down;

    if (mKeys[Index].Down) {
      //
      // Down but not Held, so it cannot repeat; and counted as having already
      // modified something, so releasing the modifier does not emit its key
      // either. Nothing an inherited hold does produces a keystroke.
      //
      mKeys[Index].ChordUsed = TRUE;

      DEBUG ((
        DEBUG_WARN,
        "%a: %a reads pressed already, ignoring it until it is released\n",
        __func__,
        mKeys[Index].Name
        ));
    }
  }

  mTextIn.Reset         = GpioKeysReset;
  mTextIn.ReadKeyStroke = GpioKeysReadKeyStroke;

  Status = gBS->CreateEvent (
                  EVT_NOTIFY_WAIT,
                  TPL_NOTIFY,
                  GpioKeysWaitForKey,
                  NULL,
                  &mTextIn.WaitForKey
                  );
  if (EFI_ERROR (Status)) {
    return Status;
  }

  mTextInEx.Reset               = GpioKeysResetEx;
  mTextInEx.ReadKeyStrokeEx     = GpioKeysReadKeyStrokeEx;
  mTextInEx.SetState            = GpioKeysSetState;
  mTextInEx.RegisterKeyNotify   = GpioKeysRegisterKeyNotify;
  mTextInEx.UnregisterKeyNotify = GpioKeysUnregisterKeyNotify;

  Status = gBS->CreateEvent (
                  EVT_NOTIFY_WAIT,
                  TPL_NOTIFY,
                  GpioKeysWaitForKey,
                  NULL,
                  &mTextInEx.WaitForKeyEx
                  );
  if (EFI_ERROR (Status)) {
    goto CloseWaitForKey;
  }

  Status = gBS->CreateEvent (
                  EVT_NOTIFY_SIGNAL,
                  TPL_CALLBACK,
                  GpioKeysNotifyHandler,
                  NULL,
                  &mNotifyEvent
                  );
  if (EFI_ERROR (Status)) {
    goto CloseWaitForKeyEx;
  }

  Status = gBS->InstallMultipleProtocolInterfaces (
                  &mHandle,
                  &gEfiSimpleTextInProtocolGuid,
                  &mTextIn,
                  &gEfiSimpleTextInputExProtocolGuid,
                  &mTextInEx,
                  &gEfiDevicePathProtocolGuid,
                  &mDevicePath,
                  NULL
                  );
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "%a: cannot install the keyboard: %r\n", __func__, Status));
    goto CloseNotify;
  }

  //
  // Name ourselves as the console input device.
  //
  // ConPlatform decides what is a console by matching handles against the ConIn
  // variable, and nothing else here would ever put us in it: ArmPkg's boot
  // manager expects a serial console, which this build leaves out. Without this
  // the driver would run, poll happily, and never reach a single reader.
  //
  // The variable store is the emulated one and starts empty on every boot, so
  // this belongs here rather than in a one-off setup step.
  //
  EfiBootManagerUpdateConsoleVariable (
    ConIn,
    (EFI_DEVICE_PATH_PROTOCOL *)&mDevicePath,
    NULL
    );

  Status = gBS->CreateEvent (
                  EVT_TIMER | EVT_NOTIFY_SIGNAL,
                  TPL_NOTIFY,
                  GpioKeysPoll,
                  NULL,
                  &mPollEvent
                  );
  if (EFI_ERROR (Status)) {
    goto CloseNotify;
  }

  Status = gBS->SetTimer (mPollEvent, TimerPeriodic, GPIO_KEYS_POLL_PERIOD_100NS);
  if (EFI_ERROR (Status)) {
    //
    // A keyboard that is never sampled would sit in ConIn answering EFI_NOT_READY
    // forever, so take it back out rather than leave it there.
    //
    DEBUG ((DEBUG_ERROR, "%a: cannot start the poll timer: %r\n", __func__, Status));
    gBS->CloseEvent (mPollEvent);

    EfiBootManagerUpdateConsoleVariable (
      ConIn,
      NULL,
      (EFI_DEVICE_PATH_PROTOCOL *)&mDevicePath
      );

    gBS->UninstallMultipleProtocolInterfaces (
           mHandle,
           &gEfiSimpleTextInProtocolGuid,
           &mTextIn,
           &gEfiSimpleTextInputExProtocolGuid,
           &mTextInEx,
           &gEfiDevicePathProtocolGuid,
           &mDevicePath,
           NULL
           );

    goto CloseNotify;
  }

  DEBUG ((
    DEBUG_INFO,
    "%a: volume up/down, power and Bixby are now the console keyboard\n",
    __func__
    ));

  return EFI_SUCCESS;

CloseNotify:
  gBS->CloseEvent (mNotifyEvent);
CloseWaitForKeyEx:
  gBS->CloseEvent (mTextInEx.WaitForKeyEx);
CloseWaitForKey:
  gBS->CloseEvent (mTextIn.WaitForKey);

  return Status;
}
