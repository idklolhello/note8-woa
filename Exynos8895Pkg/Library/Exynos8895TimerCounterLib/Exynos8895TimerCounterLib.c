/** @file
  ArmGenericTimerCounterLib for Exynos 8895, using the physical timer.

  Identical to ArmPkg's ArmGenericTimerPhyCounterLib except for the frequency,
  which cannot be read from the hardware on this SoC.

  CNTFRQ_EL0 is meant to be programmed by the firmware that owns the highest
  exception level, and Samsung's sboot never does: it reads back zero. The
  downstream kernel works around this the same way, which is why exynos8895.dtsi
  carries an explicit clock-frequency on the timer node instead of trusting the
  register.

  We cannot fix the register itself. CNTFRQ_EL0 is writable only from the
  highest implemented exception level, and we run at EL1 underneath Samsung's
  EL2 hypervisor and EL3 firmware, so a write would fault rather than take
  effect.

  Leaving it at zero was not harmless. ArmArchTimerLib divides by the frequency
  to convert microseconds to ticks, and asserts on the way in - which is where
  the firmware actually stopped:

    ASSERT [PeilessSec] ArmArchTimerLib.c(37): TimerFreq != 0

  That assert only became visible once DEBUG() was routed to the persistent RAM
  log. Before that DebugLib was the Null variant, which compiles asserts out
  entirely, so the boot ran on with a zero-frequency timer: every delay
  degenerated, and TimerDxe could not produce a sane period for the Timer
  architectural protocol. That protocol gates the dispatch of BDS, which is
  exactly the symptom we had - all the SEC and DXE markers painting, and the
  boot manager never running.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Library/ArmGenericTimerCounterLib.h>
#include <Library/ArmLib.h>

#include <PlatformConfig.h>

VOID
EFIAPI
ArmGenericTimerEnableTimer (
  VOID
  )
{
  UINTN  TimerCtrlReg;

  TimerCtrlReg  = ArmReadCntpCtl ();
  TimerCtrlReg |= ARM_ARCH_TIMER_ENABLE;
  ArmWriteCntpCtl (TimerCtrlReg);
}

VOID
EFIAPI
ArmGenericTimerReenableTimer (
  VOID
  )
{
}

VOID
EFIAPI
ArmGenericTimerDisableTimer (
  VOID
  )
{
  UINTN  TimerCtrlReg;

  TimerCtrlReg  = ArmReadCntpCtl ();
  TimerCtrlReg &= ~ARM_ARCH_TIMER_ENABLE;
  ArmWriteCntpCtl (TimerCtrlReg);
}

/**
  Set the counter frequency.

  Deliberately does nothing. ArmWriteCntFrq targets CNTFRQ_EL0, which is
  read-only below the highest implemented exception level - so from EL1 the
  write does not merely fail to stick, it traps. TimerDxe calls this during
  initialisation, so letting it through would turn the frequency problem into
  an exception during the setup of the very protocol BDS waits for.

  @param[in] FreqInHz  Ignored.
**/
VOID
EFIAPI
ArmGenericTimerSetTimerFreq (
  IN   UINTN  FreqInHz
  )
{
}

/**
  Return the frequency of the system counter.

  @return  CNTFRQ_EL0 if sboot left something usable there, otherwise the
           oscillator frequency from the device tree.
**/
UINTN
EFIAPI
ArmGenericTimerGetTimerFreq (
  VOID
  )
{
  UINTN  Freq;

  //
  // Prefer the register on the chance that a different bootloader revision
  // does program it - a real value is always better than our assumption.
  //
  Freq = ArmReadCntFrq ();
  if (Freq != 0) {
    return Freq;
  }

  //
  // exynos8895-dreamlte_common.dtsi, fixed-rate-clocks/oscclk:
  // clock-frequency = <26000000>. That oscillator is what feeds the
  // architected counter, and it is the value exynos8895.dtsi puts on the
  // timer node for the kernel to use.
  //
  return EXYNOS8895_ARCH_TIMER_FREQ;
}

UINTN
EFIAPI
ArmGenericTimerGetTimerVal (
  VOID
  )
{
  return ArmReadCntpTval ();
}

VOID
EFIAPI
ArmGenericTimerSetTimerVal (
  IN   UINTN  Value
  )
{
  ArmWriteCntpTval (Value);
}

UINT64
EFIAPI
ArmGenericTimerGetSystemCount (
  VOID
  )
{
  return ArmReadCntPct ();
}

UINTN
EFIAPI
ArmGenericTimerGetTimerCtrlReg (
  VOID
  )
{
  return ArmReadCntpCtl ();
}

VOID
EFIAPI
ArmGenericTimerSetTimerCtrlReg (
  UINTN  Value
  )
{
  ArmWriteCntpCtl (Value);
}

UINT64
EFIAPI
ArmGenericTimerGetCompareVal (
  VOID
  )
{
  return ArmReadCntpCval ();
}

VOID
EFIAPI
ArmGenericTimerSetCompareVal (
  IN   UINT64  Value
  )
{
  ArmWriteCntpCval (Value);
}
