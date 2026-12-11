/** Bound repetitive firmware diagnostics without changing behavior.
    SPDX-License-Identifier: BSD-2-Clause-Patent
**/
STATIC BOOLEAN
HasPrefixWithin (
  CONST UINT8  *Buffer,
  UINTN        Length,
  CONST CHAR8  *Prefix,
  UINTN        PrefixLen
  )
{
  UINTN  Offset;
  UINTN  Index;

  if (Length < PrefixLen) {
    return FALSE;
  }

  for (Offset = 0; Offset <= Length - PrefixLen && Offset < 32; Offset++) {
    for (Index = 0; Index < PrefixLen; Index++) {
      if (Buffer[Offset + Index] != (UINT8)Prefix[Index]) {
        break;
      }
    }
    if (Index == PrefixLen) {
      return TRUE;
    }
  }
  return FALSE;
}

STATIC BOOLEAN
SuppressResetLogNoise (CONST UINT8 *Buffer, UINTN Length)
{
  STATIC struct {
    CONST CHAR8  *Prefix;
    UINTN        Len;
    UINTN        Limit;
    UINTN        Seen;
  } Rules[] = {
    { "DXE ResetSystem2:",         sizeof ("DXE ResetSystem2:") - 1,         2, 0 },
    { "SetMemoryAttributes:",      sizeof ("SetMemoryAttributes:") - 1,      1, 0 },
    { "ClearMemoryAttributes:",    sizeof ("ClearMemoryAttributes:") - 1,    1, 0 },
    { "InstallProtocolInterface:", sizeof ("InstallProtocolInterface:") - 1, 2, 0 },
    { "Loading driver ",           sizeof ("Loading driver ") - 1,           2, 0 },
    { "add-symbol-file ",          sizeof ("add-symbol-file ") - 1,          2, 0 },
    { "ProtectUefiImage",          sizeof ("ProtectUefiImage") - 1,          2, 0 },
    { "  - 0x0000",                sizeof ("  - 0x0000") - 1,                2, 0 },
    { "Xhc",                       sizeof ("Xhc") - 1,                       2, 0 },
    { "Usb",                       sizeof ("Usb") - 1,                       2, 0 },
    { "Graphics",                  sizeof ("Graphics") - 1,                  2, 0 },
    { " BlockSize :",              sizeof (" BlockSize :") - 1,              1, 0 },
    { " LastBlock :",              sizeof (" LastBlock :") - 1,              1, 0 },
    { " Index :",                  sizeof (" Index :") - 1,                  1, 0 },
    { " Start LBA :",              sizeof (" Start LBA :") - 1,              1, 0 },
    { " End LBA :",                sizeof (" End LBA :") - 1,                1, 0 },
    { " Partition size:",          sizeof (" Partition size:") - 1,          1, 0 },
    { " Start :",                  sizeof (" Start :") - 1,                  1, 0 },
    { " End :",                    sizeof (" End :") - 1,                    1, 0 },
    { "RTCTIME ",                  sizeof ("RTCTIME ") - 1,                  4, 0 }
  };
  UINTN  Idx;

  for (Idx = 0; Idx < ARRAY_SIZE (Rules); Idx++) {
    if (HasPrefixWithin (Buffer, Length, Rules[Idx].Prefix, Rules[Idx].Len)) {
      if (Rules[Idx].Seen < Rules[Idx].Limit) {
        Rules[Idx].Seen++;
        return FALSE;
      }
      return TRUE;
    }
  }
  return FALSE;
}
