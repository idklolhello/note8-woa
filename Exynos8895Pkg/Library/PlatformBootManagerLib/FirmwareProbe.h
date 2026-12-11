/** Short bring-up image: query interfaces, then return to recovery.
    Reset register offsets/reasons match Samsung universal8895 kernel's
    sec_ext.h, sec_reboot.c and exynos-reboot.c.
    SPDX-License-Identifier: BSD-2-Clause-Patent
**/
STATIC
BOOLEAN
RecoveryResetAvailable (
  VOID
  )
{
  return (MmioRead32 (EXYNOS8895_PMU_BASE + 0x0500) & BIT0) == 0;
}

STATIC
VOID
ResetToRecovery (
  IN BOOLEAN  ShowMessage
  )
{
  if (ShowMessage) {
    Print (L"Returning to TWRP...\r\n");
    gBS->Stall (1000000);
  }
  DEBUG ((DEBUG_INFO, "Recovery reset requested\n"));
  MmioWrite32 (EXYNOS8895_PMU_BASE + 0x0808, 0x12345678);
  MmioWrite32 (EXYNOS8895_PMU_BASE + 0x080C, 0x12345674);
  ArmDataSynchronizationBarrier ();
  MmioWrite32 (EXYNOS8895_PMU_BASE + 0x0400, 1);
  gBS->Stall (3000000);
  DEBUG ((DEBUG_ERROR, "Recovery reset did not complete\n"));
}

#if EXYNOS_PROBE_ONLY
UINT64 EFIAPI ExynosProbeCounterFrequency (UINT64 Hz, UINT64 Result[3]);
STATIC volatile UINTN mProbeTimerTicks;

STATIC VOID EFIAPI
ProbeTimerTick (EFI_EVENT Event, VOID *Context)
{
  mProbeTimerTicks++;
}

STATIC VOID
RunTimerProbe (VOID)
{
  EFI_EVENT Event;
  EFI_STATUS Status;
  UINT64 Physical, Virtual, PhysicalDelta, VirtualDelta;
  mProbeTimerTicks = 0;
  Status = gBS->CreateEvent (EVT_TIMER | EVT_NOTIFY_SIGNAL, TPL_CALLBACK,
                             ProbeTimerTick, NULL, &Event);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "TIMEPROBE CreateEvent=%r\n", Status));
    return;
  }
  Status = gBS->SetTimer (Event, TimerPeriodic, 1000000); // 100 ms
  if (!EFI_ERROR (Status)) {
    Physical = ArmReadCntPct ();
    Virtual = ArmReadCntvCt ();
    gBS->Stall (1000000);
    PhysicalDelta = ArmReadCntPct () - Physical;
    VirtualDelta = ArmReadCntvCt () - Virtual;
    DEBUG ((DEBUG_INFO, "TIMEPROBE CNTFRQ=%u PHY_DELTA=%lX VIRT_DELTA=%lX TICKS=%u\n",
            (UINT32)ArmReadCntFrq (), PhysicalDelta, VirtualDelta,
            (UINT32)mProbeTimerTicks));
  } else {
    DEBUG ((DEBUG_ERROR, "TIMEPROBE SetTimer=%r\n", Status));
  }
  gBS->CloseEvent (Event); // Closing cancels this timer before its code can unload.
}

STATIC VOID
RunFirmwareProbe (VOID)
{
  ARM_SMC_ARGS Args;
  UINTN Psci, Smccc;
  UINT32 ResetConfig;
  UINT64 FrequencyResult[3];
  UINT64 Before = ArmReadCntFrq ();
  UINT64 After = ExynosProbeCounterFrequency (26000000, FrequencyResult);
  DEBUG ((DEBUG_INFO, "FREQPROBE before=%lX after=%lX trap=%lX ESR=%lX ELR=%lX\n",
          Before, After, FrequencyResult[1], FrequencyResult[0], FrequencyResult[2]));
  RunTimerProbe ();
  ZeroMem (&Args, sizeof (Args));
  Args.Arg0 = ARM_SMC_ID_PSCI_VERSION;
  DEBUG ((DEBUG_INFO, "FWPROBE PSCI_VERSION enter\n"));
  ArmCallSmc (&Args);
  Psci = Args.Arg0;
  DEBUG ((DEBUG_INFO, "FWPROBE PSCI_VERSION result=%lX\n", (UINT64)Psci));
  ZeroMem (&Args, sizeof (Args));
  Args.Arg0 = SMCCC_VERSION;
  DEBUG ((DEBUG_INFO, "FWPROBE SMCCC_VERSION enter\n"));
  ArmCallSmc (&Args);
  Smccc = Args.Arg0;
  ResetConfig = MmioRead32 (EXYNOS8895_PMU_BASE + 0x0500);
  DEBUG ((DEBUG_INFO, "FWPROBE FINAL PSCI=%lX SMCCC=%lX RESETCFG=%08X\n",
          (UINT64)Psci, (UINT64)Smccc, ResetConfig));
  Print (L"Firmware probe: PSCI %lX SMCCC %lX reset %08X\r\n",
         (UINT64)Psci, (UINT64)Smccc, ResetConfig);
  // DFD requires extra reset sequencing. Do not guess it in this diagnostic.
  if (!RecoveryResetAvailable ()) {
    DEBUG ((DEBUG_WARN, "FWPROBE recovery reset skipped: DFD active\n"));
    return;
  }
  ResetToRecovery (TRUE);
}
#endif
