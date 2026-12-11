/* SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 * Position-independent AArch64 ACPI Parking Protocol v1 stub for Exynos 8895
 * secondary processors (Cortex-A53 MPIDR 0x101..0x103 + Mongoose M2 0x000..0x003).
 *
 * Copied to offset 0x000 of an EfiReservedMemoryType page below 4 GiB so the
 * entry physical address fits in Samsung PMU's 32-bit INFORM register and the
 * parking loop remains untouched after ExitBootServices().
 *
 * Page + 0x800 holds EXYNOS_PARK_SHARED_DATA (0x100 bytes).
 */

.text
.balign 4
.global Exynos8895ParkCodeStart
.global Exynos8895ParkCodeEnd

Exynos8895ParkCodeStart:
  msr   daifset, #0xF

  // Early breadcrumb before EL/GIC setup so we know whether the core entered ParkPage.
  mrs   x9, mpidr_el1
  ubfx  x11, x9, #8, #1
  eor   x11, x11, #1
  and   x12, x9, #3
  orr   x10, x12, x11, lsl #2
  cmp   x10, #8
  b.hs  .L_hang_bad
  adr   x18, Exynos8895ParkCodeStart
  add   x18, x18, #0x800
  add   x1, x18, #0x100
  mov   w2, #1
  str   w2, [x1, x10, lsl #2]     // Entered[CpuIndex] = 1
  dsb   sy

  // Record incoming CurrentEL (1 or 2). If EL2, drop cleanly to EL1h so all
  // secondaries match BSP (which sboot enters at EL1).
  mrs   x15, CurrentEL
  lsr   x15, x15, #2
  cmp   x15, #2
  b.ne  .L_el1_check

  mov   x1, #(1 << 31)            // HCR_EL2.RW = 1 (AArch64 EL1)
  msr   hcr_el2, x1
  msr   vttbr_el2, xzr
  msr   cptr_el2, xzr
  msr   mdcr_el2, xzr
  mov   x1, #3                    // CNTHCTL_EL2: allow EL1 PCT/PC
  msr   cnthctl_el2, x1
  msr   cntvoff_el2, xzr
  movz  x1, #0x0800
  movk  x1, #0x30D0, lsl #16      // SCTLR_EL1 RES1, M/C/I off, LE
  msr   sctlr_el1, x1
  isb
  adr   x1, .L_at_el1
  msr   elr_el2, x1
  mov   x1, #0x3C5                // EL1h, DAIF masked
  msr   spsr_el2, x1
  eret

.L_el1_check:
  mrs   x1, sctlr_el1
  bic   x1, x1, #0x1              // Clear M(0)
  bic   x1, x1, #0x4              // Clear C(2)
  bic   x1, x1, #0x1000           // Clear I(12)
  msr   sctlr_el1, x1
  isb

.L_at_el1:
  msr   spsel, #1

  // Map MPIDR_EL1 -> logical ACPI CPU index 0..7:
  //   0x100..0x103 (A53, Aff1=1)      -> 0..3
  //   0x000..0x003 (Mongoose, Aff1=0) -> 4..7
  mrs   x9, mpidr_el1
  ubfx  x11, x9, #8, #1
  eor   x11, x11, #1
  and   x12, x9, #3
  orr   x10, x12, x11, lsl #2
  cmp   x10, #8
  b.hs  .L_hang_bad

  // x18 = ParkPage + 0x800 (EXYNOS_PARK_SHARED_DATA)
  adr   x18, Exynos8895ParkCodeStart
  add   x18, x18, #0x800

  add   x1, x18, #0x80
  str   w15, [x1, x10, lsl #2]    // BootEl[CpuIndex]
  mrs   x2, cntfrq_el0
  add   x1, x18, #0xA0
  str   w2, [x1, x10, lsl #2]     // CntFrq[CpuIndex]
  add   x1, x18, #0xC0
  str   x9, [x1, x10, lsl #3]     // Mpidr[CpuIndex]

  // Record 8 architecture/cache ID registers at Data + 0x200 + CpuIndex * 64
  add   x1, x18, #0x200
  add   x1, x1, x10, lsl #6
  mrs   x2, midr_el1
  mrs   x3, ctr_el0
  stp   x2, x3, [x1, #0]
  mrs   x2, id_aa64pfr0_el1
  mrs   x3, id_aa64isar0_el1
  stp   x2, x3, [x1, #16]
  mrs   x2, id_aa64isar1_el1
  mrs   x3, id_aa64mmfr0_el1
  stp   x2, x3, [x1, #32]
  mrs   x2, id_aa64mmfr1_el1
  mrs   x3, id_aa64dfr0_el1
  stp   x2, x3, [x1, #48]

  add   x1, x18, #0x100
  mov   w2, #2
  str   w2, [x1, x10, lsl #2]     // Entered[CpuIndex] = 2 (EL1h ok)
  dsb   sy

  // GIC-400 (GICv2): x16 = GICD (0x10201000), x17 = GICC (0x10202000)
  movz  x16, #0x1020, lsl #16
  movk  x16, #0x1000
  add   x17, x16, #0x1000

  // Discover this core's GIC CPU interface mask via banked GICD_ITARGETSR0..7
  mov   x3, #0
.L_gic_id_loop:
  add   x4, x16, #0x800
  ldr   w5, [x4, x3]
  orr   w5, w5, w5, lsr #16
  orr   w5, w5, w5, lsr #8
  and   w5, w5, #0xFF
  cbnz  w5, .L_gic_id_found
  add   x3, x3, #4
  cmp   x3, #32
  b.lt  .L_gic_id_loop
.L_gic_id_found:
  mov   w14, w5
  add   x1, x18, #0x60
  str   w14, [x1, x10, lsl #2]    // GicMask[CpuIndex]

  // Initialize banked SGI/PPI priorities (0xA0) and enable SGIs 0..15
  movz  w5, #0xA0A0
  movk  w5, #0xA0A0, lsl #16
  mov   x3, #0
  add   x4, x16, #0x400
.L_prio_loop:
  str   w5, [x4, x3]
  add   x3, x3, #4
  cmp   x3, #32
  b.lt  .L_prio_loop

  movz  w5, #0xFFFF
  str   w5, [x16, #0x100]         // GICD_ISENABLER0
  add   x1, x18, #0x100
  mov   w2, #3
  str   w2, [x1, x10, lsl #2]     // Entered[CpuIndex] = 3 (GICD ok)
  dsb   sy

  // Drain any stale pending interrupt on this CPU interface
.L_drain_iar:
  ldr   w5, [x17, #0x0C]          // GICC_IAR
  and   w6, w5, #0x3FF
  cmp   w6, #1020
  b.hs  .L_drain_done
  str   w5, [x17, #0x10]          // GICC_EOIR
  b     .L_drain_iar
.L_drain_done:

  // Enable banked GIC CPU interface (Non-Secure Group 1, PMR=0xFF, BPR=0)
  str   wzr, [x17, #0x08]         // GICC_BPR
  mov   w5, #0xFF
  str   w5, [x17, #0x04]          // GICC_PMR
  ldr   w5, [x17, #0x00]          // GICC_CTLR
  orr   w5, w5, #1
  str   w5, [x17, #0x00]
  dsb   sy
  isb

  // x19 = MailboxAddr[CpuIndex] (per-CPU 4 KiB Device-nGnRnE page)
  ldr   x19, [x18, x10, lsl #3]

  // Notify BSP that this core is configured and entering the parking loop
  add   x1, x18, #0x40
  mov   w2, #1
  dsb   sy
  str   w2, [x1, x10, lsl #2]     // Alive[CpuIndex] = 1
  dsb   sy
  sev

.L_park_loop:
  ldr   w5, [x17, #0x0C]          // GICC_IAR: acknowledge wakeup SGI if any
  and   w6, w5, #0x3FF
  cmp   w6, #1020
  b.hs  .L_no_irq
  str   w5, [x17, #0x10]          // GICC_EOIR
  dsb   sy
.L_no_irq:
  ldr   w4, [x19, #0]             // Mailbox->ProcessorId
  cmn   w4, #1                    // Still 0xFFFFFFFF = parked
  b.eq  .L_wait
  ldr   x5, [x19, #8]             // Mailbox->JumpAddress
  cbnz  x5, .L_launch
  b     .L_park_loop
.L_wait:
  wfi
  b     .L_park_loop

.L_launch:
  // Acknowledge handoff per ARM ACPI Parking Protocol v1
  str   xzr, [x19, #8]
  dsb   sy
  ic    iallu
  dsb   sy
  isb
  mov   x0, x19                   // X0 = ParkedAddress
  br    x5

.L_hang_bad:
  wfi
  b     .L_hang_bad

Exynos8895ParkCodeEnd:
