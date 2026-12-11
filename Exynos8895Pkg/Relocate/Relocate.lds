/*
 * Linker script for the relocation stub.
 *
 * The stub has to be linked, not merely assembled: "adr x20, _start" against a
 * global symbol leaves a relocation, and running objcopy over an unlinked
 * object emits the instruction with a placeholder offset of zero, so adr
 * returns its own address instead of the start of the image.
 *
 * Everything lands at address 0 with no padding and no program headers, so the
 * extracted binary starts exactly at _start - which is what the arm64 image
 * header requires.
 *
 * SPDX-License-Identifier: BSD-2-Clause-Patent
 */

ENTRY(_start)

SECTIONS
{
  . = 0;

  .text : {
    *(.text)
    *(.text.*)
    *(.rodata)
    *(.rodata.*)
  }

  /DISCARD/ : {
    *(.note*)
    *(.comment*)
    *(.eh_frame*)
    *(.debug*)
  }
}
