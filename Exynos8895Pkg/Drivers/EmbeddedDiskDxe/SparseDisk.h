/** Sparse read-only disk backing, without allocating the logical zero sectors. */
#ifndef EXYNOS_SPARSE_DISK_H_
#define EXYNOS_SPARSE_DISK_H_
#include <Base.h>
#include <Library/BaseMemoryLib.h>
#pragma pack(1)
typedef struct {
  UINT8 Magic[8];
  UINT32 Version;
  UINT32 BlockSize;
  UINT64 LogicalSize;
  UINT32 Count;
  UINT32 Reserved;
} SPARSE_DISK_HEADER;
typedef struct {
  UINT64 Offset;
  UINT64 Length;
  UINT64 DataOffset;
} SPARSE_DISK_EXTENT;
#pragma pack()
STATIC CONST UINT8 mSparseMagic[8] = { 'U','E','F','I','S','P','R','S' };
STATIC BOOLEAN
SparseDiskValidate (CONST VOID *Image, UINTN Size, UINT64 *LogicalSize)
{
  CONST SPARSE_DISK_HEADER *Header;
  CONST SPARSE_DISK_EXTENT *Extents;
  UINT64 Last;
  UINTN Index;
  UINTN TableEnd;
  if (Size < sizeof (*Header)) { return FALSE; }
  Header = Image;
  if (CompareMem (Header->Magic, mSparseMagic, sizeof (mSparseMagic)) != 0 ||
      Header->Version != 1 || Header->BlockSize != 512 || Header->Reserved != 0 ||
      Header->LogicalSize == 0 || Header->LogicalSize % 512 != 0 ||
      Header->Count > (Size - sizeof (*Header)) / sizeof (*Extents)) { return FALSE; }
  TableEnd = sizeof (*Header) + Header->Count * sizeof (*Extents);
  Extents = (CONST VOID *)(Header + 1);
  Last = 0;
  for (Index = 0; Index < Header->Count; Index++) {
    if (Extents[Index].Offset < Last || Extents[Index].Offset > Header->LogicalSize ||
        Extents[Index].Length == 0 ||
        Extents[Index].Length > Header->LogicalSize - Extents[Index].Offset ||
        Extents[Index].Offset % 512 != 0 || Extents[Index].Length % 512 != 0 ||
        Extents[Index].DataOffset < TableEnd || Extents[Index].DataOffset > Size ||
        Extents[Index].Length > Size - Extents[Index].DataOffset) { return FALSE; }
    Last = Extents[Index].Offset + Extents[Index].Length;
  }
  *LogicalSize = Header->LogicalSize;
  return TRUE;
}
STATIC VOID
SparseDiskRead (CONST VOID *Image, UINT64 Offset, UINTN Size, VOID *Buffer)
{
  CONST SPARSE_DISK_HEADER *Header = Image;
  CONST SPARSE_DISK_EXTENT *Extents = (CONST VOID *)(Header + 1);
  UINTN Index;
  UINT64 Start;
  UINT64 End;
  ZeroMem (Buffer, Size);
  for (Index = 0; Index < Header->Count; Index++) {
    if (Extents[Index].Offset >= Offset + Size) { break; }
    Start = MAX (Offset, Extents[Index].Offset);
    End = MIN (Offset + Size, Extents[Index].Offset + Extents[Index].Length);
    if (Start < End) {
      CopyMem ((UINT8 *)Buffer + (UINTN)(Start - Offset),
               (CONST UINT8 *)Image + (UINTN)(Extents[Index].DataOffset + Start - Extents[Index].Offset),
               (UINTN)(End - Start));
    }
  }
}
#endif
