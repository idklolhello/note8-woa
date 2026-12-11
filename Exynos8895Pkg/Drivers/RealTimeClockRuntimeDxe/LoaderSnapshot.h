/** Read-only state snapshot for the verified Microsoft winload 22621.1 ARM64.
    RVAs come from its matching Microsoft public PDB/disassembly, not an ABI.
    Reject every other image/header before reading version-specific globals.
    SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#include <Library/BaseMemoryLib.h>
#define SNAPSHOT_IMAGE_SIZE 0x243000U
#define SNAPSHOT_GETTIME_RETURN_RVA 0x40E40U

typedef struct {
  UINT32 PolicyVersion;
  UINT32 PolicyFlags;
  UINT8 VsmInitialized;
  UINT8 PhaseBranchByte;
  UINT64 VsmLoaderBlock;
  UINT64 LoaderBlock;
  UINT64 OslContext;
} LOADER_SNAPSHOT;

STATIC BOOLEAN
CaptureLoaderSnapshot (CONST UINT8 *Image, UINTN Size, LOADER_SNAPSHOT *Snapshot)
{
  UINT32 Value;
  UINT16 Word;
  if (Image == NULL || Snapshot == NULL || Size < SNAPSHOT_IMAGE_SIZE) {
    return FALSE;
  }
  CopyMem (&Word, Image, sizeof (Word));
  if (Word != 0x5A4D) { return FALSE; }
  CopyMem (&Value, Image + 0x3C, sizeof (Value));
  if (Value != 0xE8) { return FALSE; }
  CopyMem (&Value, Image + 0xE8, sizeof (Value));
  if (Value != 0x00004550) { return FALSE; }
  CopyMem (&Word, Image + 0xEC, sizeof (Word));
  if (Word != 0xAA64) { return FALSE; }
  CopyMem (&Value, Image + 0xF0, sizeof (Value));
  if (Value != 0xC6BAA074) { return FALSE; }
  CopyMem (&Word, Image + 0x100, sizeof (Word));
  if (Word != 0x20B) { return FALSE; }
  CopyMem (&Value, Image + 0x138, sizeof (Value));
  if (Value != SNAPSHOT_IMAGE_SIZE) { return FALSE; }
  CopyMem (&Value, Image + 0x140, sizeof (Value));
  if (Value != 0x205D66) { return FALSE; }
  CopyMem (&Snapshot->PolicyVersion, Image + 0x22BC28, sizeof (UINT32));
  CopyMem (&Snapshot->PolicyFlags, Image + 0x22BC2C, sizeof (UINT32));
  Snapshot->VsmInitialized = Image[0x230EA0];
  Snapshot->PhaseBranchByte = Image[0x1EF094];
  CopyMem (&Snapshot->VsmLoaderBlock, Image + 0x230EB0, sizeof (UINT64));
  CopyMem (&Snapshot->LoaderBlock, Image + 0x230F08, sizeof (UINT64));
  CopyMem (&Snapshot->OslContext, Image + 0x1EE8E0, sizeof (UINT64));
  return TRUE;
}
