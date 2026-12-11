/** @file
  The smallest set of ACPI tables Windows will look at.

  Windows ARM64 uses ACPI to discover the platform. The boot manager's
  STATUS_NOT_FOUND by itself does not identify which firmware or BCD resource
  was missing, so installation and publication are checked independently here.

  So this installs four tables, which is the minimum that describes an ARM
  machine:

    DSDT  the boot processor and the non-coherent xHCI controller.
    FADT  hardware-reduced, without PSCI: this sboot returns NOT_SUPPORTED
          for PSCI_VERSION. Legacy Android PSCI calls do not establish 0.2
          compliance. No ACPI sleep states are exposed.
    MADT  the GIC-400: distributor and CPU interface at the addresses the device
          tree gives, and one processor, the core sboot actually boots on.
    GTDT  the architected timer, with the four PPIs from exynos8895.dtsi.

  DSDT AML is generated from Dsdt.asl with Tools/build_acpi.py. The generated
  header is checked in so normal builds do not need ACPICA.

  This is a single-core bring-up description. OS driver compatibility and the
  bootloader's PSCI behavior still require hardware validation.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <PiDxe.h>

#include <IndustryStandard/Acpi65.h>
#include <Guid/Acpi.h>

#include <Library/ArmLib.h>
#include <Library/ArmSmcLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/CacheMaintenanceLib.h>
#include <Library/DxeServicesTableLib.h>
#include <Library/DebugLib.h>
#include <Library/IoLib.h>
#include <Library/PcdLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiDriverEntryPoint.h>

#include <Protocol/AcpiTable.h>

#include <PlatformConfig.h>

#define EXYNOS_OEM_ID     { 'S', 'A', 'M', 'S', 'N', 'G' }
#define EXYNOS_OEM_TABLE  SIGNATURE_64 ('E', 'X', 'Y', 'N', '8', '8', '9', '5')
#define EXYNOS_CREATOR    SIGNATURE_32 ('E', 'X', 'Y', 'N')
#define EXYNOS_REVISION   1

//
// Table headers all look the same; only the signature, length and revision
// differ, and the checksum is left at zero because AcpiTableDxe recomputes it
// when the table is installed.
//
#define EXYNOS_ACPI_HEADER(Signature, Type, Revision) {  \
    Signature,                        /* Signature */    \
    sizeof (Type),                    /* Length */       \
    Revision,                         /* Revision */     \
    0,                                /* Checksum */     \
    EXYNOS_OEM_ID,                    /* OemId */        \
    EXYNOS_OEM_TABLE,                 /* OemTableId */   \
    EXYNOS_REVISION,                  /* OemRevision */  \
    EXYNOS_CREATOR,                   /* CreatorId */    \
    EXYNOS_REVISION                   /* CreatorRevision */ \
  }

#pragma pack(1)

// Generated from the reviewable ASL source; no iasl dependency at firmware build.
#include "Dsdt.h"

//
// Hardware-reduced: no PM registers, SCI or legacy devices. Use the PMU's
// software reset register so the OS can reboot without PSCI SYSTEM_RESET.
//
STATIC EFI_ACPI_6_5_FIXED_ACPI_DESCRIPTION_TABLE  mFadt = {
  EXYNOS_ACPI_HEADER (
    EFI_ACPI_6_5_FIXED_ACPI_DESCRIPTION_TABLE_SIGNATURE,
    EFI_ACPI_6_5_FIXED_ACPI_DESCRIPTION_TABLE,
    EFI_ACPI_6_5_FIXED_ACPI_DESCRIPTION_TABLE_REVISION
    ),
  0,                                              // FirmwareCtrl, no FACS
  0,                                              // Dsdt, filled in on install
  EFI_ACPI_RESERVED_BYTE,                         // Reserved0
  EFI_ACPI_6_5_PM_PROFILE_UNSPECIFIED,            // PreferredPmProfile
  0,                                              // SciInt
  0,                                              // SmiCmd
  0,                                              // AcpiEnable
  0,                                              // AcpiDisable
  0,                                              // S4BiosReq
  0,                                              // PstateCnt
  0,                                              // Pm1aEvtBlk
  0,                                              // Pm1bEvtBlk
  0,                                              // Pm1aCntBlk
  0,                                              // Pm1bCntBlk
  0,                                              // Pm2CntBlk
  0,                                              // PmTmrBlk
  0,                                              // Gpe0Blk
  0,                                              // Gpe1Blk
  0,                                              // Pm1EvtLen
  0,                                              // Pm1CntLen
  0,                                              // Pm2CntLen
  0,                                              // PmTmrLen
  0,                                              // Gpe0BlkLen
  0,                                              // Gpe1BlkLen
  0,                                              // Gpe1Base
  0,                                              // CstCnt
  0,                                              // PLvl2Lat
  0,                                              // PLvl3Lat
  0,                                              // FlushSize
  0,                                              // FlushStride
  0,                                              // DutyOffset
  0,                                              // DutyWidth
  0,                                              // DayAlrm
  0,                                              // MonAlrm
  0,                                              // Century
  0,                                              // IaPcBootArch
  EFI_ACPI_RESERVED_BYTE,                         // Reserved1
  EFI_ACPI_6_5_HW_REDUCED_ACPI | EFI_ACPI_6_5_RESET_REG_SUP |
    EFI_ACPI_6_5_LOW_POWER_S0_IDLE_CAPABLE,
  { EFI_ACPI_6_5_SYSTEM_MEMORY, 32, 0, EFI_ACPI_6_5_DWORD,
    EXYNOS8895_PMU_BASE + EXYNOS_PMU_SWRESET },     // ResetReg
  EXYNOS_PMU_SWRESET_VALUE,                       // ResetValue
  0,                                              // ArmBootArch: no PSCI 0.2
  EFI_ACPI_6_5_FIXED_ACPI_DESCRIPTION_TABLE_MINOR_REVISION, // MinorVersion
  0,                                              // XFirmwareCtrl
  0,                                              // XDsdt, filled in on install
  { EFI_ACPI_6_5_SYSTEM_MEMORY, 0, 0, EFI_ACPI_6_5_UNDEFINED, 0 }, // XPm1aEvtBlk
  { EFI_ACPI_6_5_SYSTEM_MEMORY, 0, 0, EFI_ACPI_6_5_UNDEFINED, 0 }, // XPm1bEvtBlk
  { EFI_ACPI_6_5_SYSTEM_MEMORY, 0, 0, EFI_ACPI_6_5_UNDEFINED, 0 }, // XPm1aCntBlk
  { EFI_ACPI_6_5_SYSTEM_MEMORY, 0, 0, EFI_ACPI_6_5_UNDEFINED, 0 }, // XPm1bCntBlk
  { EFI_ACPI_6_5_SYSTEM_MEMORY, 0, 0, EFI_ACPI_6_5_UNDEFINED, 0 }, // XPm2CntBlk
  { EFI_ACPI_6_5_SYSTEM_MEMORY, 0, 0, EFI_ACPI_6_5_UNDEFINED, 0 }, // XPmTmrBlk
  { EFI_ACPI_6_5_SYSTEM_MEMORY, 0, 0, EFI_ACPI_6_5_UNDEFINED, 0 }, // XGpe0Blk
  { EFI_ACPI_6_5_SYSTEM_MEMORY, 0, 0, EFI_ACPI_6_5_UNDEFINED, 0 }, // XGpe1Blk
  { EFI_ACPI_6_5_SYSTEM_MEMORY, 0, 0, EFI_ACPI_6_5_UNDEFINED, 0 }, // SleepControlReg
  { EFI_ACPI_6_5_SYSTEM_MEMORY, 0, 0, EFI_ACPI_6_5_UNDEFINED, 0 }, // SleepStatusReg
  0                                               // HypervisorVendorIdentity
};

