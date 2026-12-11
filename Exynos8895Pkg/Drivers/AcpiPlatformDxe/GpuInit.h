// SPDX-License-Identifier: BSD-2-Clause-Patent
//
// Exynos 8895 (dreamlte) G3D / Mali-G71 MP20 power-on, ACPM 260 MHz setup,
// and conditional DSDT GPU0 enablement for AcpiPlatformDxe.
//
#ifndef EXYNOS_GPU_INIT_H_
#define EXYNOS_GPU_INIT_H_

#define EXYNOS_PMU_EMB_G3D_CFG       0x40E0U
#define EXYNOS_PMU_EMB_G3D_STATUS    0x40E4U
#define EXYNOS_PMU_EMB_G3D_DURATION  0x40F0U
#define EXYNOS_PMU_G3D_MASK          0xFU
#define EXYNOS_PMU_G3D_DURATION_VAL  0xFFFFF363U

#define EXYNOS_CMU_G3D_BASE          0x13800000ULL
#define EXYNOS_CMU_G3D_MUX_EMB_USER  0x0100U
#define EXYNOS_CMU_G3D_PLL_CON0      0x0140U
#define EXYNOS_CMU_G3D_PLL_CON2      0x0148U

#define EXYNOS_MALI_BASE             0x13900000ULL
#define EXYNOS_MALI_GPU_ID           0x0000U
#define EXYNOS_MALI_SHADER_PRES_LO   0x0100U
#define EXYNOS_MALI_L2_PRES_LO       0x0120U
#define EXYNOS_MALI_G71_PROD_MASK    0xFFFF0000U
#define EXYNOS_MALI_G71_PROD_ID      0x60A00000U

#define EXYNOS_ACPM_MBOX_BASE        0x16440000ULL
#define EXYNOS_ACPM_SRAM_BASE        0x16500000ULL
#define EXYNOS_ACPM_SRAM_SIZE        0xB400U
#define EXYNOS_ACPM_INITDATA_OFF     0x2850U
#define EXYNOS_ACPM_MBOX_INTGR0      0x0008U
#define EXYNOS_ACPM_MBOX_INTGR1      0x001CU
#define EXYNOS_ACPM_MBOX_INTCR1      0x0020U
#define EXYNOS_ACPM_MBOX_INTSR1      0x0028U
#define EXYNOS_ACPM_FW_IPC_CHANNELS  0x08U
#define EXYNOS_ACPM_FW_IPC_AP_MAX    0x18U
#define EXYNOS_ACPM_CH_STRIDE        0x48U
#define EXYNOS_ACPM_CH_ID            0x00U
#define EXYNOS_ACPM_CH_TYPE          0x0CU
#define EXYNOS_ACPM_CH_RX_REAR       0x10U
#define EXYNOS_ACPM_CH_RX_FRONT      0x14U
#define EXYNOS_ACPM_CH_RX_BASE       0x18U
#define EXYNOS_ACPM_CH_TX_REAR       0x28U
#define EXYNOS_ACPM_CH_TX_FRONT      0x2CU
#define EXYNOS_ACPM_CH_TX_BASE       0x30U
#define EXYNOS_ACPM_CH_Q_LEN         0x34U
#define EXYNOS_ACPM_CH_Q_ELEM_SIZE   0x38U
#define EXYNOS_ACPM_TYPE_QUEUE       1U
#define EXYNOS_ACPM_DVFS_CH          0U
#define EXYNOS_ACPM_DVFS_G3D_IDX     4U
#define EXYNOS_ACPM_DVFS_FREQ_REQ    0U
#define EXYNOS_G3D_START_KHZ         260000U

#if defined(EXYNOS_GPU_ENABLE) && EXYNOS_GPU_ENABLE

STATIC
BOOLEAN
GpuSramRangeOk (
  IN UINT64  Offset,
  IN UINT64  Length
  )
{
  return ((Offset & 3ULL) == 0) &&
         (Length <= EXYNOS_ACPM_SRAM_SIZE) &&
         (Offset <= (EXYNOS_ACPM_SRAM_SIZE - Length));
}

