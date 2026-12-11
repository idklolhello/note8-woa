/*
 * Self-relocating entry stub for Exynos 8895 (dreamlte).
 *
 * sboot puts the payload at a different address on every boot - measured at
 * 0x8008C000, 0x80100000 and 0x80094000, the last two from the same flashed
 * image with no reflash in between. The arm64 header's text_offset does not
 * decide it. SEC afterwards runs execute-in-place and is never relocated, so
 * every absolute address built into the firmware was wrong by a different
 * amount each boot: C code failed while PC-relative assembly worked, the
 * exception vectors pointed at nothing, and the same build behaved differently
 * from one boot to the next.
 *
 * Rather than relocate the firmware, this moves it: the stub works out where
 * it was loaded, copies the image to the address it was linked for, and jumps
 * there. Everything after that runs exactly where it expects to be.
 *
 * Every address here is one the firmware's own memory probes have written and
 * read back on this device. Addresses that were merely assumed have each cost
 * a debugging round - on this SoC a write to unbacked memory wedges the bus or
 * resets the phone rather than faulting.
 *
 * Entered per the arm64 Linux boot protocol: EL1, MMU and caches off.
 *
 * SPDX-License-Identifier: BSD-2-Clause-Patent
 */

#define FD_BASE       0x86000000        /* linked for, and moved to */
#define FV_OFFSET     0x00008000        /* the firmware volume follows us */

/*
 * How much to move.
 *
 * Not the eight megabytes of the flash device, and not a round megabyte
 * either. Only what the volume occupies gets copied: the stub and header take
 * 0x8000 and FVMAIN_COMPACT follows.
 *
 * Keep an eye on this when the volume grows - linking the LZMA decompressor
 * into SEC pushed FVMAIN_COMPACT to 0x7A6F0, i.e. 0x826F0 in total, which had
 * just outgrown the previous 0x82000. A truncated volume would fail somewhere
 * deep in decompression with no obvious connection to the cause, so the value
 * here carries real headroom rather than a tight fit.
 *
 * That "keep an eye on it" is now build.sh's job: it measures the image and
 * refuses to package one that does not fit.
 *
 * Six megabytes rather than the two that were enough before Ventoy: its arm64
 * loader and GRUB tree are embedded as a raw file, which takes the image from
 * well under a megabyte to several. The ceiling is the vector scratch area at
 * 0x86700000, seven megabytes into the image - the copy must not reach it.
 */
#define COPY_SIZE     0x00600000

/* Somewhere clear of the destination to run the copy from. */
#define STUB_SCRATCH  0x87000000
#define STUB_SIZE     0x1000

/* Watchdog. Stopped here rather than in the platform library, which runs far
 * too late. exynos8895.dtsi watchdog@10060000. */
#define WDT_BASE      0x10060000
#define WDT_WTCON     0x00

/* Progress bands, same idea as the firmware's: the panel is the only channel
 * that works this early. */
#define FB_BASE       0xCC000000
#define FB_WIDTH      1440
#define FB_STRIDE     (FB_WIDTH * 4)
#define FB_BAND_PX    (FB_WIDTH * 60)   /* matches EXYNOS8895_BAND_ROWS */
#define FB_BAND_SZ    (FB_BAND_PX * 4)

/* Hex readout, below the bands. */
#define HEX_TOP       1900              /* matches EXYNOS8895_HEX_TOP */
#define HEX_ROW_PITCH 90
#define HEX_SCALE     8
#define HEX_ROWS      (8 * HEX_SCALE)

#define DECON_BASE    0x12860000
#define DECON_TRIG    0x70
#define DECON_UPDATE  0x60

#define GREY          0x808080
#define BLUE          0x0000FF
#define GREEN         0x00FF00
#define RED           0xFF0000
#define YELLOW        0xFFFF00
#define CYAN          0x00FFFF
#define MAGENTA       0xFF00FF
#define ORANGE        0xFF8000
#define WHITE         0xFFFFFF
#define PURPLE        0x8000FF
#define LIME          0x80FF00

/*
 * Write a word at base + offset, read it back, and paint a band if it
 * survived. A mismatch jumps to the stuck path; an address the bus does not
 * answer for never comes back at all, which says the same thing louder.
 */
.macro PROBE_AT base, offset, band, colour
  ldr     x2, =\offset
  add     x2, \base, x2
  movz    w3, #0x5A5A, lsl #16
  movk    w3, #0xA5A5
  str     w3, [x2]
  ldr     w4, [x2]
  cmp     w3, w4
  b.ne    stuck
  ldr     w0, =\colour
  mov     w1, #\band
  bl      paint
.endm

  .section .text
  .globl _start

_start:
  /* arm64 Linux kernel image header; execution starts here, at offset 0. */
  b       stub                    /* code0 */
  .long   0                       /* code1: never executed */
  .quad   0x80000                 /* text_offset */
  .quad   0x00800000              /* image_size: the whole flash device */
  .quad   0                       /* flags */
  .quad   0                       /* res2 */
  .quad   0                       /* res3 */
  .quad   0                       /* res4 */
  .ascii  "ARMd"                  /* magic */
  .long   0                       /* res5 */

