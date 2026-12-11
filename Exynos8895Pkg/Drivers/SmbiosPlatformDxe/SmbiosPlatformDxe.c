/** @file
  Basic SMBIOS inventory for dreamlte. Unknown serials, UUIDs, clock rates and
  memory vendor details are deliberately left unspecified. The eight-core SoC
  currently exposes one enabled core through this firmware's single-core ACPI.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#include <Uefi.h>
#include <IndustryStandard/SmBios.h>
#include <Protocol/Smbios.h>
#include <Library/ArmLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootServicesTableLib.h>

#include <PlatformConfig.h>

//
// DRAM as described by the device tree and confirmed against the device's own
// /proc/iomem: three non-contiguous banks, the third above the 4 GiB boundary.
// Bank 2 is the only size that differs between dreamlte and greatlte.
//
typedef struct {
  UINT64  Base;
  UINT64  Size;
} MEMORY_BANK;

STATIC CONST MEMORY_BANK  mBanks[] = {
  { EXYNOS8895_DRAM_BANK0_BASE, EXYNOS8895_DRAM_BANK0_SIZE },
  { EXYNOS8895_DRAM_BANK1_BASE, EXYNOS8895_DRAM_BANK1_SIZE },
  { EXYNOS8895_DRAM_BANK2_BASE, EXYNOS8895_DRAM_BANK2_SIZE },
};

STATIC EFI_STATUS
AddRecord (EFI_SMBIOS_PROTOCOL *Smbios, SMBIOS_STRUCTURE *Header, UINT8 Type,
           UINT8 Length, CONST CHAR8 *Strings, UINTN StringSize,
           EFI_SMBIOS_HANDLE *Handle)
{
  EFI_STATUS Status;
  SMBIOS_STRUCTURE *Record;
  if (Length < sizeof (*Header) || StringSize < 2 ||
      Strings[StringSize - 1] != 0 || Strings[StringSize - 2] != 0) {
    return EFI_INVALID_PARAMETER;
  }
  Record = AllocateZeroPool (Length + StringSize);
  if (Record == NULL) { return EFI_OUT_OF_RESOURCES; }
  Header->Type = Type;
  Header->Length = Length;
  Header->Handle = SMBIOS_HANDLE_PI_RESERVED;
  CopyMem (Record, Header, Length);
  CopyMem ((UINT8 *)Record + Length, Strings, StringSize);
  *Handle = SMBIOS_HANDLE_PI_RESERVED;
  Status = Smbios->Add (Smbios, NULL, Handle, (EFI_SMBIOS_TABLE_HEADER *)Record);
  FreePool (Record); // SmbiosDxe owns its own copy after Add returns.
  return Status;
}

EFI_STATUS EFIAPI
SmbiosPlatformInitialize (EFI_HANDLE ImageHandle, EFI_SYSTEM_TABLE *SystemTable)
{
  EFI_SMBIOS_PROTOCOL *Smbios;
  EFI_SMBIOS_HANDLE Handles[16]; // 6 fixed records + 3 Type 17 + 3 Type 19 + boot
  EFI_STATUS Status;
  UINTN Count;
  UINTN Index;
  UINT32 Midr;
  SMBIOS_TABLE_TYPE0 Bios = {0};
  SMBIOS_TABLE_TYPE1 System = {0};
  SMBIOS_TABLE_TYPE3 Chassis = {0};
  SMBIOS_TABLE_TYPE2 Board = {0};
  SMBIOS_TABLE_TYPE4 Cpu = {0};
  SMBIOS_TABLE_TYPE16 Array = {0};
  SMBIOS_TABLE_TYPE32 Boot = {0};

  Status = gBS->LocateProtocol (&gEfiSmbiosProtocolGuid, NULL, (VOID **)&Smbios);
  if (EFI_ERROR (Status)) { return Status; }
  Count = 0;
#define ADD(Table, Type, Length, Strings) \
  do { \
    Status = AddRecord (Smbios, &(Table).Hdr, Type, Length, Strings, sizeof (Strings), &Handles[Count]); \
    if (EFI_ERROR (Status)) { goto Rollback; } \
    Count++; \
  } while (0)

  Bios.Vendor = 1;
  Bios.BiosVersion = 2;
  Bios.BiosReleaseDate = 3;
  Bios.BiosSize = 127; // 8 MiB firmware image, encoded in 64 KiB units minus one.
  Bios.BIOSCharacteristicsExtensionBytes[1] = BIT3; // UEFI supported.
  Bios.SystemBiosMinorRelease = 1;
  Bios.EmbeddedControllerFirmwareMajorRelease = 0xFF;
  Bios.EmbeddedControllerFirmwareMinorRelease = 0xFF;
  ADD (Bios, 0, OFFSET_OF (SMBIOS_TABLE_TYPE0, ExtendedBiosSize),
       "UEFI-8895\0" "0.1\0" "10/20/2026\0");

  System.Manufacturer = 1;
  System.ProductName = 2;
  System.Family = 3;
  System.WakeUpType = 2; // Unknown; no fabricated UUID/serial.
  ADD (System, 1, sizeof (System),
#if EXYNOS_PLATFORM_GREATLTE
       "Samsung\0" "Galaxy Note8 (greatlte)\0" "Galaxy Note\0");
#else
       "Samsung\0" "Galaxy S8 (dreamlte)\0" "Galaxy S\0");
#endif

  Chassis.Manufacturer = 1;
  Chassis.Type = 0x0B; // Hand held.
  Chassis.BootupState = 2;
  Chassis.PowerSupplyState = 2;
  Chassis.ThermalState = 2;
  Chassis.SecurityStatus = 2;
  // No contained elements; byte at offset21 is the zero SKU string index.
  ADD (Chassis, 3, 22, "Samsung\0");

  Board.Manufacturer = 1;
  Board.ProductName = 2;
  Board.FeatureFlag.Motherboard = 1;
  Board.ChassisHandle = Handles[2];
  Board.BoardType = 0x0A; // Motherboard, soldered components.
  ADD (Board, 2, OFFSET_OF (SMBIOS_TABLE_TYPE2, ContainedObjectHandles),
#if EXYNOS_PLATFORM_GREATLTE
       "Samsung\0" "greatlte\0");
#else
       "Samsung\0" "dreamlte\0");
#endif

  Cpu.Socket = 1;
  Cpu.ProcessorManufacturer = 2;
  Cpu.ProcessorVersion = 3;
  Cpu.ProcessorType = 3;
  Cpu.ProcessorFamily = 0xFE;
  Cpu.ProcessorFamily2 = ProcessorFamilyARMv8;
  Midr = ArmReadMidr ();
  CopyMem (&Cpu.ProcessorId, &Midr, sizeof (Midr));
  Cpu.Status = 0x41; // Populated, enabled.
  Cpu.ProcessorUpgrade = 6; // None, soldered SoC.
  Cpu.L1CacheHandle = Cpu.L2CacheHandle = Cpu.L3CacheHandle = 0xFFFF;
  Cpu.CoreCount = Cpu.CoreCount2 = 8;
  Cpu.EnabledCoreCount = Cpu.EnabledCoreCount2 = 8;
  Cpu.ThreadCount = Cpu.ThreadCount2 = 8;
  Cpu.ProcessorCharacteristics = BIT2 | BIT3; // 64-bit, multicore.
  ADD (Cpu, 4, OFFSET_OF (SMBIOS_TABLE_TYPE4, ThreadEnabled),
       "SoC\0" "Samsung\0" "Exynos 8895\0");

  Array.Location = 3; // System board.
  Array.Use = 3; // System memory.
  Array.MemoryErrorCorrection = 2; // Unknown.
  Array.MemoryErrorInformationHandle = 0xFFFE;
  Array.NumberOfMemoryDevices = ARRAY_SIZE (mBanks);
  for (Index = 0; Index < ARRAY_SIZE (mBanks); Index++) {
    Array.MaximumCapacity += (UINT32)(mBanks[Index].Size >> 10); // KiB
  }
  ADD (Array, 16, sizeof (Array), "\0");

  //
  // One Type 17 device per DRAM bank, plus a Type 19 range for each. The Type
  // 19 records are what UiApp sums to print "N MB RAM" on its front page -
  // without them that line reads "0 MB RAM" no matter what Type 17 says.
  //
  // Type 19 addresses are in KiB and fit in 32 bits here (the 64-bit extended
  // form only matters above 4 TiB), which also sidesteps UiApp's mixed-unit
  // handling of the extended fields.
  //
  for (Index = 0; Index < ARRAY_SIZE (mBanks); Index++) {
    SMBIOS_TABLE_TYPE17  Memory;
    SMBIOS_TABLE_TYPE19  Mapped;

    ZeroMem (&Memory, sizeof (Memory));
    Memory.MemoryArrayHandle = Handles[5];
    Memory.MemoryErrorInformationHandle = 0xFFFE;
    Memory.TotalWidth = Memory.DataWidth = 0xFFFF; // Not applicable: soldered.
    Memory.Size = (UINT16)(mBanks[Index].Size / SIZE_1MB);
    Memory.FormFactor = MemoryFormFactorDie;
    Memory.DeviceLocator = 1;
    Memory.BankLocator = 2;
    Memory.MemoryType = MemoryTypeLpddr4;
    Memory.MemoryTechnology = 3; // DRAM.
    Memory.MemoryOperatingModeCapability.Uint16 = BIT3; // Volatile memory.
    Memory.VolatileSize = mBanks[Index].Size;
    ADD (Memory, 17, OFFSET_OF (SMBIOS_TABLE_TYPE17, ExtendedSpeed),
         "Onboard RAM\0" "SoC\0");

    ZeroMem (&Mapped, sizeof (Mapped));
    Mapped.MemoryArrayHandle = Handles[5];
    Mapped.StartingAddress = (UINT32)(mBanks[Index].Base >> 10);
    Mapped.EndingAddress = (UINT32)(((mBanks[Index].Base + mBanks[Index].Size) >> 10) - 1);
    ADD (Mapped, 19, OFFSET_OF (SMBIOS_TABLE_TYPE19, ExtendedStartingAddress), "\0");
  }

  ADD (Boot, 32, sizeof (Boot), "\0");
  DEBUG ((DEBUG_INFO, "SMBIOS inventory: %u records, %lu MiB installed, 8 enabled cores\n",
          Count, (UINT64)Array.MaximumCapacity >> 10));
  return EFI_SUCCESS;

Rollback:
  // Do not leave partial inventory or stale cross-record references on error.
  while (Count != 0) {
    EFI_STATUS RemoveStatus;
    RemoveStatus = Smbios->Remove (Smbios, Handles[--Count]);
    if (EFI_ERROR (RemoveStatus)) {
      DEBUG ((DEBUG_ERROR, "SMBIOS rollback handle %x: %r\n", Handles[Count], RemoveStatus));
    }
  }
  return Status;
#undef ADD
}