//
// All 8 processors: 4x Cortex-A53 (cluster 1, MPIDR 0x100..0x103, LITTLE) plus
// 4x Mongoose M2 (cluster 0, MPIDR 0x000..0x003, big). The boot core is 0x100.
// Secondary cores are woken in DXE via Exynos PMU + legacy PSCI 0.1 CPU_ON
// and parked in EfiReservedMemoryType using ARM ACPI Parking Protocol v1.
//
#define EXYNOS_NUM_CORES        8
#define EXYNOS_EFF_LITTLE       0
#define EXYNOS_EFF_BIG          1
#define EXYNOS_PSCI_CPU_ON      0xC4000003UL
#define EXYNOS_DD_BASE          0x16840000ULL
#define EXYNOS_CMU_CPUCL0_BASE  0x16800000ULL
#define EXYNOS_CMU_CPUCL1_BASE  0x16900000ULL
#define EXYNOS_SPEEDY_BASE      0x15B50000ULL
#define EXYNOS_PMU_QCH_CFG      0x3C20U
#define EXYNOS_PMU_QCH_STAT     0x3C24U
#define EXYNOS_PMU_CLKSTOP_CFG  0x45C0U
#define EXYNOS_PMU_CLKSTOP_STAT 0x45C4U
#define EXYNOS_PMU_SEQ_OPT      0x2488U
#define EXYNOS_PARK_MAX_ADDR    0x00000000DFFFFFFFULL

typedef struct {
  UINT64  MailboxAddr[EXYNOS_NUM_CORES]; // +0x00
  UINT32  Alive[EXYNOS_NUM_CORES];       // +0x40
  UINT32  GicMask[EXYNOS_NUM_CORES];     // +0x60
  UINT32  BootEl[EXYNOS_NUM_CORES];      // +0x80
  UINT32  CntFrq[EXYNOS_NUM_CORES];      // +0xA0
  UINT64  Mpidr[EXYNOS_NUM_CORES];       // +0xC0
  UINT32  Entered[EXYNOS_NUM_CORES];     // +0x100
  UINT32  Pad[(0x200 - 0x120) / 4];      // +0x120..0x1FF
  UINT64  SysRegs[EXYNOS_NUM_CORES][8];  // +0x200: midr, ctr, pfr0, isar0, isar1, mmfr0, mmfr1, clidr
} EXYNOS_PARK_SHARED_DATA;

extern UINT8  Exynos8895ParkCodeStart[];
extern UINT8  Exynos8895ParkCodeEnd[];

STATIC CONST UINT64  mCpuMpidrs[EXYNOS_NUM_CORES] = {
  0x100, 0x101, 0x102, 0x103,
  0x000, 0x001, 0x002, 0x003
};

typedef struct {
  EFI_ACPI_6_5_MULTIPLE_APIC_DESCRIPTION_TABLE_HEADER    Header;
  EFI_ACPI_6_5_GIC_STRUCTURE                             Gic[EXYNOS_NUM_CORES];
  EFI_ACPI_6_5_GIC_DISTRIBUTOR_STRUCTURE                 Distributor;
} EXYNOS_MADT;

#define EXYNOS_GICC_TEMPLATE(CpuUid, MpidrVal, EffClass) { \
    EFI_ACPI_6_5_GIC,                    /* Type */ \
    sizeof (EFI_ACPI_6_5_GIC_STRUCTURE), /* Length */ \
    EFI_ACPI_RESERVED_WORD,              /* Reserved1 */ \
    0,                                   /* CPUInterfaceNumber */ \
    (CpuUid),                            /* AcpiProcessorUid */ \
    0,                                   /* Flags */ \
    1,                                   /* ParkingProtocolVersion */ \
    0,                                   /* PerformanceInterruptGsiv */ \
    0,                                   /* ParkedAddress */ \
    EXYNOS8895_GICC_BASE,                /* PhysicalBaseAddress */ \
    0,                                   /* GICV */ \
    0,                                   /* GICH */ \
    0,                                   /* VGICMaintenanceInterrupt */ \
    0,                                   /* GICRBaseAddress */ \
    (MpidrVal),                          /* MPIDR */ \
    (EffClass),                          /* ProcessorPowerEfficiencyClass */ \
    EFI_ACPI_RESERVED_BYTE,              /* Reserved2 */ \
    0,                                   /* SpeOverflowInterrupt */ \
    0                                    /* TrbeInterrupt */ \
  }

STATIC EXYNOS_MADT  mMadt = {
  {
    EXYNOS_ACPI_HEADER (
      EFI_ACPI_6_5_MULTIPLE_APIC_DESCRIPTION_TABLE_SIGNATURE,
      EXYNOS_MADT,
      EFI_ACPI_6_5_MULTIPLE_APIC_DESCRIPTION_TABLE_REVISION
      ),
    0,                                   // LocalApicAddress, meaningless here
    0                                    // Flags, no 8259 to be compatible with
  },
  {
    EXYNOS_GICC_TEMPLATE (0, 0x100, EXYNOS_EFF_LITTLE),
    EXYNOS_GICC_TEMPLATE (1, 0x101, EXYNOS_EFF_LITTLE),
    EXYNOS_GICC_TEMPLATE (2, 0x102, EXYNOS_EFF_LITTLE),
    EXYNOS_GICC_TEMPLATE (3, 0x103, EXYNOS_EFF_LITTLE),
    EXYNOS_GICC_TEMPLATE (4, 0x000, EXYNOS_EFF_BIG),
    EXYNOS_GICC_TEMPLATE (5, 0x001, EXYNOS_EFF_BIG),
    EXYNOS_GICC_TEMPLATE (6, 0x002, EXYNOS_EFF_BIG),
    EXYNOS_GICC_TEMPLATE (7, 0x003, EXYNOS_EFF_BIG)
  },
  {
    EFI_ACPI_6_5_GICD,                                // Type
    sizeof (EFI_ACPI_6_5_GIC_DISTRIBUTOR_STRUCTURE),  // Length
    EFI_ACPI_RESERVED_WORD,                           // Reserved1
    0,                                                // GicId
    EXYNOS8895_GICD_BASE,                             // PhysicalBaseAddress
    0,                                                // SystemVectorBase
    2,                                                // GicVersion: GIC-400
    { EFI_ACPI_RESERVED_BYTE, EFI_ACPI_RESERVED_BYTE, EFI_ACPI_RESERVED_BYTE }
  }
};

//
// The architected timer. The interrupt numbers are the PPIs from
// exynos8895.dtsi, already turned into INTIDs by the PCDs the timer driver
// uses, so the two descriptions cannot drift apart.
//
// No memory-mapped counter block: this SoC's is not described anywhere and
// nothing needs it, so both addresses are the "not provided" value.
//
STATIC EFI_ACPI_6_5_GENERIC_TIMER_DESCRIPTION_TABLE  mGtdt = {
  EXYNOS_ACPI_HEADER (
    EFI_ACPI_6_5_GENERIC_TIMER_DESCRIPTION_TABLE_SIGNATURE,
    EFI_ACPI_6_5_GENERIC_TIMER_DESCRIPTION_TABLE,
    EFI_ACPI_6_5_GENERIC_TIMER_DESCRIPTION_TABLE_REVISION
    ),
  MAX_UINT64,                            // CntControlBasePhysicalAddress
  EFI_ACPI_RESERVED_DWORD,               // Reserved
  FixedPcdGet32 (PcdArmArchTimerSecIntrNum),  // SecurePL1TimerGSIV
  0,                                     // SecurePL1TimerFlags
  FixedPcdGet32 (PcdArmArchTimerIntrNum),     // NonSecurePL1TimerGSIV
  0,                                     // NonSecurePL1TimerFlags
  FixedPcdGet32 (PcdArmArchTimerVirtIntrNum), // VirtualTimerGSIV
  0,                                     // VirtualTimerFlags
  FixedPcdGet32 (PcdArmArchTimerHypIntrNum),  // NonSecurePL2TimerGSIV
  0,                                     // NonSecurePL2TimerFlags
  MAX_UINT64,                            // CntReadBasePhysicalAddress
  0,                                     // PlatformTimerCount
  0,                                     // PlatformTimerOffset
  0,                                     // VirtualPL2TimerGSIV
  0                                      // VirtualPL2TimerFlags
};