stub:
  /*
   * Stop the watchdog before anything else. sboot arms it and expects the
   * Samsung driver to pet it every five seconds; everything below takes longer
   * than that with the caches off.
   */
  ldr     x9, =WDT_BASE
  str     wzr, [x9, #WDT_WTCON]

  /* Band 0, GREY: the stub is running. */
  ldr     w0, =GREY
  mov     w1, #0
  bl      paint

  adr     x20, _start             /* where we actually are */
  ldr     x21, =FD_BASE           /* where we belong */

  /*
   * Put the load address on screen before anything else can go wrong with it.
   *
   * Reading the source only 256 KB ahead faults, which either means sboot
   * leaves far less of the image readable than its log claims, or that it put
   * us somewhere near the end of a backed region. Those need opposite fixes,
   * and the address settles it. Guessing has cost several rounds already.
   */
#if EXYNOS_BOOT_DIAGNOSTICS
  mov     x0, x20
  mov     w1, #0
  bl      painthex
#endif

  cmp     x20, x21
  b.eq    enter                   /* already in place */

  /*
   * The copy runs straight from here, with no intermediate hop.
   *
   * An earlier version copied the stub to scratch first and continued from
   * there, so that the copy could not overwrite its own instructions. That was
   * necessary while the destination sat below the load address; with the
   * destination at 0x86000000 and sboot loading us around 0x80100000, the two
   * ranges are ninety megabytes apart and cannot touch. The hop was pure
   * overhead - and it was the step that died, so it is gone.
   *
   * Guard the assumption rather than trust it: if the source ever lands inside
   * the destination range, stop and say so instead of copying over ourselves.
   */
  sub     x2, x20, x21            /* source - destination */
  ldr     x3, =COPY_SIZE
  cmp     x2, x3
  b.lo    stuck                   /* source sits inside the destination */

  /* Band 1, YELLOW: the destination takes a write and gives it back. */
  mov     x2, x21
  movz    w3, #0x5A5A, lsl #16
  movk    w3, #0xA5A5
  str     w3, [x2]
  ldr     w4, [x2]
  cmp     w3, w4
  b.ne    stuck

  ldr     w0, =YELLOW
  mov     w1, #1
  bl      paint

  /*
   * Bands 2 to 5: is the whole destination there, not just its first word?
   *
   * The single word at the base goes through and the megabyte does not, so the
   * region is either partly backed or something in it objects. Walk it in
   * quarter-megabyte steps; the last band to appear says how far it is good
   * for, and that sets the copy size or moves the destination.
   */
  PROBE_AT x21, 0x00040000, 2, ORANGE
  PROBE_AT x21, 0x00080000, 3, WHITE
  PROBE_AT x21, 0x000C0000, 4, PURPLE
  PROBE_AT x21, 0x000FFFF8, 5, LIME

  /*
   * Bands 6 and 7: how far the source is actually readable.
   *
   * The destination passed every probe across a full megabyte, so the region
   * we write to is sound; what failed was reading the source that far out.
   * Check the two points the copy below will actually touch.
   */
  ldr     x2, =0x00040000
  add     x2, x20, x2
  ldr     w3, [x2]

  ldr     w0, =CYAN
  mov     w1, #6
  bl      paint

  ldr     x2, =(COPY_SIZE - 4)
  add     x2, x20, x2
  ldr     w3, [x2]

  ldr     w0, =BLUE
  mov     w1, #7
  bl      paint

  /*
   * Move the firmware, a word at a time.
   *
   * Not eight bytes, and certainly not the pair form. sboot loads the image at
   * an address ending in 0x54 - four-byte aligned, but not eight - and
   * SCTLR_EL1 reads 0x30C5183A on this device, which has the alignment check
   * enabled. So a 64-bit load from the source faults, and a pair load faults
   * harder. Both were tried, and both are why this stub kept dying while the
   * 32-bit probes either side of the copy sailed through.
   *
   * The destination is 0x86000000 and aligned to anything; the source dictates
   * the access size.
   */
  ldr     x2, =(COPY_SIZE / 4)
  mov     x3, x20
  mov     x4, x21
1:
  ldr     w5, [x3], #4
  str     w5, [x4], #4
  subs    x2, x2, #1
  b.ne    1b

  dsb     sy
  ic      iallu
  dsb     sy
  isb

  /* Band 8, GREEN: the firmware is in place. */
  ldr     w0, =GREEN
  mov     w1, #8
  bl      paint

  b       enter

stuck:
  /* The scratch area took a write and lost it. Say so and stop, rather than
   * carrying on into a copy that cannot work. */
  ldr     w0, =MAGENTA
  mov     w1, #1
  bl      paint_failure
0:
  b       0b

enter:
  /*
   * Hand over to the firmware volume, whose header carries a branch to the SEC
   * entry point. An absolute address, correct now that the image sits where it
   * was linked.
   */
  ldr     x9, =(FD_BASE + FV_OFFSET)
  br      x9

/*
 * Paint a 64-bit value as sixteen hex digits, most significant first.
 *   x0 = value, w1 = row index
 * Clobbers x2-x17. No stack.
 */
painthex:
  mov     x17, x30

  mov     w2, #HEX_ROW_PITCH
  mul     w2, w1, w2
  add     w2, w2, #HEX_TOP
  ldr     w3, =FB_STRIDE
  umull   x2, w2, w3
  ldr     x5, =FB_BASE
  add     x5, x5, x2

  adr     x7, 8f
  ldr     w15, =WHITE
  mov     w16, #0x30

  mov     w6, #0
1:
  mov     x12, x5
  lsr     w13, w6, #3
  mov     w14, #0
2:
  mov     w2, #15
  sub     w2, w2, w14
  lsl     w2, w2, #2
  lsr     x3, x0, x2
  and     x3, x3, #0xF

  add     x4, x7, x3, lsl #3
  ldrb    w4, [x4, w13, uxtw]

  mov     w8, #0
3:
  mov     w9, #7
  sub     w9, w9, w8
  lsr     w10, w4, w9
  tst     w10, #1
  csel    w11, w15, w16, ne

  mov     w2, #HEX_SCALE
4:
  str     w11, [x12], #4
  subs    w2, w2, #1
  b.ne    4b

  add     w8, w8, #1
  cmp     w8, #8
  b.lt    3b

  add     w14, w14, #1
  cmp     w14, #16
  b.lt    2b

  ldr     w2, =FB_STRIDE
  add     x5, x5, x2
  add     w6, w6, #1
  cmp     w6, #HEX_ROWS
  b.lt    1b

  mov     x30, x17
  ret

  .align 3
8:
  .byte 0x7C,0xC6,0xCE,0xDE,0xF6,0xE6,0x7C,0x00   /* 0 */
  .byte 0x30,0x70,0x30,0x30,0x30,0x30,0xFC,0x00   /* 1 */
  .byte 0x7C,0xC6,0x06,0x1C,0x70,0xC0,0xFE,0x00   /* 2 */
  .byte 0x7C,0xC6,0x06,0x3C,0x06,0xC6,0x7C,0x00   /* 3 */
  .byte 0x1C,0x3C,0x6C,0xCC,0xFE,0x0C,0x1E,0x00   /* 4 */
  .byte 0xFE,0xC0,0xFC,0x06,0x06,0xC6,0x7C,0x00   /* 5 */
  .byte 0x38,0x60,0xC0,0xFC,0xC6,0xC6,0x7C,0x00   /* 6 */
  .byte 0xFE,0xC6,0x0C,0x18,0x30,0x30,0x30,0x00   /* 7 */
  .byte 0x7C,0xC6,0xC6,0x7C,0xC6,0xC6,0x7C,0x00   /* 8 */
  .byte 0x7C,0xC6,0xC6,0x7E,0x06,0x0C,0x78,0x00   /* 9 */
  .byte 0x38,0x6C,0xC6,0xC6,0xFE,0xC6,0xC6,0x00   /* A */
  .byte 0xFC,0x66,0x66,0x7C,0x66,0x66,0xFC,0x00   /* B */
  .byte 0x3C,0x66,0xC0,0xC0,0xC0,0x66,0x3C,0x00   /* C */
  .byte 0xF8,0x6C,0x66,0x66,0x66,0x6C,0xF8,0x00   /* D */
  .byte 0xFE,0x62,0x68,0x78,0x68,0x62,0xFE,0x00   /* E */
  .byte 0xFE,0x62,0x68,0x78,0x68,0x60,0xF0,0x00   /* F */

/*
 * Paint one band and show it.
 *   w0 = colour, w1 = band index
 * Clobbers x10-x14. Uses no stack - there is none yet.
 */
paint:
#if !EXYNOS_BOOT_DIAGNOSTICS
  ret
#endif
paint_failure:
  ldr     x10, =FB_BASE
  ldr     w12, =FB_BAND_SZ
  umull   x12, w1, w12
  add     x10, x10, x12

  ldr     w11, =FB_BAND_PX
0:
  str     w0, [x10], #4
  subs    w11, w11, #1
  b.ne    0b

  /* The panel is in MIPI command mode: without a trigger nothing appears. */
  ldr     x13, =DECON_BASE
  ldr     w14, [x13, #DECON_TRIG]
  and     w14, w14, #0xFFFFFFEF
  orr     w14, w14, #0x1
  str     w14, [x13, #DECON_TRIG]

  movz    w14, #0x8000, lsl #16
  str     w14, [x13, #DECON_UPDATE]

  /* Give DECON a frame time to actually send it, or a band followed closely by
   * a reset never reaches the glass. */
  ldr     x14, =0x2000000
1:
  subs    x14, x14, #1
  b.ne    1b

  ret

  .align  3
