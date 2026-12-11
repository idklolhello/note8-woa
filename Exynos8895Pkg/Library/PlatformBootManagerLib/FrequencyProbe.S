/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Temporarily own EL1 vectors while testing the documented CNTFRQ write.
 * A denied/undefined write is skipped; no unknown secure firmware command.
 * UINT64 ExynosProbeCounterFrequency(UINT64 Hz, UINT64 Result[3]);
 * Result: ESR, trap flag (0 none,1 expected write,2 unexpected), fault ELR.
 */
.text
.balign 4
.global ExynosProbeCounterFrequency
.type ExynosProbeCounterFrequency, %function
ExynosProbeCounterFrequency:
  stp x19, x20, [sp, #-48]!
  stp x21, x22, [sp, #16]
  stp x29, x30, [sp, #32]
  mov x29, sp
  mov x20, x1
  stp xzr, xzr, [x20]
  str xzr, [x20, #16]
  mrs x19, vbar_el1
  mrs x21, daif
  msr daifset, #15
  adrp x9, FrequencyProbeVectors
  add x9, x9, :lo12:FrequencyProbeVectors
  msr vbar_el1, x9
  isb
.global FrequencyProbeWrite
FrequencyProbeWrite:
  msr cntfrq_el0, x0
  isb
  mrs x0, cntfrq_el0
  b .Lrestore
.global FrequencyProbeFailure
FrequencyProbeFailure:
  mov x0, #-1
.Lrestore:
  msr vbar_el1, x19
  isb
  msr daif, x21
  ldp x29, x30, [sp, #32]
  ldp x21, x22, [sp, #16]
  ldp x19, x20, [sp], #48
  ret

.balign 2048
.global FrequencyProbeVectors
FrequencyProbeVectors:
.rept 16
  b FrequencyProbeTrap
  .space 124
.endr
FrequencyProbeTrap:
  stp x9, x10, [sp, #-16]!
  mrs x9, elr_el1
  str x9, [x20, #16]
  mrs x10, esr_el1
  str x10, [x20]
  adr x10, FrequencyProbeWrite
  cmp x9, x10
  b.ne .Lunexpected
  mov x10, #1
  str x10, [x20, #8]
  add x9, x9, #4
  b .Lresume
.Lunexpected:
  mov x10, #2
  str x10, [x20, #8]
  adr x9, FrequencyProbeFailure
.Lresume:
  msr elr_el1, x9
  ldp x9, x10, [sp], #16
  eret