#pragma pack()

#include "AcpiValidation.h"

// Microsoft ARM parking protocol v1 requires a separate reserved 4 KiB mailbox
// page per processor mapped as Device memory (EFI_MEMORY_UC).
STATIC EFI_PHYSICAL_ADDRESS  mMailboxBase;
STATIC EFI_PHYSICAL_ADDRESS  mParkPage;

STATIC EFI_STATUS
PrepareMailboxes (VOID)
{
  EFI_STATUS                        Status;
  EFI_GCD_MEMORY_SPACE_DESCRIPTOR   Descriptor;
  EFI_PHYSICAL_ADDRESS              Address;
  UINTN                             Idx;
  EFI_PHYSICAL_ADDRESS              PageAddr;

  Address = EXYNOS_PARK_MAX_ADDR;
  Status = gBS->AllocatePages (
                  AllocateMaxAddress,
                  EfiReservedMemoryType,
                  EXYNOS_NUM_CORES,
                  &Address
                  );
  DEBUG ((DEBUG_INFO, "ACPI-MBOX allocate %u pages=%r addr=%lX\n",
          (UINT32)EXYNOS_NUM_CORES, Status, Address));
  if (EFI_ERROR (Status)) {
    return Status;
  }

  ZeroMem ((VOID *)(UINTN)Address, EXYNOS_NUM_CORES * EFI_PAGE_SIZE);
  WriteBackInvalidateDataCacheRange ((VOID *)(UINTN)Address, EXYNOS_NUM_CORES * EFI_PAGE_SIZE);

  for (Idx = 0; Idx < EXYNOS_NUM_CORES; Idx++) {
    PageAddr = Address + Idx * EFI_PAGE_SIZE;
    Status = gDS->GetMemorySpaceDescriptor (PageAddr, &Descriptor);
    if (EFI_ERROR (Status)) {
      return Status;
    }
    if ((Descriptor.Capabilities & EFI_MEMORY_UC) == 0) {
      Status = gDS->SetMemorySpaceCapabilities (
                      PageAddr,
                      EFI_PAGE_SIZE,
                      Descriptor.Capabilities | EFI_MEMORY_UC
                      );
      if (EFI_ERROR (Status)) {
        return Status;
      }
    }
    Status = gDS->SetMemorySpaceAttributes (PageAddr, EFI_PAGE_SIZE, EFI_MEMORY_UC);
    if (EFI_ERROR (Status)) {
      return Status;
    }
    *(volatile UINT32 *)(UINTN)(PageAddr + 0) = MAX_UINT32;
    *(volatile UINT64 *)(UINTN)(PageAddr + 8) = 0;
    mMadt.Gic[Idx].ParkedAddress = PageAddr;
  }

  ArmDataSynchronizationBarrier ();
  mMailboxBase = Address;
  DEBUG ((DEBUG_INFO, "ACPI: 8 mailboxes mapped UC at %lX\n", mMailboxBase));
  return EFI_SUCCESS;
}

STATIC BOOLEAN
WaitPmuMask (
  IN UINTN   Addr,
  IN UINT32  Mask,
  IN UINT32  Expected
  )
{
  UINTN  Try;

  for (Try = 0; Try < 5000; Try++) {
    if ((MmioRead32 (Addr) & Mask) == Expected) {
      return TRUE;
    }
    gBS->Stall (10);
  }
  return FALSE;
}

STATIC INT32
SpeedyXfer (
  IN UINT32   Slave,
  IN UINT32   Reg,
  IN BOOLEAN  Write,
  IN UINT8    Val
  )
{
  UINTN  Try;

  MmioWrite32 (EXYNOS_SPEEDY_BASE + 0x004, BIT31); // FIFO reset
  gBS->Stall (10);
  MmioWrite32 (EXYNOS_SPEEDY_BASE + 0x004, (1U << 8) | 1U);
  MmioWrite32 (EXYNOS_SPEEDY_BASE + 0x00C, Write ? 0x80300011U : 0x80070301U);
  MmioWrite32 (EXYNOS_SPEEDY_BASE + 0x010, 0xFFFFFFFFU);
  MmioWrite32 (
    EXYNOS_SPEEDY_BASE + 0x008,
    BIT19 | (Write ? BIT20 : 0U) | ((Slave & 0xFU) << 15) | ((Reg & 0xFFU) << 7)
    );
  if (Write) {
    MmioWrite32 (EXYNOS_SPEEDY_BASE + 0x034, Val);
  }
  for (Try = 0; Try < 1000; Try++) {
    if ((MmioRead32 (EXYNOS_SPEEDY_BASE + 0x010) & BIT0) != 0) {
      MmioWrite32 (EXYNOS_SPEEDY_BASE + 0x010, 0xFFFFFFFFU);
      return Write ? 0 : (INT32)(MmioRead32 (EXYNOS_SPEEDY_BASE + 0x038) & 0xFFU);
    }
    gBS->Stall (10);
  }
  return -1;
}

#include "GpuInit.h"

#define EXYNOS_CMU_SHARED0_CON0       0x15A80120ULL
#define EXYNOS_CMU_MIF0_CON0          0x16000100ULL
#define EXYNOS_CMU_TOP_CL0_SW_MUX     0x15A81034ULL
#define EXYNOS_CMU_TOP_CL0_SW_GATE    0x15A82040ULL
#define EXYNOS_CMU_TOP_CL1_SW_MUX     0x15A8103CULL
#define EXYNOS_CMU_TOP_CL1_SW_GATE    0x15A82044ULL

// Target operating points calibrated on live SM-G950F silicon:
// - CPUCL1 (4x Cortex-A53, BUCK3): 1690 MHz (P=3, M=195, S=0, VCO=1690 MHz)
//   at 1100.0 mV (vsel 0x80; measured 1081.25 mV + 18.75 mV margin).
// - CPUCL0 (4x Mongoose M2, BUCK2): 2002 MHz (P=3, M=462, S=1, VCO=4004 MHz)
//   at  987.5 mV (vsel 0x6E; measured  918.75 mV + 68.75 mV margin).
// S2MPS17 BUCK1..4 voltage step: 300 mV + 6.25 mV * vsel.
#define EXYNOS_BUCK2_TARGET_VSEL  0x6EU
#define EXYNOS_BUCK2_MAX_VSEL     0x84U
#define EXYNOS_BUCK3_TARGET_VSEL  0x80U
#define EXYNOS_BUCK3_MAX_VSEL     0x8CU

#define EXYNOS_CPUCL0_PLL_P       3U
#define EXYNOS_CPUCL0_PLL_M       462U
#define EXYNOS_CPUCL0_PLL_S       1U
#define EXYNOS_CPUCL1_PLL_P       3U
#define EXYNOS_CPUCL1_PLL_M       195U
#define EXYNOS_CPUCL1_PLL_S       0U

STATIC BOOLEAN  mCpuClocksLogged = FALSE;

STATIC VOID
WriteDivField (
  IN UINTN   DivAddr,
  IN UINT32  Val
  )
{
  UINTN  Try;

  MmioWrite32 (DivAddr, Val);
  for (Try = 0; Try < 1000 && (MmioRead32 (DivAddr) & BIT16) != 0; Try++) {
    gBS->Stall (1);
  }
}