STATIC
BOOLEAN
GpuAcpmSetMinRate (
  IN UINT32  DomainIdx,
  IN UINT32  RateKhz
  )
{
  UINTN   InitBase;
  UINT32  TblOff;
  UINT32  ApMax;
  UINT32  I;
  UINTN   Ent;
  UINT32  Qlen;
  UINT32  Esize;
  UINT32  RxRearOff;
  UINT32  RxFrontOff;
  UINT32  RxBaseOff;
  UINT32  TxRearOff;
  UINT32  TxFrontOff;
  UINT32  TxBaseOff;
  UINTN   TxRear;
  UINTN   TxFront;
  UINTN   TxBase;
  UINTN   RxRear;
  UINTN   RxFront;
  UINTN   RxBase;
  UINT32  Front;
  UINT32  Rear;
  UINT32  Next;
  UINT32  Seq;
  UINT32  Cmd[4];
  UINT32  W;
  UINT32  Us;

  InitBase = (UINTN)(EXYNOS_ACPM_SRAM_BASE + EXYNOS_ACPM_INITDATA_OFF);
  TblOff   = MmioRead32 (InitBase + EXYNOS_ACPM_FW_IPC_CHANNELS);
  ApMax    = MmioRead32 (InitBase + EXYNOS_ACPM_FW_IPC_AP_MAX);
  if ((ApMax == 0) || (ApMax > 64) ||
      !GpuSramRangeOk (TblOff, (UINT64)ApMax * EXYNOS_ACPM_CH_STRIDE))
  {
    DEBUG ((DEBUG_WARN, "ACPI-GPU ACPM channel table implausible (%u/%x)\n", ApMax, TblOff));
    return FALSE;
  }

  for (I = 0; I < ApMax; I++) {
    Ent = (UINTN)(EXYNOS_ACPM_SRAM_BASE + TblOff + (UINT64)I * EXYNOS_ACPM_CH_STRIDE);
    if ((MmioRead32 (Ent + EXYNOS_ACPM_CH_ID) == EXYNOS_ACPM_DVFS_CH) &&
        (MmioRead32 (Ent + EXYNOS_ACPM_CH_TYPE) == EXYNOS_ACPM_TYPE_QUEUE))
    {
      break;
    }
  }

  if (I == ApMax) {
    DEBUG ((DEBUG_WARN, "ACPI-GPU ACPM ch0 missing\n"));
    return FALSE;
  }

  Qlen       = MmioRead32 (Ent + EXYNOS_ACPM_CH_Q_LEN);
  Esize      = MmioRead32 (Ent + EXYNOS_ACPM_CH_Q_ELEM_SIZE);
  RxRearOff  = MmioRead32 (Ent + EXYNOS_ACPM_CH_RX_REAR);
  RxFrontOff = MmioRead32 (Ent + EXYNOS_ACPM_CH_RX_FRONT);
  RxBaseOff  = MmioRead32 (Ent + EXYNOS_ACPM_CH_RX_BASE);
  TxRearOff  = MmioRead32 (Ent + EXYNOS_ACPM_CH_TX_REAR);
  TxFrontOff = MmioRead32 (Ent + EXYNOS_ACPM_CH_TX_FRONT);
  TxBaseOff  = MmioRead32 (Ent + EXYNOS_ACPM_CH_TX_BASE);

  if ((Qlen < 2) || (Qlen > 64) || (Esize < 16) || (Esize > 64) || ((Esize & 3U) != 0) ||
      !GpuSramRangeOk (RxRearOff, 4) || !GpuSramRangeOk (RxFrontOff, 4) ||
      !GpuSramRangeOk (TxRearOff, 4) || !GpuSramRangeOk (TxFrontOff, 4) ||
      !GpuSramRangeOk (RxBaseOff, (UINT64)Qlen * Esize) ||
      !GpuSramRangeOk (TxBaseOff, (UINT64)Qlen * Esize))
  {
    return FALSE;
  }

  /* Firmware RX queue is AP TX queue; firmware TX queue is AP RX queue. */
  TxRear  = (UINTN)(EXYNOS_ACPM_SRAM_BASE + RxRearOff);
  TxFront = (UINTN)(EXYNOS_ACPM_SRAM_BASE + RxFrontOff);
  TxBase  = (UINTN)(EXYNOS_ACPM_SRAM_BASE + RxBaseOff);
  RxRear  = (UINTN)(EXYNOS_ACPM_SRAM_BASE + TxRearOff);
  RxFront = (UINTN)(EXYNOS_ACPM_SRAM_BASE + TxFrontOff);
  RxBase  = (UINTN)(EXYNOS_ACPM_SRAM_BASE + TxBaseOff);

  Front = MmioRead32 (TxFront);
  Rear  = MmioRead32 (TxRear);
  if ((Front >= Qlen) || (Rear >= Qlen)) {
    return FALSE;
  }

  Next = (Front + 1U) % Qlen;
  for (Us = 0; Next == MmioRead32 (TxRear); Us += 10U) {
    if (Us >= 15000U) {
      return FALSE;
    }
    gBS->Stall (10);
  }

  Seq    = 1U;
  Cmd[0] = DomainIdx | (Seq << 16);
  Cmd[1] = RateKhz;
  Cmd[2] = EXYNOS_ACPM_DVFS_FREQ_REQ;
  Cmd[3] = 0U;
  for (W = 0; W < Esize / 4U; W++) {
    MmioWrite32 (TxBase + (UINTN)Esize * Front + W * 4U, (W < 4U) ? Cmd[W] : 0U);
  }
  ArmDataSynchronizationBarrier ();
  MmioWrite32 (TxFront, Next);
  ArmDataSynchronizationBarrier ();
  MmioWrite32 ((UINTN)(EXYNOS_ACPM_MBOX_BASE + EXYNOS_ACPM_MBOX_INTGR0), (1U << EXYNOS_ACPM_DVFS_CH) << 16);

  for (Us = 0; Us <= 50000U; Us += 10U) {
    if ((MmioRead32 ((UINTN)(EXYNOS_ACPM_MBOX_BASE + EXYNOS_ACPM_MBOX_INTSR1)) & (1U << EXYNOS_ACPM_DVFS_CH)) != 0) {
      UINT32  Rr = MmioRead32 (RxRear);
      UINT32  Rf = MmioRead32 (RxFront);
      if ((Rr >= Qlen) || (Rf >= Qlen)) {
        return FALSE;
      }
      for (I = Rr; I != Rf; ) {
        UINTN   Elem = RxBase + (UINTN)Esize * I;
        UINT32  Hdr  = MmioRead32 (Elem);
        if (((Hdr >> 16) & 0x3FU) == Seq) {
          UINT32  ReplyRate = MmioRead32 (Elem + 4U);
          if (I != Rr) {
            UINTN  RearElem = RxBase + (UINTN)Esize * Rr;
            for (W = 0; W < Esize / 4U; W++) {
              MmioWrite32 (Elem + W * 4U, MmioRead32 (RearElem + W * 4U));
            }
          }
          Rr = (Rr + 1U) % Qlen;
          MmioWrite32 (RxRear, Rr);
          if (Rr == MmioRead32 (RxFront)) {
            MmioWrite32 ((UINTN)(EXYNOS_ACPM_MBOX_BASE + EXYNOS_ACPM_MBOX_INTCR1), 1U << EXYNOS_ACPM_DVFS_CH);
            if (Rr != MmioRead32 (RxFront)) {
              MmioWrite32 ((UINTN)(EXYNOS_ACPM_MBOX_BASE + EXYNOS_ACPM_MBOX_INTGR1), 1U << EXYNOS_ACPM_DVFS_CH);
            }
          }
          DEBUG ((DEBUG_INFO, "ACPI-GPU ACPM FREQ_REQ(%u kHz) reply=%u us=%u\n",
                  RateKhz, ReplyRate, Us));
          return TRUE;
        }
        I = (I + 1U) % Qlen;
      }
    }
    gBS->Stall (10);
  }

  DEBUG ((DEBUG_WARN, "ACPI-GPU ACPM FREQ_REQ timeout\n"));
  return FALSE;
}

