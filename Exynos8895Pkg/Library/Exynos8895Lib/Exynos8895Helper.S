#
#  Early boot action, bring-up progress markers, and an exception handler that
#  reports itself on the panel, for Exynos 8895.
#
#  SPDX-License-Identifier: BSD-2-Clause-Patent
#

#include <AsmMacroLib.h>
#include <PlatformConfig.h>

# The panel is the only diagnostic channel that works on this device. sboot has
# its own exception handler and dumps registers into the RAM console, but its
# PC has repeatedly pointed at instructions that cannot fault - padding nops,
# a "mov x29, sp" - so it cannot be trusted to name the faulting instruction.
#
# So we install our own vectors and paint ESR, ELR and FAR as rows of bits at
# the bottom of the screen. Every future crash then names itself exactly.
#
# Colours are 32-bit BGRA words: a little-endian 0x00RRGGBB lands in memory as
# B, G, R, A.

#define MARKER_FB        0xCC000000
#define MARKER_WIDTH     1440
#define MARKER_STRIDE    (MARKER_WIDTH * 4)
#define MARKER_BAND_ROWS EXYNOS8895_BAND_ROWS
#define MARKER_BAND_PX   (MARKER_WIDTH * MARKER_BAND_ROWS)
#define MARKER_BAND_SZ   (MARKER_BAND_PX * 4)

#define MARKER_DECON     0x12860000
#define MARKER_TRIG      0x70
#define MARKER_UPDATE    0x60

# Hex readouts live below the progress bands: 14 bands of 160 rows end at 2240.
# Sixteen digits at 8x scale is 1024 px wide and 64 px tall.
#define HEX_TOP          EXYNOS8895_HEX_TOP
#define HEX_ROW_PITCH    EXYNOS8895_HEX_ROW_PITCH
#define HEX_SCALE        EXYNOS8895_HEX_SCALE
#define HEX_ROWS         (8 * HEX_SCALE)

# Write a word, read it back, and paint a band if it survived. A mismatch
# leaves the band unpainted; an address the bus does not answer for never
# returns at all, which is just as informative.
.macro PROBE_MEMORY addr, band
  ldr   x2, =\addr
  movz  w3, #0x5A5A, lsl #16
  movk  w3, #0xA5A5
  str   w3, [x2]
  ldr   w4, [x2]
  cmp   w3, w4
  b.ne  9f
  movz  w0, #0xFF, lsl #16
  movk  w0, #0xFFFF
  mov   w1, #\band
  bl    ASM_PFX(Exynos8895PaintBand)
.endm