STATIC VOID
BumpDivFloor (
  IN UINTN   DivAddr,
  IN UINT32  MinDiv
  )
{
  UINT32  Val = MmioRead32 (DivAddr);

  if ((Val & 0xFU) < MinDiv) {
    WriteDivField (DivAddr, (Val & ~0xFU) | (MinDiv & 0xFU));
  }
}

STATIC VOID
EnsureCpuDivUnity (
  IN UINTN  DivAddr
  )
{
  UINT32  Val = MmioRead32 (DivAddr);

  if ((Val & 0xFU) != 0) {
    WriteDivField (DivAddr, Val & ~0xFU);
  }
}

STATIC BOOLEAN
SwitchClusterToBypass (
  IN UINTN    CmuBase,
  IN BOOLEAN  IsCluster0
  )
{
  UINTN   TopMux  = IsCluster0 ? EXYNOS_CMU_TOP_CL0_SW_MUX  : EXYNOS_CMU_TOP_CL1_SW_MUX;
  UINTN   TopGate = IsCluster0 ? EXYNOS_CMU_TOP_CL0_SW_GATE : EXYNOS_CMU_TOP_CL1_SW_GATE;
  UINTN   SwAddr  = CmuBase + 0x100;
  UINTN   MuxAddr = CmuBase + 0x1000;
  UINT32  GateVal;
  UINTN   Try;

  // CLKCMU_CPUCLx_SWITCH input 0 is DIV_PLL_SHARED0_DIV2 (1066 MHz).
  if ((MmioRead32 (EXYNOS_CMU_SHARED0_CON0) & BIT29) == 0 ||
      (MmioRead32 (TopMux) & 0x3U) != 0) {
    return FALSE;
  }

  GateVal = MmioRead32 (TopGate);
  if ((GateVal & (BIT28 | BIT21)) == 0) {
    MmioOr32 (TopGate, BIT21);
  }

  MmioOr32 (SwAddr, BIT4);
  for (Try = 0; Try < 200 && (MmioRead32 (SwAddr) & BIT7) != 0; Try++) {
    gBS->Stall (1);
  }

  MmioOr32 (MuxAddr, BIT0);
  for (Try = 0; Try < 200 && (MmioRead32 (MuxAddr) & BIT16) != 0; Try++) {
    gBS->Stall (1);
  }

  return (MmioRead32 (MuxAddr) & BIT0) != 0;
}

STATIC BOOLEAN
ConfigureClusterPll (
  IN UINTN    CmuBase,
  IN UINT32   M,
  IN UINT32   P,
  IN UINT32   S,
  IN BOOLEAN  IsCluster0
  )
{
  UINTN    ConAddr  = CmuBase + 0x120;
  UINTN    Con2Addr = CmuBase + 0x128;
  UINTN    MuxAddr  = CmuBase + 0x1000;
  UINT32   Con      = MmioRead32 (ConAddr);
  UINT32   Con2     = MmioRead32 (Con2Addr);
  UINT32   Mux      = MmioRead32 (MuxAddr);
  UINT32   PmsMask  = (0x3FFU << 16) | (0x3FU << 8) | 0x7U;
  UINT32   TargetCon;
  UINTN    Try;
  BOOLEAN  Bypassed;
  BOOLEAN  Ok = FALSE;

  if ((Con2 & BIT30) != 0) {
    return FALSE;
  }

  if ((Con & BIT31) != 0 &&
      (Con & BIT29) != 0 &&
      (Con & BIT4) != 0 &&
      ((Con >> 16) & 0x3FFU) == M &&
      ((Con >> 8) & 0x3FU) == P &&
      (Con & 0x7U) == S &&
      (Mux & BIT0) == 0) {
    return TRUE;
  }

  // Safely scale sub-bus dividers before boosting core clock.
  if (IsCluster0) {
    EnsureCpuDivUnity (CmuBase + 0x180C);
    BumpDivFloor (CmuBase + 0x1800, 3U); // ACLK <= ~500 MHz
    BumpDivFloor (CmuBase + 0x1804, 5U); // ATCLK <= ~334 MHz
    BumpDivFloor (CmuBase + 0x1810, 7U); // PCLK <= ~250 MHz (3-bit hw max 7)
    BumpDivFloor (CmuBase + 0x1814, 7U); // PCLKDBG <= ~250 MHz
  } else {
    EnsureCpuDivUnity (CmuBase + 0x1814);
    BumpDivFloor (CmuBase + 0x1800, 2U); // ACLK <= ~563 MHz
    BumpDivFloor (CmuBase + 0x1804, 3U); // ATCLK <= ~422 MHz
    BumpDivFloor (CmuBase + 0x180C, 7U); // PCLKDBG <= ~211 MHz
    BumpDivFloor (CmuBase + 0x1818, 7U); // PCLK <= ~211 MHz
  }

  // Park the cluster on CLKCMU_CPUCLx_SWITCH (1066 MHz) like ra_set_rate/vclk_set_rate
  // so BSP/APs never drop to 26 MHz OSCCLK during PLL reconfiguration.
  Bypassed = SwitchClusterToBypass (CmuBase, IsCluster0);

  // Exact Exynos CMUCAL ra_set_pll_rate sequence:
  // clear MUX_SEL (BIT4), wait MUX_BUSY (BIT7), clear ENABLE (BIT31),
  // set LOCKTIME = P * 150, then write PMS | BIT31 | BIT4 together and wait LOCK (BIT29).
  MmioAnd32 (ConAddr, ~BIT4);
  for (Try = 0; Try < 200 && (MmioRead32 (ConAddr) & BIT7) != 0; Try++) {
    gBS->Stall (1);
  }
  MmioAnd32 (ConAddr, ~BIT31);
  MmioWrite32 (CmuBase + 0x000, P * 150U);

  TargetCon = (Con & ~(PmsMask | BIT31 | BIT29 | BIT4)) |
              ((M & 0x3FFU) << 16) | ((P & 0x3FU) << 8) | (S & 0x7U) |
              BIT31 | BIT4;
  MmioWrite32 (ConAddr, TargetCon);
  for (Try = 0; Try < 500 && (MmioRead32 (ConAddr) & BIT29) == 0; Try++) {
    gBS->Stall (1);
  }

  if ((MmioRead32 (ConAddr) & BIT29) != 0 && (MmioRead32 (ConAddr) & BIT4) != 0) {
    for (Try = 0; Try < 200 && (MmioRead32 (ConAddr) & BIT7) != 0; Try++) {
      gBS->Stall (1);
    }
    if ((MmioRead32 (MuxAddr) & BIT0) != 0) {
      MmioAnd32 (MuxAddr, ~BIT0);
      for (Try = 0; Try < 200 && (MmioRead32 (MuxAddr) & BIT16) != 0; Try++) {
        gBS->Stall (1);
      }
    }
    Ok = ((MmioRead32 (MuxAddr) & BIT0) == 0);
  } else if (!Bypassed && !IsCluster0) {
    // Restore original cluster 1 PLL with BIT31 | BIT4 if switch bypass was unavailable.
    MmioWrite32 (CmuBase + 0x000, ((Con >> 8) & 0x3FU) * 150U);
    MmioWrite32 (ConAddr, (Con & ~BIT29) | BIT31 | BIT4);
    for (Try = 0; Try < 500 && (MmioRead32 (ConAddr) & BIT29) == 0; Try++) {
      gBS->Stall (1);
    }
  }

  return Ok;
}