#if EXYNOS_GPU_546MHZ
STATIC
BOOLEAN
GpuPllWait (
  IN UINTN   Address,
  IN UINT32  Mask,
  IN BOOLEAN Set
  )
{
  UINTN Try;

  for (Try = 0; Try < 500; Try++) {
    if (((MmioRead32 (Address) & Mask) != 0) == Set) {
      return TRUE;
    }
    gBS->Stall (1);
  }
  return FALSE;
}

STATIC
BOOLEAN
GpuSet546Mhz (
  VOID
  )
{
  UINTN  Pll;
  UINTN  LockTime;
  UINT32 Original;
  UINT32 OriginalLockTime;
  UINT32 Target;
  INT32  Voltage;

  Pll = EXYNOS_CMU_G3D_BASE + EXYNOS_CMU_G3D_PLL_CON0;
  LockTime = EXYNOS_CMU_G3D_BASE;
  Original = MmioRead32 (Pll);
  OriginalLockTime = MmioRead32 (LockTime);
  if ((MmioRead32 (EXYNOS_CMU_G3D_BASE + EXYNOS_CMU_G3D_PLL_CON2) & BIT30) != 0 ||
      (Original & (BIT31 | BIT29 | BIT7 | BIT4)) != (BIT31 | BIT29 | BIT4)) {
    return FALSE;
  }

  Voltage = SpeedyXfer (1, 0x24, FALSE, 0);
  if (Voltage < 0 || Voltage > 0x50) {
    return FALSE;
  }
  if (Voltage != 0x50) {
    if (SpeedyXfer (1, 0x24, TRUE, 0x50) < 0) {
      return FALSE;
    }
    gBS->Stall (250);
    if (SpeedyXfer (1, 0x24, FALSE, 0) != 0x50) {
      return FALSE;
    }
  }

  // Use the reference oscillator while setting M=168, P=4, S=1.
  MmioWrite32 (Pll, Original & ~BIT4);
  if (!GpuPllWait (Pll, BIT7, FALSE)) {
    MmioWrite32 (Pll, Original);
    return FALSE;
  }
  MmioAnd32 (Pll, ~BIT31);
  MmioWrite32 (LockTime, 600U);
  Target = (Original & ~((0x3FFU << 16) | (0x3FU << 8) | 7U | BIT29)) |
           (168U << 16) | (4U << 8) | 1U;
  MmioWrite32 (Pll, Target);
  if (GpuPllWait (Pll, BIT29, TRUE) && GpuPllWait (Pll, BIT7, FALSE) &&
      (MmioRead32 (Pll) & ((0x3FFU << 16) | (0x3FU << 8) | 7U | BIT4)) ==
      (Target & ((0x3FFU << 16) | (0x3FU << 8) | 7U | BIT4))) {
    return TRUE;
  }

  // A failed switch leaves GPU0 disabled. Keep the rail at the verified voltage.
  MmioAnd32 (Pll, ~BIT4);
  if (GpuPllWait (Pll, BIT7, FALSE)) {
    MmioAnd32 (Pll, ~BIT31);
    MmioWrite32 (LockTime, OriginalLockTime);
    MmioWrite32 (Pll, Original & ~BIT29);
    (VOID)GpuPllWait (Pll, BIT29, TRUE);
  }
  return FALSE;
}
#endif

