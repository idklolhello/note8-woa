/** @file
  Validate the published ACPI 2.0 chain before handing it to an OS loader.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

STATIC
BOOLEAN
AcpiChecksumValid (
  IN CONST VOID  *Buffer,
  IN UINTN       Length
  )
{
  CONST UINT8  *Bytes;
  UINT8        Sum;
  UINTN        Index;

  Bytes = Buffer;
  Sum   = 0;
  for (Index = 0; Index < Length; Index++) {
    Sum = (UINT8)(Sum + Bytes[Index]);
  }

  return (BOOLEAN)(Sum == 0);
}

STATIC
BOOLEAN
AcpiHeaderValid (
  IN CONST EFI_ACPI_DESCRIPTION_HEADER  *Header
  )
{
  // These are firmware-owned pointers. Bound the length before checksumming;
  // this is a consistency check, not a validator of untrusted physical memory.
  return (BOOLEAN)((Header != NULL) &&
                   (Header->Length >= sizeof (*Header)) &&
                   (Header->Length <= SIZE_64KB) &&
                   AcpiChecksumValid (Header, Header->Length));
}

STATIC
EFI_STATUS
ValidatePublishedAcpi (
  IN CONST VOID  *ExpectedDsdt
  )
{
  CONST EFI_ACPI_6_5_ROOT_SYSTEM_DESCRIPTION_POINTER  *Rsdp;
  CONST EFI_ACPI_DESCRIPTION_HEADER                 *Xsdt;
  CONST EFI_ACPI_DESCRIPTION_HEADER                 *Header;
  CONST EFI_ACPI_6_5_FIXED_ACPI_DESCRIPTION_TABLE     *Fadt;
  CONST EFI_ACPI_DESCRIPTION_HEADER                 *Dsdt;
  UINT64                                           Address;
  UINTN                                            Index;
  UINTN                                            Count;
  UINT32                                           Found;
  UINT32                                           Bit;

  Rsdp = NULL;
  for (Index = 0; Index < gST->NumberOfTableEntries; Index++) {
    if (CompareGuid (&gST->ConfigurationTable[Index].VendorGuid, &gEfiAcpi20TableGuid)) {
      Rsdp = gST->ConfigurationTable[Index].VendorTable;
      break;
    }
  }

  if (Rsdp == NULL) {
    return EFI_NOT_FOUND;
  }

  if ((Rsdp->Signature != EFI_ACPI_6_5_ROOT_SYSTEM_DESCRIPTION_POINTER_SIGNATURE) ||
      (Rsdp->Revision < 2) || (Rsdp->Length != sizeof (*Rsdp)) ||
      !AcpiChecksumValid (Rsdp, 20) || !AcpiChecksumValid (Rsdp, Rsdp->Length) ||
      (Rsdp->XsdtAddress == 0)) {
    return EFI_COMPROMISED_DATA;
  }

  Xsdt = (CONST VOID *)(UINTN)Rsdp->XsdtAddress;
  if (!AcpiHeaderValid (Xsdt) ||
      (Xsdt->Signature != EFI_ACPI_6_5_EXTENDED_SYSTEM_DESCRIPTION_TABLE_SIGNATURE) ||
      (((Xsdt->Length - sizeof (*Xsdt)) % sizeof (Address)) != 0)) {
    return EFI_COMPROMISED_DATA;
  }

  Found = 0;
  Count = (Xsdt->Length - sizeof (*Xsdt)) / sizeof (Address);
  for (Index = 0; Index < Count; Index++) {
    // XSDT entries begin at offset 36 and are not naturally aligned.
    CopyMem (&Address, (CONST UINT8 *)Xsdt + sizeof (*Xsdt) + Index * sizeof (Address), sizeof (Address));
    Header = (CONST VOID *)(UINTN)Address;
    if (!AcpiHeaderValid (Header)) {
      return EFI_COMPROMISED_DATA;
    }

    DEBUG ((DEBUG_INFO, "ACPI: signature %08x at %p, length %u, checksum OK\n",
            Header->Signature, Header, Header->Length));
    Bit = 0;
    switch (Header->Signature) {
      case EFI_ACPI_6_5_FIXED_ACPI_DESCRIPTION_TABLE_SIGNATURE:
        Bit = BIT0;
        if (Header->Length < sizeof (*Fadt)) {
          return EFI_COMPROMISED_DATA;
        }

        Fadt = (CONST VOID *)Header;
        Dsdt = (CONST VOID *)(UINTN)Fadt->XDsdt;
        if (!AcpiHeaderValid (Dsdt) ||
            (Dsdt->Signature != EFI_ACPI_6_5_DIFFERENTIATED_SYSTEM_DESCRIPTION_TABLE_SIGNATURE) ||
            (Dsdt->Length != sizeof (mDsdt)) ||
            (CompareMem (Dsdt, ExpectedDsdt, sizeof (mDsdt)) != 0)) {
          return EFI_COMPROMISED_DATA;
        }

        DEBUG ((DEBUG_INFO, "ACPI: DSDT at %p, length %u, checksum OK\n", Dsdt, Dsdt->Length));
        break;
      case EFI_ACPI_6_5_MULTIPLE_APIC_DESCRIPTION_TABLE_SIGNATURE:
        Bit = BIT1;
        if (Header->Length != sizeof (mMadt)) {
          return EFI_COMPROMISED_DATA;
        }

        break;
      case EFI_ACPI_6_5_GENERIC_TIMER_DESCRIPTION_TABLE_SIGNATURE:
        Bit = BIT2;
        if (Header->Length != sizeof (mGtdt)) {
          return EFI_COMPROMISED_DATA;
        }

        break;
    }

    if ((Found & Bit) != 0) {
      return EFI_COMPROMISED_DATA;
    }

    Found |= Bit;
  }

  return (Found == (BIT0 | BIT1 | BIT2)) ? EFI_SUCCESS : EFI_NOT_FOUND;
}