STATIC VOID
EnsureMongoosePowerRail (VOID)
{
  INT32    B1Ctrl = SpeedyXfer (1, 0x19, FALSE, 0);
  INT32    B1Out  = SpeedyXfer (1, 0x1A, FALSE, 0);
  INT32    B2Ctrl = SpeedyXfer (1, 0x1B, FALSE, 0);
  INT32    B2Out  = SpeedyXfer (1, 0x1C, FALSE, 0);
  INT32    B3Ctrl = SpeedyXfer (1, 0x1D, FALSE, 0);
  INT32    B3Out  = SpeedyXfer (1, 0x1E, FALSE, 0);
  INT32    B4Ctrl = SpeedyXfer (1, 0x1F, FALSE, 0);
  INT32    B4Out  = SpeedyXfer (1, 0x20, FALSE, 0);
  BOOLEAN  Changed = FALSE;

  DEBUG ((DEBUG_INFO, "ACPI-SMP PMIC B1=%02X/%02X B2=%02X/%02X B3=%02X/%02X B4=%02X/%02X\n",
          B1Ctrl, B1Out, B2Ctrl, B2Out, B3Ctrl, B3Out, B4Ctrl, B4Out));

  if (B2Ctrl >= 0 && B2Out >= 0) {
    if ((UINT32)B2Out < EXYNOS_BUCK2_TARGET_VSEL || (UINT32)B2Out > EXYNOS_BUCK2_MAX_VSEL) {
      SpeedyXfer (1, 0x1C, TRUE, (UINT8)EXYNOS_BUCK2_TARGET_VSEL);
      Changed = TRUE;
    }
    if ((B2Ctrl & 0xC0) != 0xC0) {
      SpeedyXfer (1, 0x1B, TRUE, (UINT8)(B2Ctrl | 0xC0));
      Changed = TRUE;
    }
  }

  if (B3Ctrl >= 0 && B3Out >= 0) {
    if ((UINT32)B3Out < EXYNOS_BUCK3_TARGET_VSEL || (UINT32)B3Out > EXYNOS_BUCK3_MAX_VSEL) {
      SpeedyXfer (1, 0x1E, TRUE, (UINT8)EXYNOS_BUCK3_TARGET_VSEL);
      Changed = TRUE;
    }
    if ((B3Ctrl & 0xC0) == 0) {
      SpeedyXfer (1, 0x1D, TRUE, (UINT8)(B3Ctrl | 0xC0));
      Changed = TRUE;
    }
  }

  if (Changed) {
    gBS->Stall (1000);
    DEBUG ((DEBUG_INFO, "ACPI-SMP PMIC B2=%02X/%02X B3=%02X/%02X\n",
            SpeedyXfer (1, 0x1B, FALSE, 0),
            SpeedyXfer (1, 0x1C, FALSE, 0),
            SpeedyXfer (1, 0x1D, FALSE, 0),
            SpeedyXfer (1, 0x1E, FALSE, 0)));
  }
}

STATIC VOID
EnsureMongoosePllLocked (VOID)
{
  UINT32   PrePll0 = MmioRead32 (EXYNOS_CMU_CPUCL0_BASE + 0x120);
  UINT32   PrePll1 = MmioRead32 (EXYNOS_CMU_CPUCL1_BASE + 0x120);
  UINT32   PreDiv0 = MmioRead32 (EXYNOS_CMU_CPUCL0_BASE + 0x1810);
  UINT32   PreDiv1 = MmioRead32 (EXYNOS_CMU_CPUCL1_BASE + 0x1818);
  BOOLEAN  Ok1;
  BOOLEAN  Ok0;

  Ok1 = ConfigureClusterPll (
          EXYNOS_CMU_CPUCL1_BASE,
          EXYNOS_CPUCL1_PLL_M,
          EXYNOS_CPUCL1_PLL_P,
          EXYNOS_CPUCL1_PLL_S,
          FALSE
          );
  Ok0 = ConfigureClusterPll (
          EXYNOS_CMU_CPUCL0_BASE,
          EXYNOS_CPUCL0_PLL_M,
          EXYNOS_CPUCL0_PLL_P,
          EXYNOS_CPUCL0_PLL_S,
          TRUE
          );

  if (!mCpuClocksLogged) {
    mCpuClocksLogged = TRUE;
    DEBUG ((DEBUG_INFO,
            "ACPI-SMP CLK cl0=%d(%08X->%08X mux=%08X pclk=%08X->%08X) "
            "cl1=%d(%08X->%08X mux=%08X pclk=%08X->%08X) sh0=%08X mif=%08X "
            "sw=%08X/%08X\n",
            Ok0 ? 1 : 0,
            PrePll0,
            MmioRead32 (EXYNOS_CMU_CPUCL0_BASE + 0x120),
            MmioRead32 (EXYNOS_CMU_CPUCL0_BASE + 0x1000),
            PreDiv0,
            MmioRead32 (EXYNOS_CMU_CPUCL0_BASE + 0x1810),
            Ok1 ? 1 : 0,
            PrePll1,
            MmioRead32 (EXYNOS_CMU_CPUCL1_BASE + 0x120),
            MmioRead32 (EXYNOS_CMU_CPUCL1_BASE + 0x1000),
            PreDiv1,
            MmioRead32 (EXYNOS_CMU_CPUCL1_BASE + 0x1818),
            MmioRead32 (EXYNOS_CMU_SHARED0_CON0),
            MmioRead32 (EXYNOS_CMU_MIF0_CON0),
            MmioRead32 (EXYNOS_CMU_TOP_CL0_SW_GATE),
            MmioRead32 (EXYNOS_CMU_TOP_CL1_SW_GATE)));
  }
}