STATIC
BOOLEAN
EnsureG3dPowerAndAcpm (
  VOID
  )
{
  UINT32  Polls;
  UINT32  Status;
  UINT32  GpuId;

  MmioWrite32 (EXYNOS8895_PMU_BASE + EXYNOS_PMU_EMB_G3D_DURATION, EXYNOS_PMU_G3D_DURATION_VAL);
  MmioWrite32 ((UINTN)(EXYNOS_CMU_G3D_BASE + EXYNOS_CMU_G3D_PLL_CON2), 0x30000003U);
  MmioOr32 ((UINTN)(EXYNOS_CMU_G3D_BASE + EXYNOS_CMU_G3D_PLL_CON0), BIT4);
  MmioOr32 ((UINTN)(EXYNOS_CMU_G3D_BASE + EXYNOS_CMU_G3D_MUX_EMB_USER), BIT4);
  MmioOr32 (EXYNOS8895_PMU_BASE + EXYNOS_PMU_EMB_G3D_CFG, EXYNOS_PMU_G3D_MASK);

  Status = MmioRead32 (EXYNOS8895_PMU_BASE + EXYNOS_PMU_EMB_G3D_STATUS);
  for (Polls = 0; Polls < 5000U && (Status & EXYNOS_PMU_G3D_MASK) != EXYNOS_PMU_G3D_MASK; Polls++) {
    gBS->Stall (1);
    Status = MmioRead32 (EXYNOS8895_PMU_BASE + EXYNOS_PMU_EMB_G3D_STATUS);
  }

  if ((Status & EXYNOS_PMU_G3D_MASK) != EXYNOS_PMU_G3D_MASK) {
    DEBUG ((DEBUG_ERROR, "ACPI-GPU PMU timeout status=%08X\n", Status));
    return FALSE;
  }

  (VOID)GpuAcpmSetMinRate (EXYNOS_ACPM_DVFS_G3D_IDX, EXYNOS_G3D_START_KHZ);
#if EXYNOS_GPU_546MHZ
  if (!GpuSet546Mhz ()) {
    DEBUG ((DEBUG_ERROR, "ACPI-GPU could not set 546 MHz\n"));
    return FALSE;
  }
#endif

  GpuId = MmioRead32 ((UINTN)(EXYNOS_MALI_BASE + EXYNOS_MALI_GPU_ID));
  if ((GpuId & EXYNOS_MALI_G71_PROD_MASK) != EXYNOS_MALI_G71_PROD_ID) {
    DEBUG ((DEBUG_ERROR, "ACPI-GPU unexpected GPU_ID=%08X\n", GpuId));
    return FALSE;
  }

  DEBUG ((
    DEBUG_INFO,
    "ACPI-GPU ready id=%08X pmu=%08X pll=%08X l2=%08X sh=%08X\n",
    GpuId,
    Status,
    MmioRead32 ((UINTN)(EXYNOS_CMU_G3D_BASE + EXYNOS_CMU_G3D_PLL_CON0)),
    MmioRead32 ((UINTN)(EXYNOS_MALI_BASE + EXYNOS_MALI_L2_PRES_LO)),
    MmioRead32 ((UINTN)(EXYNOS_MALI_BASE + EXYNOS_MALI_SHADER_PRES_LO))
    ));
  return TRUE;
}