ASM_FUNC(ArmPlatformPeiBootAction)
  // There is no stack yet - ModuleEntryPoint sets SP only after this returns -
  // so nothing here may touch memory below SP. Keep the return address in a
  // spare register rather than pushing it.
  mov   x28, x30

  // Band 0, RED: the firmware was entered.
  //
  // Painted before anything else, including the watchdog and the vectors, so
  // it separates "the relocation stub handed over successfully" from "it did,
  // and then something here went wrong". The stub leaves this band grey, so
  // red appearing at the top is the handover confirmed.
  movz  w0, #0xFF, lsl #16
  mov   w1, #0
  bl    ASM_PFX(Exynos8895PaintBand)

  // sboot arms the watchdog and expects the Samsung driver to pet it every
  // five seconds (sec_watchdog.sec_pet=5). Nothing in UEFI does, so stop it -
  // the relocation stub already did, but this path also runs when the image
  // was loaded in place and the stub had nothing to do.
  ldr   x0, =EXYNOS8895_WDT_BASE
  str   wzr, [x0, #EXYNOS_WDT_WTCON]

  // Preserve the newest complete staging record in the live pmsg ring.
  // Respect Start/Size so stale bytes outside the current ring are ignored.
  ldr   x4, =EXYNOS8895_RAM_STAGE_ROOT
  stp   xzr, xzr, [x4]
  ldr   x9, =EXYNOS8895_RAMLOG_ZONE1
  ldr   w11, [x9, #4]
  ldr   w12, [x9, #8]
  ldr   x10, =EXYNOS8895_RAMLOG_CAPACITY
  cmp   x11, x10
  b.hs  .Lram_stage_done
  cmp   x12, x10
  b.hi  .Lram_stage_done
  add   x9, x9, #EXYNOS8895_RAMLOG_HDR_SIZE
  adr   x14, .Lram_stage_magic
  mov   x13, #0
.Lram_stage_scan:
  cbz   x12, .Lram_stage_done
  sub   x12, x12, #1
  add   x13, x13, #1
  cbnz  x11, .Lram_stage_decrement
  mov   x11, x10
.Lram_stage_decrement:
  sub   x11, x11, #1
  cmp   x13, #8
  b.lo  .Lram_stage_scan
  add   x3, x11, #8
  cmp   x3, x10
  b.hi  .Lram_stage_scan
  add   x2, x9, x11
  mov   x15, #0
.Lram_stage_compare:
  ldrb  w16, [x2, x15]
  ldrb  w17, [x14, x15]
  cmp   w16, w17
  b.ne  .Lram_stage_scan
  add   x15, x15, #1
  cmp   x15, #7
  b.lo  .Lram_stage_compare
  ldrb  w16, [x2, #7]
  mov   x0, #40
  cmp   w16, #0x31
  b.eq  .Lram_stage_match
  cmp   w16, #0x32
  b.ne  .Lram_stage_scan
  mov   x0, #80
.Lram_stage_match:
  cmp   x13, x0
  b.lo  .Lram_stage_scan
  add   x3, x11, x0
  cmp   x3, x10
  b.hi  .Lram_stage_scan
  mov   x15, #0
.Lram_stage_copy:
  ldrb  w16, [x2, x15]
  strb  w16, [x4, x15]
  add   x15, x15, #1
  cmp   x15, x0
  b.lo  .Lram_stage_copy
  b     .Lram_stage_done
.Lram_stage_magic:
  .ascii "EFIRAM0"
  .balign 4
.Lram_stage_done:
  ldr   x4, =EXYNOS8895_RAM_STAGE_ROOT
  dc    civac, x4
  add   x4, x4, #64
  dc    civac, x4
  dsb   sy

  // Hand the persistent RAM log to this boot.
  //
  // RamLogSerialPortLib writes the whole DEBUG() stream into the ramoops
  // region so it can be read over adb after a reset. It cannot tell its own
  // log from the one Android left there, because both carry the same
  // signature - so clear the signature here, exactly once, before any code
  // that might print. The first write from C then finds it invalid and starts
  // a fresh log.
  //
  // The MMU is still off, so these stores go straight to DRAM; the clean is
  // for the caches sboot may have left holding those lines.
  ldr   x0, =EXYNOS8895_RAMLOG_ZONE0
  str   wzr, [x0]
  dc    civac, x0
  ldr   x0, =EXYNOS8895_RAMLOG_ZONE1
  str   wzr, [x0]
  dc    civac, x0
  dsb   sy

  // Take over exception handling, so a fault reports itself instead of
  // vanishing into sboot's unreliable dump. Only meaningful at EL1; writing
  // VBAR_EL2 from EL1 would itself trap.
  //
  // VBAR needs the table 2048-byte aligned and silently ignores the low bits
  // otherwise - pointing the CPU at whatever sits before the real table.
  // Assembler .align cannot guarantee that here, because the runtime base of
  // this module is decided by GenFv when it places the image in the firmware
  // volume. So copy the table to an address that is aligned by construction.
  // The entries branch through an absolute address, so the copy works.
  //
  // The destination is the unused tail of our own firmware image: the volume
  // holds well under a megabyte of the eight it is given, and MemoryInitPei
  // reserves the whole range, so nothing will ever allocate over it.
  mrs   x0, currentel
  cmp   x0, #4
  b.ne  1f

  adr   x0, ASM_PFX(Exynos8895Vectors)
  ldr   x1, =EXYNOS8895_VECTOR_SCRATCH
  mov   w2, #(2048 / 16)
0:
  ldp   x3, x4, [x0], #16
  stp   x3, x4, [x1], #16
  subs  w2, w2, #1
  b.ne  0b

  ldr   x0, =EXYNOS8895_VECTOR_SCRATCH
  msr   vbar_el1, x0
  isb
1:

  // Band 1, WHITE: the memory the stack will occupy answers and holds what we
  // write. SP will be 0x88000000 and the first push lands just below it.
  ldr   x2, =0x85FFFFD0
  movz  w3, #0x5A5A, lsl #16
  movk  w3, #0xA5A5
  str   w3, [x2]
  ldr   w4, [x2]
  cmp   w3, w4
  b.ne  9f

  movz  w0, #0xFF, lsl #16
  movk  w0, #0xFFFF
  mov   w1, #1
  bl    ASM_PFX(Exynos8895PaintBand)

  // Band 2, YELLOW: CPACR_EL1 takes a write, so enabling FP/SIMD is safe.
  mrs   x2, cpacr_el1
  orr   x2, x2, #(3 << 20)
  msr   cpacr_el1, x2
  isb

  movz  w0, #0xFF, lsl #16
  movk  w0, #0xFF00
  mov   w1, #2
  bl    ASM_PFX(Exynos8895PaintBand)

  // Band 3, CYAN: SCTLR_EL1 takes a write - Samsung's RKP hypervisor is not
  // trapping the virtual memory controls.
  mrs   x2, sctlr_el1
  msr   sctlr_el1, x2
  isb

  movz  w0, #0xFFFF
  mov   w1, #3
  bl    ASM_PFX(Exynos8895PaintBand)

  // Band 4, MAGENTA: TTBR0_EL1 takes a write too.
  mrs   x2, ttbr0_el1
  msr   ttbr0_el1, x2
  isb

  movz  w0, #0xFF, lsl #16
  movk  w0, #0x00FF
  mov   w1, #4
  bl    ASM_PFX(Exynos8895PaintBand)

  // Band 5, ORANGE: the exact prologue instruction the dumps kept accusing,
  // executed at the exact SP CEntryPoint will use.
  movz  x2, #0x8600, lsl #16
  mov   sp, x2
  stp   x29, x30, [sp, #-48]!
  ldp   x29, x30, [sp], #48

  movz  w0, #0xFF, lsl #16
  movk  w0, #0x8000
  mov   w1, #5
  bl    ASM_PFX(Exynos8895PaintBand)

  // Bands 6 and 7: the two things ModuleEntryPoint does between here and
  // CEntryPoint's first marker.
  bl    ASM_PFX(ArmEnableVFP)

  movz  w0, #0xFF, lsl #16
  movk  w0, #0xFFFF
  mov   w1, #6
  bl    ASM_PFX(Exynos8895PaintBand)

  mrs   x2, mpidr_el1

  movz  w0, #0xFF, lsl #16
  movk  w0, #0xFF00
  mov   w1, #7
  bl    ASM_PFX(Exynos8895PaintBand)

  // Bands 8 to 10: the cache sequence CEntryPoint runs, split apart.
  bl    ASM_PFX(ArmDisableDataCache)

  movz  w0, #0xFF, lsl #16
  movk  w0, #0xFFFF
  mov   w1, #8
  bl    ASM_PFX(Exynos8895PaintBand)

  bl    ASM_PFX(ArmInvalidateInstructionCache)

  movz  w0, #0xFFFF
  mov   w1, #9
  bl    ASM_PFX(Exynos8895PaintBand)

  bl    ASM_PFX(ArmEnableInstructionCache)

  movz  w0, #0xFF, lsl #16
  movk  w0, #0x8000
  mov   w1, #10
  bl    ASM_PFX(Exynos8895PaintBand)

  // Band 11, WHITE: the instruction cache invalidated again, now that it is
  // enabled.
  //
  // Enabling the cache is what immediately precedes the hang, and the ordering
  // in CEntryPoint invalidates first and enables second - which leaves nothing
  // guarding against lines fetched between the two. sboot loaded this image
  // with its own caches on; if any of it was never cleaned to the point of
  // coherency, the core can start fetching something other than what is in
  // memory the moment the cache goes live.
  ic    iallu
  dsb   sy
  isb

  movz  w0, #0xFF, lsl #16
  movk  w0, #0xFFFF
  mov   w1, #11
  bl    ASM_PFX(Exynos8895PaintBand)

  // Band 12, CYAN: TPIDRRO_EL0 reads back. It is the one instruction left in
  // ModuleEntryPoint's tail that has never been exercised.
  mrs   x2, tpidrro_el0

  movz  w0, #0xFFFF
  mov   w1, #12
  bl    ASM_PFX(Exynos8895PaintBand)

  // Bands 13 to 16: is the UEFI region actually there?
  //
  // CEntryPoint's last act before SecMain is
  // InvalidateDataCacheRange(UefiMemoryBase, 64 MB), sweeping 0x82000000 to
  // 0x86000000. The hang sits exactly between the marker at the top of
  // CEntryPoint and the one in the memory map, and that sweep is the only
  // thing in between that touches memory nothing has ever verified - the one
  // earlier probe checked a single word at 0x87FFFFD0.
  //
  // This matters on Exynos specifically: an access to an address no slave
  // answers for wedges the bus instead of aborting, which is why the symptom
  // is a hang with no exception rather than a fault.
  PROBE_MEMORY 0x82000000, 13
  PROBE_MEMORY 0x83000000, 14
  PROBE_MEMORY 0x84000000, 15
  PROBE_MEMORY 0x85000000, 16

  // Leave the processor state on screen. If execution later hangs without
  // taking an exception there will be no fault dump at all, and these two
  // registers are the ones worth having: several ArmLib routines spin forever
  // when CurrentEL is anything but EL1 or EL2, and SCTLR says what sboot left
  // the caches and MMU doing.
  //
  // If a fault does happen, the handler overwrites these rows with its own
  // values and paints band 14, so there is no confusing one for the other.

  // Rows 2 and 3: where the stack top comes from, and what is actually there.
  //
  // ModuleEntryPoint does not use PcdCPUCoresStackBase for the primary stack.
  // It loads mSystemMemoryEnd out of memory, adds one, and puts SP there. The
  // value is correct in the image - checked at the byte level - but nothing so
  // far has confirmed what the same location holds once sboot has loaded us.
  //
  // This matters because of how Exynos behaves: a store to an address nothing
  // answers for does not abort, it wedges the bus. A wrong SP would therefore
  // hang in CEntryPoint's prologue with no exception at all, which is exactly
  // the symptom - and it explains why no marker called from C has ever
  // appeared, while every marker called from assembly does.
  // Take the address PC-relatively, not through a literal pool.
  //
  // "ldr x21, =mSystemMemoryEnd" produced 0x800BF948 on hardware, while the
  // variable actually lives at 0x8008E348 - out by 0x31600, pointing into the
  // compressed volume, which is why the first attempt read back instruction
  // encodings instead of a memory limit. Absolute references from this file to
  // a symbol in another section do not survive the conversion to a TE image;
  // the .quad in the vector table works only because it names a symbol in the
  // same section. adrp/add is PC-relative and needs no relocation at all.
  adrp  x21, ASM_PFX(mSystemMemoryEnd)
  add   x21, x21, :lo12:ASM_PFX(mSystemMemoryEnd)


  // Deliberately not written back. The previous build stored a "corrected"
  // value through the bad address above, which put eight bytes somewhere in
  // the middle of the compressed volume. Read first, fix only once the address
  // is known to be right.

9:
  mov   x30, x28
  ret

#
# Exception vectors. Sixteen entries, 128 bytes apart; all of them land in the
# same handler, because at this stage any exception at all is fatal and the
# only useful thing left to do is say where it came from.
#
# Each entry jumps through an absolute address held inside its own 128-byte
# slot, rather than a PC-relative branch, so the table keeps working after it
# is copied to an aligned address. The .quad is a normal relocation, which
# GenFv fixes up along with everything else in the image.
  .align 11
ASM_FUNC(Exynos8895Vectors)
  .irp i, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15
  .align 7
  ldr   x16, 1f
  br    x16
  .align 3
1:
  .quad ASM_PFX(Exynos8895ExceptionHandler)
  .endr

ASM_FUNC(Exynos8895ExceptionHandler)
  // Capture the link register and stack pointer before anything else: the
  // painting below uses bl, which would overwrite x30 and lose the one piece
  // of evidence that says who branched to the bad address.
  mov   x19, x30
  mov   x20, sp

  // Band 20, BRIGHT WHITE: the handler itself was entered. Painted before any
  // system register is touched, so it separates "no exception was taken, we
  // are simply looping" from "an exception was taken but reporting it failed".
  movz  w0, #0xFF, lsl #16
  movk  w0, #0xFFFF
  mov   w1, #20
  bl    .Lpaint_failure_band

  // Nothing else is saved: this never returns. Paint the registers that say
  // what happened, where, and who did it, then stop so the screen can be read.
  mrs   x0, esr_el1
  mov   w1, #0
  bl    ASM_PFX(Exynos8895PaintHex)

  mrs   x0, elr_el1
  mov   w1, #1
  bl    ASM_PFX(Exynos8895PaintHex)

  mrs   x0, far_el1
  mov   w1, #2
  bl    ASM_PFX(Exynos8895PaintHex)

  mov   x0, x19                   // x30 at the moment of the fault: the caller
  mov   w1, #3
  bl    ASM_PFX(Exynos8895PaintHex)

  mov   x0, x20                   // SP, to show whether the stack still stands
  mov   w1, #4
  bl    ASM_PFX(Exynos8895PaintHex)

  bl    ASM_PFX(Exynos8895Flush)
0:
  b     0b

#
# Paint one horizontal band and show it.
#   w0 = colour, w1 = band index (0 at the top)
# Leaf, no stack use. Clobbers x5-x9.
#
ASM_FUNC(Exynos8895PaintBand)
#if !EXYNOS_BOOT_DIAGNOSTICS
  ret
#endif
.Lpaint_failure_band:
  mov   x9, x30

  ldr   x5, =MARKER_FB
  ldr   w6, =MARKER_BAND_SZ
  umull x6, w1, w6
  add   x5, x5, x6

  ldr   w6, =MARKER_BAND_PX
0:
  str   w0, [x5], #4
  subs  w6, w6, #1
  b.ne  0b

  mov   x30, x9
  b     ASM_PFX(Exynos8895Flush)

#
# Paint a 64-bit value as sixteen hex digits, most significant first.
#   x0 = value, w1 = row index
# Leaf, no stack use. Clobbers x2-x17.
#
ASM_FUNC(Exynos8895PaintHex)
  mov   x17, x30

  // Row base = FB + (HEX_TOP + row * HEX_ROW_PITCH) * stride
  mov   w2, #HEX_ROW_PITCH
  mul   w2, w1, w2
  add   w2, w2, #HEX_TOP
  ldr   w3, =MARKER_STRIDE
  umull x2, w2, w3
  ldr   x5, =MARKER_FB
  add   x5, x5, x2

  adr   x7, 8f                    // glyph table
  movz  w15, #0xFF, lsl #16
  movk  w15, #0xFFFF              // lit pixel: white
  mov   w16, #0x30                // unlit: near black, so digits sit on a block

  mov   w6, #0                    // screen row within the digit
1:
  mov   x12, x5
  lsr   w13, w6, #3               // glyph row = screen row / HEX_SCALE
  mov   w14, #0                   // digit index, 0 is the most significant
2:
  mov   w2, #15
  sub   w2, w2, w14
  lsl   w2, w2, #2
  lsr   x3, x0, x2
  and   x3, x3, #0xF              // the nibble this digit shows

  add   x4, x7, x3, lsl #3
  ldrb  w4, [x4, w13, uxtw]       // one row of the glyph, MSB leftmost

  mov   w8, #0                    // glyph column
3:
  mov   w9, #7
  sub   w9, w9, w8
  lsr   w10, w4, w9
  tst   w10, #1
  csel  w11, w15, w16, ne

  mov   w2, #HEX_SCALE
4:
  str   w11, [x12], #4
  subs  w2, w2, #1
  b.ne  4b

  add   w8, w8, #1
  cmp   w8, #8
  b.lt  3b

  add   w14, w14, #1
  cmp   w14, #16
  b.lt  2b

  ldr   w2, =MARKER_STRIDE
  add   x5, x5, x2                // next scanline
  add   w6, w6, #1
  cmp   w6, #HEX_ROWS
  b.lt  1b

  mov   x30, x17
  ret

  // 8x8 glyphs for 0-F, one byte per row, most significant bit leftmost.
  .align 3
8:
  .byte 0x7C,0xC6,0xCE,0xDE,0xF6,0xE6,0x7C,0x00   // 0
  .byte 0x30,0x70,0x30,0x30,0x30,0x30,0xFC,0x00   // 1
  .byte 0x7C,0xC6,0x06,0x1C,0x70,0xC0,0xFE,0x00   // 2
  .byte 0x7C,0xC6,0x06,0x3C,0x06,0xC6,0x7C,0x00   // 3
  .byte 0x1C,0x3C,0x6C,0xCC,0xFE,0x0C,0x1E,0x00   // 4
  .byte 0xFE,0xC0,0xFC,0x06,0x06,0xC6,0x7C,0x00   // 5
  .byte 0x38,0x60,0xC0,0xFC,0xC6,0xC6,0x7C,0x00   // 6
  .byte 0xFE,0xC6,0x0C,0x18,0x30,0x30,0x30,0x00   // 7
  .byte 0x7C,0xC6,0xC6,0x7C,0xC6,0xC6,0x7C,0x00   // 8
  .byte 0x7C,0xC6,0xC6,0x7E,0x06,0x0C,0x78,0x00   // 9
  .byte 0x38,0x6C,0xC6,0xC6,0xFE,0xC6,0xC6,0x00   // A
  .byte 0xFC,0x66,0x66,0x7C,0x66,0x66,0xFC,0x00   // B
  .byte 0x3C,0x66,0xC0,0xC0,0xC0,0x66,0x3C,0x00   // C
  .byte 0xF8,0x6C,0x66,0x66,0x66,0x6C,0xF8,0x00   // D
  .byte 0xFE,0x62,0x68,0x78,0x68,0x62,0xFE,0x00   // E
  .byte 0xFE,0x62,0x68,0x78,0x68,0x60,0xF0,0x00   // F

#
# Make DECON send what is in the framebuffer to the panel, and wait until it
# has. The panel is in MIPI command mode, so pixels alone change nothing.
# Leaf, no stack use. Clobbers x7-x9.
#
ASM_FUNC(Exynos8895Flush)
  ldr   x7, =MARKER_DECON
  ldr   w8, [x7, #MARKER_TRIG]
  and   w8, w8, #0xFFFFFFEF
  orr   w8, w8, #0x1
  str   w8, [x7, #MARKER_TRIG]

  movz  w8, #0x8000, lsl #16
  str   w8, [x7, #MARKER_UPDATE]

  // DECON latches on the panel's next TE and clears the request bit when it
  // does. Guessing a delay instead of waiting for that made this bisect give
  // different answers on identical firmware. Bounded, so a wedged DECON cannot
  // hang the boot.
  ldr   x9, =0x2000000
0:
  ldr   w8, [x7, #MARKER_UPDATE]
  tbz   w8, #31, 1f
  subs  x9, x9, #1
  b.ne  0b
1:
  ldr   x9, =0x4000000
2:
  subs  x9, x9, #1
  b.ne  2b
  ret

ASM_FUNCTION_REMOVE_IF_UNREFERENCED