STATIC BOOLEAN
EnableMongooseCluster (VOID)
{
  DEBUG ((DEBUG_INFO, "ACPI-SMP CL0 cpu=%08X/%08X/%08X/%08X non=%08X/%08X/%08X/%08X l2=%08X/%08X/%08X\n",
          MmioRead32 (EXYNOS8895_PMU_BASE + 0x2000), MmioRead32 (EXYNOS8895_PMU_BASE + 0x2004),
          MmioRead32 (EXYNOS8895_PMU_BASE + 0x2008), MmioRead32 (EXYNOS8895_PMU_BASE + 0x200C),
          MmioRead32 (EXYNOS8895_PMU_BASE + 0x2400), MmioRead32 (EXYNOS8895_PMU_BASE + 0x2404),
          MmioRead32 (EXYNOS8895_PMU_BASE + 0x2408), MmioRead32 (EXYNOS8895_PMU_BASE + 0x240C),
          MmioRead32 (EXYNOS8895_PMU_BASE + 0x2600), MmioRead32 (EXYNOS8895_PMU_BASE + 0x2604),
          MmioRead32 (EXYNOS8895_PMU_BASE + 0x2608)));
  DEBUG ((DEBUG_INFO, "ACPI-SMP CL1 cpu=%08X/%08X/%08X non=%08X/%08X l2=%08X/%08X seq=%08X/%08X/%08X/%08X\n",
          MmioRead32 (EXYNOS8895_PMU_BASE + 0x2200), MmioRead32 (EXYNOS8895_PMU_BASE + 0x2204),
          MmioRead32 (EXYNOS8895_PMU_BASE + 0x2208),
          MmioRead32 (EXYNOS8895_PMU_BASE + 0x2424), MmioRead32 (EXYNOS8895_PMU_BASE + 0x2428),
          MmioRead32 (EXYNOS8895_PMU_BASE + 0x2624), MmioRead32 (EXYNOS8895_PMU_BASE + 0x2628),
          MmioRead32 (EXYNOS8895_PMU_BASE + 0x2484), MmioRead32 (EXYNOS8895_PMU_BASE + 0x2488),
          MmioRead32 (EXYNOS8895_PMU_BASE + 0x24A4), MmioRead32 (EXYNOS8895_PMU_BASE + 0x24A8)));
  DEBUG ((DEBUG_INFO, "ACPI-SMP SYS cl0=%08X/%08X/%08X/%08X/%08X/%08X cl1=%08X/%08X/%08X/%08X\n",
          MmioRead32 (EXYNOS8895_PMU_BASE + 0x1080), MmioRead32 (EXYNOS8895_PMU_BASE + 0x10C0),
          MmioRead32 (EXYNOS8895_PMU_BASE + 0x1438), MmioRead32 (EXYNOS8895_PMU_BASE + 0x1384),
          MmioRead32 (EXYNOS8895_PMU_BASE + 0x13F8), MmioRead32 (EXYNOS8895_PMU_BASE + 0x14B8),
          MmioRead32 (EXYNOS8895_PMU_BASE + 0x1084), MmioRead32 (EXYNOS8895_PMU_BASE + 0x10C4),
          MmioRead32 (EXYNOS8895_PMU_BASE + 0x143C), MmioRead32 (EXYNOS8895_PMU_BASE + 0x13FC)));

  EnsureMongoosePowerRail ();

  MmioOr32 (EXYNOS8895_PMU_BASE + EXYNOS_PMU_QCH_CFG, BIT0);
  if (!WaitPmuMask (EXYNOS8895_PMU_BASE + EXYNOS_PMU_QCH_STAT, BIT0, BIT0)) {
    DEBUG ((DEBUG_ERROR, "ACPI-SMP MNGS QCH timeout\n"));
    return FALSE;
  }

  MmioOr32 (EXYNOS8895_PMU_BASE + EXYNOS_PMU_CLKSTOP_CFG, BIT0);
  if (!WaitPmuMask (EXYNOS8895_PMU_BASE + EXYNOS_PMU_CLKSTOP_STAT, BIT0, BIT0)) {
    DEBUG ((DEBUG_ERROR, "ACPI-SMP MNGS CLKSTOP timeout\n"));
    return FALSE;
  }

  MmioOr32 (EXYNOS_DD_BASE + 0x1000, BIT0); // DD4: cluster0
  MmioAnd32 (EXYNOS8895_PMU_BASE + EXYNOS_PMU_SEQ_OPT, ~BIT0);

  if ((MmioRead32 (EXYNOS8895_PMU_BASE + 0x2404) & 0xFU) != 0xFU) {
    MmioOr32 (EXYNOS8895_PMU_BASE + 0x2400, 0xFU);
    WaitPmuMask (EXYNOS8895_PMU_BASE + 0x2404, 0xFU, 0xFU);
  }
  if ((MmioRead32 (EXYNOS8895_PMU_BASE + 0x2604) & 0x7U) != 0x7U) {
    MmioOr32 (EXYNOS8895_PMU_BASE + 0x2600, 0x7U);
    WaitPmuMask (EXYNOS8895_PMU_BASE + 0x2604, 0x7U, 0x7U);
  }

  EnsureMongoosePllLocked ();

  DEBUG ((DEBUG_INFO, "ACPI-SMP MNGS post qch=%08X clk=%08X dd4=%08X noncpu=%08X l2=%08X seq=%08X/%08X\n",
          MmioRead32 (EXYNOS8895_PMU_BASE + EXYNOS_PMU_QCH_STAT),
          MmioRead32 (EXYNOS8895_PMU_BASE + EXYNOS_PMU_CLKSTOP_STAT),
          MmioRead32 (EXYNOS_DD_BASE + 0x1000),
          MmioRead32 (EXYNOS8895_PMU_BASE + 0x2404),
          MmioRead32 (EXYNOS8895_PMU_BASE + 0x2604),
          MmioRead32 (EXYNOS8895_PMU_BASE + 0x2484),
          MmioRead32 (EXYNOS8895_PMU_BASE + EXYNOS_PMU_SEQ_OPT)));
  return TRUE;
}

STATIC INT32
CallPsciCpuOn (
  IN UINT64  Mpidr,
  IN UINT64  EntryPa,
  IN UINT64  ContextId
  )
{
  ARM_SMC_ARGS  Args;

  ZeroMem (&Args, sizeof (Args));
  Args.Arg0 = EXYNOS_PSCI_CPU_ON;
  Args.Arg1 = Mpidr;
  Args.Arg2 = EntryPa;
  Args.Arg3 = ContextId;
  ArmDataSynchronizationBarrier ();
  ArmCallSmc (&Args);
  return (INT32)(INTN)Args.Arg0;
}

STATIC BOOLEAN
GicMaskToIndex (
  IN  UINT32  Mask,
  OUT UINT32  *Number
  )
{
  UINT32  Bit = 0;

  Mask &= 0xFF;
  if (Mask == 0 || (Mask & (Mask - 1)) != 0) {
    return FALSE;
  }
  while ((Mask >> Bit) != 1) {
    Bit++;
  }
  *Number = Bit;
  return TRUE;
}