STATIC
VOID
PatchDsdtEnableGpu (
  IN OUT UINT8  *DsdtBuf,
  IN     UINTN  DsdtSize
  )
{
  UINTN  Index;

  for (Index = 36; (Index + 6) <= DsdtSize; Index++) {
    if ((DsdtBuf[Index] == 0x08) &&
        (DsdtBuf[Index + 1] == 'G') &&
        (DsdtBuf[Index + 2] == 'P') &&
        (DsdtBuf[Index + 3] == 'E') &&
        (DsdtBuf[Index + 4] == 'N') &&
        (DsdtBuf[Index + 5] == 0x00))
    {
      DsdtBuf[Index + 5] = 0x01;
      DsdtBuf[9] = (UINT8)(DsdtBuf[9] - 1U);
      DEBUG ((DEBUG_INFO, "ACPI-GPU DSDT GPEN patched at 0x%X\n", (UINT32)Index));
      return;
    }
  }
  DEBUG ((DEBUG_WARN, "ACPI-GPU DSDT GPEN token not found\n"));
}

#else

STATIC
BOOLEAN
EnsureG3dPowerAndAcpm (
  VOID
  )
{
  return FALSE;
}

STATIC
VOID
PatchDsdtEnableGpu (
  IN OUT UINT8  *DsdtBuf,
  IN     UINTN  DsdtSize
  )
{
  (VOID)DsdtBuf;
  (VOID)DsdtSize;
}

#endif
#endif