STATIC VOID
ParkSecondaryCpus (VOID)
{
  EFI_STATUS                Status;
  EFI_PHYSICAL_ADDRESS      ParkAddr;
  UINTN                     CodeSize;
  EXYNOS_PARK_SHARED_DATA  *Data;
  BOOLEAN                   MngsClusterReady = FALSE;
  UINTN                     Cpu;
  UINT32                    AliveCount = 1; // BSP is already online

  CodeSize = (UINTN)(Exynos8895ParkCodeEnd - Exynos8895ParkCodeStart);
  if (CodeSize == 0 || CodeSize > 0x800) {
    DEBUG ((DEBUG_ERROR, "ACPI-SMP invalid ParkCode size %u\n", (UINT32)CodeSize));
    return;
  }

  ParkAddr = 0x000000008F000000ULL;
  Status = gDS->AddMemorySpace (
                  EfiGcdMemoryTypeSystemMemory,
                  ParkAddr,
                  SIZE_64KB,
                  EFI_MEMORY_WB
                  );
  if (!EFI_ERROR (Status)) {
    gDS->SetMemorySpaceAttributes (ParkAddr, SIZE_64KB, EFI_MEMORY_WB);
  }
  Status = gBS->AllocatePages (
                  AllocateAddress,
                  EfiReservedMemoryType,
                  EFI_SIZE_TO_PAGES (SIZE_64KB),
                  &ParkAddr
                  );
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "ACPI-SMP AllocateAddress 8F000000 failed: %r\n", Status));
    ParkAddr = EXYNOS_PARK_MAX_ADDR;
    Status = gBS->AllocatePages (
                    AllocateMaxAddress,
                    EfiReservedMemoryType,
                    1,
                    &ParkAddr
                    );
  }
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "ACPI-SMP AllocatePages ParkPage failed: %r\n", Status));
    return;
  }

  ZeroMem ((VOID *)(UINTN)ParkAddr, EFI_PAGE_SIZE);
  CopyMem ((VOID *)(UINTN)ParkAddr, Exynos8895ParkCodeStart, CodeSize);
  Data = (EXYNOS_PARK_SHARED_DATA *)(UINTN)(ParkAddr + 0x800);
  for (Cpu = 0; Cpu < EXYNOS_NUM_CORES; Cpu++) {
    Data->MailboxAddr[Cpu] = mMailboxBase + Cpu * EFI_PAGE_SIZE;
  }
  WriteBackInvalidateDataCacheRange ((VOID *)(UINTN)ParkAddr, EFI_PAGE_SIZE);
  InvalidateInstructionCacheRange ((VOID *)(UINTN)ParkAddr, CodeSize);
  ArmDataSynchronizationBarrier ();
  mParkPage = ParkAddr;

  DEBUG ((DEBUG_INFO, "ACPI-SMP GIC pre gicd=%08X igrp=%08X gicc=%08X\n",
          MmioRead32 (EXYNOS8895_GICD_BASE + 0x000),
          MmioRead32 (EXYNOS8895_GICD_BASE + 0x080),
          MmioRead32 (EXYNOS8895_GICC_BASE + 0x000)));
  MmioOr32 (EXYNOS8895_GICD_BASE + 0x080, BIT30 | BIT1);
  MmioOr32 (EXYNOS8895_GICD_BASE + 0x100, BIT30 | BIT1);
  MmioWrite32 (EXYNOS8895_GICC_BASE + 0x004, 0xFF);
  MmioWrite32 (EXYNOS8895_GICC_BASE + 0x008, 0);
  MmioOr32 (EXYNOS8895_GICC_BASE + 0x000, 1);
  MmioOr32 (EXYNOS8895_GICD_BASE + 0x000, 1);
  ArmDataSynchronizationBarrier ();
  ArmInstructionSynchronizationBarrier ();

  DEBUG ((DEBUG_INFO, "ACPI-SMP ParkPage=%lX CodeSize=%u Mbox=%lX\n",
          mParkPage, (UINT32)CodeSize, mMailboxBase));

  for (Cpu = 1; Cpu < EXYNOS_NUM_CORES; Cpu++) {
    UINT64   Mpidr = mCpuMpidrs[Cpu];
    BOOLEAN  IsMongoose = (((Mpidr >> 8) & 0xF) == 0);
    UINT32   PmuSlot = (UINT32)((((Mpidr >> 8) & 1) << 2) | (Mpidr & 3));
    UINTN    CfgReg = EXYNOS8895_PMU_BASE + 0x2000 + (UINTN)PmuSlot * 0x80;
    UINTN    StatReg = CfgReg + 4;
    UINTN    Try;
    INT32    Rc0, Rc1 = 0;
    UINT32   Alive = 0, GicNum = 0;

    if (IsMongoose) {
      if (!MngsClusterReady) {
        MngsClusterReady = EnableMongooseCluster ();
        if (!MngsClusterReady) {
          DEBUG ((DEBUG_ERROR, "ACPI-SMP skipping Mongoose CPU%u\n", (UINT32)Cpu));
          continue;
        }
      }
      MmioAnd32 (EXYNOS_DD_BASE + (UINTN)(Mpidr & 3) * 0x400, ~BIT0);
    }

    // Power off first so LOCAL_PWR_CFG always transitions 0 -> 0xF after first CPU_ON.
    MmioAnd32 (CfgReg, ~0xFU);
    for (Try = 0; Try < 10000 && (MmioRead32 (StatReg) & 0xFU) != 0; Try++) {
      gBS->Stall (10);
    }

    Rc0 = CallPsciCpuOn (Mpidr, mParkPage, Cpu);

    MmioOr32 (CfgReg, 0xFU);
    if (IsMongoose) {
      MmioOr32 (EXYNOS_DD_BASE + (UINTN)(Mpidr & 3) * 0x400, BIT0);
    }
    for (Try = 0; Try < 10000 && (MmioRead32 (StatReg) & 0xFU) != 0xFU; Try++) {
      gBS->Stall (10);
    }

    for (Try = 0; Try < 1000; Try++) {
      InvalidateDataCacheRange (Data, sizeof (*Data));
      if (Data->Alive[Cpu] != 0) {
        Alive = Data->Alive[Cpu];
        break;
      }
      gBS->Stall (100);
    }

    if (Alive == 0) {
      Rc1 = CallPsciCpuOn (Mpidr, mParkPage, Cpu);
      for (Try = 0; Try < 3000; Try++) {
        InvalidateDataCacheRange (Data, sizeof (*Data));
        if (Data->Alive[Cpu] != 0) {
          Alive = Data->Alive[Cpu];
          break;
        }
        gBS->Stall (100);
      }
      if (Alive == 0) {
        if (IsMongoose) {
          MmioAnd32 (EXYNOS_DD_BASE + (UINTN)(Mpidr & 3) * 0x400, ~BIT0);
        }
        MmioAnd32 (CfgReg, ~0xFU);
        for (Try = 0; Try < 10000 && (MmioRead32 (StatReg) & 0xFU) != 0; Try++) {
          gBS->Stall (10);
        }
        Rc1 = CallPsciCpuOn (Mpidr, mParkPage, Cpu);
        MmioOr32 (CfgReg, 0xFU);
        if (IsMongoose) {
          MmioOr32 (EXYNOS_DD_BASE + (UINTN)(Mpidr & 3) * 0x400, BIT0);
        }
        for (Try = 0; Try < 10000 && (MmioRead32 (StatReg) & 0xFU) != 0xFU; Try++) {
          gBS->Stall (10);
        }
        Rc1 = CallPsciCpuOn (Mpidr, mParkPage, Cpu);
        for (Try = 0; Try < 3000; Try++) {
          InvalidateDataCacheRange (Data, sizeof (*Data));
          if (Data->Alive[Cpu] != 0) {
            Alive = Data->Alive[Cpu];
            break;
          }
          gBS->Stall (100);
        }
        if (IsMongoose) {
          MmioOr32 (EXYNOS8895_PMU_BASE + 0x2400, 0xFU);
          WaitPmuMask (EXYNOS8895_PMU_BASE + 0x2404, 0xFU, 0xFU);
          MmioOr32 (EXYNOS8895_PMU_BASE + 0x2600, 0x7U);
          WaitPmuMask (EXYNOS8895_PMU_BASE + 0x2604, 0x7U, 0x7U);
          EnsureMongoosePllLocked ();
        }
        DEBUG ((DEBUG_INFO, "ACPI-SMP cpu=%u edge2 rc=%d ent=%u alive=%u cfg=%08X non=%08X/%08X l2=%08X/%08X rst=%08X dd=%08X\n",
                (UINT32)Cpu, Rc1, Data->Entered[Cpu], Alive,
                MmioRead32 (CfgReg),
                MmioRead32 (EXYNOS8895_PMU_BASE + 0x2400),
                MmioRead32 (EXYNOS8895_PMU_BASE + 0x2404),
                MmioRead32 (EXYNOS8895_PMU_BASE + 0x2600),
                MmioRead32 (EXYNOS8895_PMU_BASE + 0x2604),
                MmioRead32 (CfgReg + 0xC),
                IsMongoose ? MmioRead32 (EXYNOS_DD_BASE + (UINTN)(Mpidr & 3) * 0x400) : 0U));
      }
    }

    if (Alive != 0 && GicMaskToIndex (Data->GicMask[Cpu], &GicNum)) {
      mMadt.Gic[Cpu].CPUInterfaceNumber = GicNum;
      mMadt.Gic[Cpu].Flags = EFI_ACPI_6_5_GIC_ENABLED;
      AliveCount++;
    } else {
      mMadt.Gic[Cpu].Flags = 0;
    }

    DEBUG ((DEBUG_INFO,
            "ACPI-SMP cpu=%u mpidr=%lX slot=%u rc=%d/%d stat=%08X ent=%u alive=%u el=%u frq=%u gic=%02X(%u)\n",
            (UINT32)Cpu, Mpidr, PmuSlot, Rc0, Rc1, MmioRead32 (StatReg),
            Data->Entered[Cpu], Alive, Data->BootEl[Cpu], Data->CntFrq[Cpu], Data->GicMask[Cpu], GicNum));
  }

  DEBUG ((DEBUG_INFO, "ACPI-SMP total enabled CPUs: %u/%u\n", AliveCount, (UINT32)EXYNOS_NUM_CORES));

  // Re-verify PLL_CPUCL0 after Mongoose APs are online (NONCPU/L2 active).
  if (MngsClusterReady && (MmioRead32 (EXYNOS_CMU_CPUCL0_BASE + 0x120) & BIT29) == 0) {
    BOOLEAN  PostOk0 = ConfigureClusterPll (
                         EXYNOS_CMU_CPUCL0_BASE,
                         EXYNOS_CPUCL0_PLL_M,
                         EXYNOS_CPUCL0_PLL_P,
                         EXYNOS_CPUCL0_PLL_S,
                         TRUE
                         );
    DEBUG ((DEBUG_INFO, "ACPI-SMP CLK-POST cl0=%d con=%08X mux=%08X non=%08X\n",
            PostOk0 ? 1 : 0,
            MmioRead32 (EXYNOS_CMU_CPUCL0_BASE + 0x120),
            MmioRead32 (EXYNOS_CMU_CPUCL0_BASE + 0x1000),
            MmioRead32 (EXYNOS8895_PMU_BASE + 0x2404)));
  }

  // Record BSP (CPU0) ID registers for direct A53 vs Mongoose M2 comparison.
  {
    UINT64  V;
    __asm__ volatile ("mrs %0, midr_el1" : "=r"(V)); Data->SysRegs[0][0] = V;
    __asm__ volatile ("mrs %0, ctr_el0" : "=r"(V)); Data->SysRegs[0][1] = V;
    __asm__ volatile ("mrs %0, id_aa64pfr0_el1" : "=r"(V)); Data->SysRegs[0][2] = V;
    __asm__ volatile ("mrs %0, id_aa64isar0_el1" : "=r"(V)); Data->SysRegs[0][3] = V;
    __asm__ volatile ("mrs %0, id_aa64isar1_el1" : "=r"(V)); Data->SysRegs[0][4] = V;
    __asm__ volatile ("mrs %0, id_aa64mmfr0_el1" : "=r"(V)); Data->SysRegs[0][5] = V;
    __asm__ volatile ("mrs %0, id_aa64mmfr1_el1" : "=r"(V)); Data->SysRegs[0][6] = V;
    __asm__ volatile ("mrs %0, id_aa64dfr0_el1" : "=r"(V)); Data->SysRegs[0][7] = V;
  }
  for (Cpu = 0; Cpu < EXYNOS_NUM_CORES; Cpu++) {
    DEBUG ((DEBUG_INFO,
            "ACPI-ID[%u] midr=%08X ctr=%08X pfr0=%lX isar0=%lX isar1=%lX mmfr0=%lX mmfr1=%lX dfr0=%lX\n",
            (UINT32)Cpu,
            (UINT32)Data->SysRegs[Cpu][0], (UINT32)Data->SysRegs[Cpu][1],
            Data->SysRegs[Cpu][2], Data->SysRegs[Cpu][3], Data->SysRegs[Cpu][4],
            Data->SysRegs[Cpu][5], Data->SysRegs[Cpu][6], Data->SysRegs[Cpu][7]));
  }
}

/** GICv2 CPU interface IDs are target-bit indices, not ACPI UIDs or Aff0.
    Read only banked SGI/PPI ITARGETSRs, as Linux gic_get_cpumask does.
    HalpGicInitializeLocalUnit matches this index against GICC.CPUInterfaceNumber.
**/
STATIC EFI_STATUS
PrepareBootGicIdentity (VOID)
{
  UINT32 Offset, Value, Mask = 0, Number = 0;
  for (Offset = 0; Offset < 32; Offset += 4) {
    Value = MmioRead32 (EXYNOS8895_GICD_BASE + 0x800 + Offset);
    Value |= Value >> 16;
    Value |= Value >> 8;
    Mask = Value & 0xFF;
    if (Mask != 0) { break; }
  }
  if (!GicMaskToIndex (Mask, &Number)) {
    DEBUG ((DEBUG_ERROR, "ACPI-GIC invalid BSP target mask=%02X\n", Mask));
    return EFI_DEVICE_ERROR;
  }
  mMadt.Gic[0].CPUInterfaceNumber = Number;
  mMadt.Gic[0].Flags = EFI_ACPI_6_5_GIC_ENABLED;
  DEBUG ((DEBUG_INFO, "ACPI-GIC BSP target=%02X interface=%u UID=%u MPIDR=%lX\n",
          Mask, Number, mMadt.Gic[0].AcpiProcessorUid, mMadt.Gic[0].MPIDR));
  return EFI_SUCCESS;
}


/**
  Install one table and say so.

  @param[in] AcpiTable  The table protocol.
  @param[in] Table      The table itself.
  @param[in] Size       Its length.
  @param[in] Name       What to call it in the log.
**/
STATIC
EFI_STATUS
Install (
  IN EFI_ACPI_TABLE_PROTOCOL  *AcpiTable,
  IN VOID                     *Table,
  IN UINTN                    Size,
  IN CONST CHAR8              *Name,
  OUT UINTN                   *Key
  )
{
  EFI_STATUS  Status;

  Status = AcpiTable->InstallAcpiTable (AcpiTable, Table, Size, Key);

  DEBUG ((
    EFI_ERROR (Status) ? DEBUG_ERROR : DEBUG_INFO,
    "%a: %a %r\n",
    __func__,
    Name,
    Status
    ));
  return Status;
}

/**
  Driver entry point.

  @param[in] ImageHandle  Image handle of this driver.
  @param[in] SystemTable  Pointer to the system table.

  @retval EFI_SUCCESS  The tables are installed.
**/
EFI_STATUS
EFIAPI
AcpiPlatformDxeInitialize (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS               Status;
  EFI_STATUS               RollbackStatus;
  EFI_ACPI_TABLE_PROTOCOL  *AcpiTable;
  UINTN                    Keys[4];
  UINTN                    Installed;
  UINTN                    Index;
  UINT8                    DsdtBuf[sizeof (mDsdt)];
  struct {
    CONST VOID   *Table;
    UINTN        Size;
    CONST CHAR8  *Name;
  } Tables[] = {
    { DsdtBuf, sizeof (DsdtBuf), "DSDT" },
    { &mFadt, sizeof (mFadt), "FADT" },
    { &mMadt, sizeof (mMadt), "MADT" },
    { &mGtdt, sizeof (mGtdt), "GTDT" }
  };

  CopyMem (DsdtBuf, mDsdt, sizeof (mDsdt));

  Status = gBS->LocateProtocol (&gEfiAcpiTableProtocolGuid, NULL, (VOID **)&AcpiTable);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "%a: no ACPI table service: %r\n", __func__, Status));
    return Status;
  }

  Status = PrepareBootGicIdentity ();
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Status = PrepareMailboxes ();
  if (EFI_ERROR (Status)) {
    return Status;
  }

  ParkSecondaryCpus ();
  EnsureMongoosePllLocked ();

  if (EnsureG3dPowerAndAcpm ()) {
    PatchDsdtEnableGpu (DsdtBuf, sizeof (DsdtBuf));
  }

  //
  // The DSDT goes first so that AcpiTableDxe has it to point the FADT at; it
  // fills in both the 32-bit and the 64-bit pointer itself.
  //
  Installed = 0;
  for (Index = 0; Index < ARRAY_SIZE (Tables); Index++) {
    Status = Install (AcpiTable, (VOID *)Tables[Index].Table,
                      Tables[Index].Size, Tables[Index].Name, &Keys[Installed]);
    if (EFI_ERROR (Status)) {
      break;
    }

    Installed++;
  }

  if (!EFI_ERROR (Status)) {
    Status = ValidatePublishedAcpi (DsdtBuf);
    DEBUG ((EFI_ERROR (Status) ? DEBUG_ERROR : DEBUG_INFO,
            "%a: published ACPI chain: %r\n", __func__, Status));
  }

  if (EFI_ERROR (Status)) {
    while (Installed > 0) {
      Installed--;
      RollbackStatus = AcpiTable->UninstallAcpiTable (AcpiTable, Keys[Installed]);
      DEBUG ((DEBUG_ERROR, "%a: rollback table %u: %r\n", __func__,
              (UINT32)Installed, RollbackStatus));
    }
    // Keep mMailboxBase / mParkPage reserved forever once APs are parked in WFI.
  }

  return Status;
}
