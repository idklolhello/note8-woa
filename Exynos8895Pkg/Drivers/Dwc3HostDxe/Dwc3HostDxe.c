/** @file
  The USB controller, taken over from sboot and turned into a host.

  sboot leaves the DWC3 register interface clocked, but the hardware probe
  shows both PHYTEST power-down bits set. Release PMU isolation, restore the
  Samsung Q-channel/USB2 power sequence, and select host mode before handing
  the controller to xHCI. Select the board reference source and UTMI free
  clock; PLL/analog tuning fields are still inherited from sboot; SuperSpeed orientation/calibration is not initialized.

  Above this driver everything is stock edk2: RegisterNonDiscoverableMmioDevice
  hands the window to NonDiscoverablePciDeviceDxe, which fabricates the PCI I/O
  that XhciDxe wants, and UsbBusDxe takes it from there.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <PiDxe.h>

#include <Library/DebugLib.h>
#include <Library/ExynosI2cLib.h>
#include <Library/IoLib.h>
#include <Library/NonDiscoverableDeviceRegistrationLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiDriverEntryPoint.h>
#include <Library/UefiLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PrintLib.h>

#include <Guid/FileInfo.h>
#include <Protocol/SimpleFileSystem.h>

#include <PlatformConfig.h>

//
// The controller's register window. The xHCI capability registers live at the
// bottom of it and the DWC3 global registers at 0xC100, so the whole 64 KB goes
// to the xHCI driver as one resource - which is what the kernel does too.
//
#define DWC3_WINDOW_SIZE  SIZE_64KB

//
// How long the PHYs are held in reset, in microseconds. The number comes from
// U-Boot's dwc3_core_soft_reset, and it is a fixed wait rather than a poll on
// purpose: there is no status bit that says the PHY has settled, and a poll
// with no bit to poll is just a way to hang the boot.
//
#define DWC3_PHY_RESET_DELAY  (100 * 1000)

/**
  Take the USB PHY out of isolation.

  The PMU holds the PHY isolated until something says otherwise, and the probe
  found USBDEV_PHY_CONTROL reading zero - so sboot either never released it or
  put it back before handing over. The register file answers either way, which
  is why the block looked alive; isolation is about the analog side.
**/
STATIC
VOID
ReleasePhyIsolation (
  VOID
  )
{
  UINT32  Control;

  Control = MmioRead32 (EXYNOS8895_PMU_BASE + EXYNOS_PMU_USBDEV_PHY_CONTROL);

  DEBUG ((
    DEBUG_INFO,
    "%a: PMU USBDEV_PHY_CONTROL was 0x%08X\n",
    __func__,
    Control
    ));

  if ((Control & EXYNOS_PMU_USBDRD_ENABLE) != 0) {
    return;
  }

  MmioOr32 (
    EXYNOS8895_PMU_BASE + EXYNOS_PMU_USBDEV_PHY_CONTROL,
    EXYNOS_PMU_USBDRD_ENABLE
    );

  //
  // Give the analog side a moment before anything leans on it.
  //
  gBS->Stall (1000);
}

/**
  Restore the primary USB2 PHY after sboot's power-down.

  Follow the Q-channel, clock/reset and HSP power sequence in Samsung's
  phy-samsung-usb3-cal.c for Exynos8895. Preserve the bootloader's reference
  PLL tuning; select the board reference source and UTMI free clock as the
  kernel does. Clear both primary power-down bits as CAL does for port zero.
  SuperSpeed orientation and analog tuning are not implemented.
**/
STATIC
VOID
PowerUpUsb2Phy (
  VOID
  )
{
  UINT32  Resume;
  UINT32  ClockReset;

  // exynos_usbdrd_change_refclk(), from the active board DT.
  MmioOr32 (EXYNOS8895_USBPHY_REFCLK_CTRL, USBPHY_REFCLK_INTERNAL_SELECT);

  Resume = MmioRead32 (EXYNOS8895_USBPHY_BASE + EXYNOS_USBCON_PHYRESUME);
  Resume |= PHYRESUME_DIS_ID0_QACT | PHYRESUME_DIS_VBUSVALID_QACT |
            PHYRESUME_DIS_BVALID_QACT | PHYRESUME_DIS_LINKGATE_QACT;
  Resume &= ~(UINT32)PHYRESUME_FORCE_QACT;
  gBS->Stall (500);
  MmioWrite32 (EXYNOS8895_USBPHY_BASE + EXYNOS_USBCON_PHYRESUME, Resume);
  gBS->Stall (500);
  Resume = MmioRead32 (EXYNOS8895_USBPHY_BASE + EXYNOS_USBCON_PHYRESUME);
  Resume |= PHYRESUME_FORCE_QACT;
  gBS->Stall (500);
  MmioWrite32 (EXYNOS8895_USBPHY_BASE + EXYNOS_USBCON_PHYRESUME, Resume);

  ClockReset = MmioRead32 (EXYNOS8895_USBPHY_BASE + EXYNOS_USBCON_PHYCLKRST);
  ClockReset &= ~(UINT32)(PHYCLKRST_EN_UTMISUSPEND | PHYCLKRST_COMMONONN |
                          PHYCLKRST_REFCLKSEL_MASK);
  ClockReset |= PHYCLKRST_REFCLKSEL_INTERNAL | PHYCLKRST_RETENABLEN |
                PHYCLKRST_PORTRESET;
  // Samsung CAL selects the free UTMI clock before releasing PORTRESET.
  MmioOr32 (EXYNOS8895_USBPHY_BASE + EXYNOS_USBCON_PHYPIPE,
            PHYPIPE_UTMI_FREE_CLOCK);
  MmioWrite32 (EXYNOS8895_USBPHY_BASE + EXYNOS_USBCON_PHYCLKRST, ClockReset);
  gBS->Stall (10);
  ClockReset &= ~(UINT32)PHYCLKRST_PORTRESET;
  MmioWrite32 (EXYNOS8895_USBPHY_BASE + EXYNOS_USBCON_PHYCLKRST, ClockReset);

  MmioAnd32 (EXYNOS8895_USBPHY_BASE + EXYNOS_USBCON_PHYTEST,
             ~(UINT32)(PHYTEST_POWERDOWN_HSP | PHYTEST_POWERDOWN_SSP));
  gBS->Stall (500);
  MmioAnd32 (EXYNOS8895_USBPHY_BASE + EXYNOS_USBCON_PHYUTMI,
             ~(UINT32)(PHYUTMI_FORCESLEEP | PHYUTMI_FORCESUSPEND));

  DEBUG ((DEBUG_INFO, "%a: PHYTEST %08X PHYCLKRST %08X PHYRESUME %08X\n",
          __func__,
          MmioRead32 (EXYNOS8895_USBPHY_BASE + EXYNOS_USBCON_PHYTEST),
          MmioRead32 (EXYNOS8895_USBPHY_BASE + EXYNOS_USBCON_PHYCLKRST),
          MmioRead32 (EXYNOS8895_USBPHY_BASE + EXYNOS_USBCON_PHYRESUME)));
}

/**
  Tell the PHY that its UTMI side is a host now.

  Configure the UTMI pull-downs and the valid signals for this board.
  The active DT specifies is_not_vbus_pad: the link-level BVALID/VBUSVALID
  signals must be forced as in Samsung CAL, even though host mode clears
  UTMI's external-valid override. Other PHY calibration/power settings are
  still inherited from sboot and are exposed by the read-only probe.
**/
STATIC
VOID
ConfigurePhyForHost (
  VOID
  )
{
  UINT32  Utmi;
  UINT32  Link;

  // Both the active DT's dwc3 and PHY nodes specify is_not_vbus_pad.
  // Samsung CAL keeps these link-level valid signals asserted in host mode;
  // clearing UTMI's external-valid override alone cannot replace this.
  Link = MmioRead32 (EXYNOS8895_USBPHY_BASE + EXYNOS_USBCON_LINKSYSTEM);
  Link &= ~(UINT32)LINKSYSTEM_FLADJ_MASK;
  Link |= LINKSYSTEM_FLADJ_HOST | LINKSYSTEM_XHCI_VERSION |
          LINKSYSTEM_FORCE_BVALID | LINKSYSTEM_FORCE_VBUSVALID;
  MmioWrite32 (EXYNOS8895_USBPHY_BASE + EXYNOS_USBCON_LINKSYSTEM, Link);

  // Samsung dwc3_phy_setup() explicitly clears both bits on this platform.
  // sboot leaves 0x40102540, with PHY suspend and sleep signaling enabled.
  // Program after core reset and before handing the controller to xHCI.
  MmioAnd32 (EXYNOS8895_DWC3_BASE + DWC3_GUSB2PHYCFG0,
             ~(UINT32)(DWC3_GUSB2PHYCFG_SUSPHY | DWC3_GUSB2PHYCFG_ENBLSLPM));

  Utmi = MmioRead32 (EXYNOS8895_USBPHY_BASE + EXYNOS_USBCON_PHYUTMI);

  DEBUG ((DEBUG_INFO, "%a: PHYUTMI was 0x%08X\n", __func__, Utmi));

  Utmi |= PHYUTMI_DPPULLDOWN | PHYUTMI_DMPULLDOWN;
  Utmi &= ~(UINT32)(PHYUTMI_VBUSVLDEXT | PHYUTMI_VBUSVLDEXTSEL);

  MmioWrite32 (EXYNOS8895_USBPHY_BASE + EXYNOS_USBCON_PHYUTMI, Utmi);

  DEBUG ((DEBUG_INFO, "%a: PHYUTMI now 0x%08X\n", __func__, Utmi));
}

/**
  Reset the core and both PHY interfaces.

  The order matters and is the one every DWC3 bring-up uses: core into reset
  first so it cannot see the PHYs move underneath it, then the PHYs reset and
  released, then the core released once they are stable.
**/
STATIC
VOID
Dwc3SoftReset (
  VOID
  )
{
  MmioOr32 (EXYNOS8895_DWC3_BASE + DWC3_GCTL, DWC3_GCTL_CORESOFTRESET);

  MmioOr32 (
    EXYNOS8895_DWC3_BASE + DWC3_GUSB3PIPECTL0,
    DWC3_GUSB3PIPECTL_PHYSOFTRST
    );
  MmioOr32 (
    EXYNOS8895_DWC3_BASE + DWC3_GUSB2PHYCFG0,
    DWC3_GUSB2PHYCFG_PHYSOFTRST
    );

  gBS->Stall (DWC3_PHY_RESET_DELAY);

  MmioAnd32 (
    EXYNOS8895_DWC3_BASE + DWC3_GUSB3PIPECTL0,
    (UINT32) ~DWC3_GUSB3PIPECTL_PHYSOFTRST
    );
  MmioAnd32 (
    EXYNOS8895_DWC3_BASE + DWC3_GUSB2PHYCFG0,
    (UINT32) ~DWC3_GUSB2PHYCFG_PHYSOFTRST
    );

  gBS->Stall (DWC3_PHY_RESET_DELAY);

  MmioAnd32 (EXYNOS8895_DWC3_BASE + DWC3_GCTL, (UINT32) ~DWC3_GCTL_CORESOFTRESET);
}

/**
  Ask the core to be a host, and find out whether it agreed.

  @retval TRUE   GSTS reports the core is running as a host.
  @retval FALSE  It is still in some other mode.
**/
STATIC
BOOLEAN
Dwc3SetHostMode (
  VOID
  )
{
  UINT32  Control;
  UINT32  Status;

  Control  = MmioRead32 (EXYNOS8895_DWC3_BASE + DWC3_GCTL);
  Control &= ~(UINT32)(DWC3_GCTL_PRTCAP_MASK << DWC3_GCTL_PRTCAP_SHIFT);
  Control |= DWC3_GCTL_PRTCAP_HOST << DWC3_GCTL_PRTCAP_SHIFT;
  MmioWrite32 (EXYNOS8895_DWC3_BASE + DWC3_GCTL, Control);

  //
  // The mode change is not instant - the core finishes what it was doing first
  // - but there is no completion bit, so this waits the way the kernel's
  // dwc3_set_mode does and then reads back.
  //
  gBS->Stall (25 * 1000);

  Status = MmioRead32 (EXYNOS8895_DWC3_BASE + DWC3_GSTS);

  DEBUG ((
    DEBUG_INFO,
    "%a: GCTL 0x%08X, GSTS 0x%08X\n",
    __func__,
    MmioRead32 (EXYNOS8895_DWC3_BASE + DWC3_GCTL),
    Status
    ));

  return (BOOLEAN)((Status & DWC3_GSTS_CURMOD_MASK) == DWC3_GSTS_CURMOD_HOST);
}

#include "UsbTypecPolicy.h"

STATIC
EFI_STATUS
ReadTypecState (
  OUT UINT8 *Function,
  OUT UINT8 *LowPower
  )
{
  EFI_STATUS Status;

  Status = ExynosI2cRead16Block (EXYNOS8895_HSI2C_30_BASE, S2MM005_I2C_ADDR_CCIC,
                               0x0020, Function, 4);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Status = ExynosI2cRead16Block (EXYNOS8895_HSI2C_30_BASE, S2MM005_I2C_ADDR_CCIC,
                               0x0060, LowPower, 4);
  if (!EFI_ERROR (Status)) {
    DEBUG ((DEBUG_INFO, "%a: PD=%02x FUNC=%02x %02x %02x %02x LP=%02x %02x %02x %02x\n",
            __func__, Function[0], Function[0], Function[1], Function[2], Function[3],
            LowPower[0], LowPower[1], LowPower[2], LowPower[3]));
  }

  return Status;
}

/** Request Source using Samsung's detach/source command sequence, then poll PD. */
STATIC
EFI_STATUS
RequestTypecSource (
  VOID
  )
{
  EFI_STATUS Status;
  EFI_STATUS RestoreStatus;
  UINT8 Function[4];
  UINT8 LowPower[4];
  UINT8 Dummy;
  UINTN Index;
  CONST UINT8 AutoLowPower[] = { 0x0F, 0x06 };
  CONST UINT8 Detach[] = { 0x03, 0x12 };
  CONST UINT8 Source[] = { 0x03, 0x13 };
  CONST UINT8 AlternateStart[] = { 0x03, 0x31 };
  CONST UINT8 PowerNegotiationStart[] = { 0x03, 0x42 };
  CONST UINT8 DualRole[] = { 0x02, 0x01, 0x00, 0x50, 0x03 };

  // The Samsung command path wakes the chip with five dummy version reads.
  for (Index = 0; Index < 5; Index++) {
    Status = ExynosI2cRead16 (EXYNOS8895_HSI2C_30_BASE, S2MM005_I2C_ADDR_CCIC,
                            0x0008, &Dummy);
    if (EFI_ERROR (Status)) {
      return Status;
    }
  }

  gBS->Stall (10);
  Status = ReadTypecState (Function, LowPower);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  if (((LowPower[0] & BIT3) != 0) || ((Function[3] & BIT5) != 0)) {
    return EFI_ACCESS_DENIED;
  }

  if (TypecSourceReady (Function, LowPower)) {
    return EFI_SUCCESS;
  }

  if ((LowPower[0] & BIT0) == 0) {
    Status = ExynosI2cWrite16Block (EXYNOS8895_HSI2C_30_BASE, S2MM005_I2C_ADDR_CCIC,
                                  0x0010, AutoLowPower, sizeof (AutoLowPower));
    if (EFI_ERROR (Status)) {
      return Status;
    }
  }

  Status = ExynosI2cWrite16Block (EXYNOS8895_HSI2C_30_BASE, S2MM005_I2C_ADDR_CCIC,
                                0x0010, Detach, sizeof (Detach));
  if (EFI_ERROR (Status)) {
    return Status;
  }

  gBS->Stall (1000000);
  Status = ExynosI2cWrite16Block (EXYNOS8895_HSI2C_30_BASE, S2MM005_I2C_ADDR_CCIC,
                                0x0010, Source, sizeof (Source));
  // TWRP's working trace advances from PD 14 to PD 3 only after these
  // set_enable_alternate_mode()/set_enable_powernego() commands. Role selection
  // alone leaves the controller waiting for the AP to start negotiation.
  if (!EFI_ERROR (Status)) {
    Status = ExynosI2cWrite16Block (EXYNOS8895_HSI2C_30_BASE, S2MM005_I2C_ADDR_CCIC,
                                  0x0010, AlternateStart, sizeof (AlternateStart));
  }
  if (!EFI_ERROR (Status)) {
    Status = ExynosI2cWrite16Block (EXYNOS8895_HSI2C_30_BASE, S2MM005_I2C_ADDR_CCIC,
                                  0x0010, PowerNegotiationStart, sizeof (PowerNegotiationStart));
  }
  if (!EFI_ERROR (Status)) {
    for (Index = 0; Index < 30; Index++) {
      gBS->Stall (100000);
      Status = ReadTypecState (Function, LowPower);
      if (EFI_ERROR (Status)) {
        break;
      }

      if (((LowPower[0] & BIT3) != 0) || ((Function[3] & BIT5) != 0)) {
        Status = EFI_ACCESS_DENIED;
        break;
      }

      if (TypecSourceReady (Function, LowPower)) {
        return EFI_SUCCESS;
      }
    }

    if (!EFI_ERROR (Status)) {
      Status = EFI_NOT_READY;
    }
  }

  // Restore normal dual-role policy if no source attach was established.
  RestoreStatus = ExynosI2cWrite16Block (
                    EXYNOS8895_HSI2C_30_BASE, S2MM005_I2C_ADDR_CCIC,
                    0x0010, DualRole, sizeof (DualRole));
  DEBUG ((DEBUG_WARN, "%a: source request %r, DRP restore %r\n", __func__, Status, RestoreStatus));
  return Status;
}

/** Update a field and verify that the chip accepted it. */
STATIC
EFI_STATUS
MuicUpdate (
  IN UINT8  Address,
  IN UINT8  Register,
  IN UINT8  Mask,
  IN UINT8  Value
  )
{
  EFI_STATUS  Status;
  UINT8       Before;
  UINT8       After;

  Status = ExynosI2cRead8 (EXYNOS8895_HSI2C_32_BASE, Address, Register, &Before);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Status = ExynosI2cWrite8 (
             EXYNOS8895_HSI2C_32_BASE, Address, Register,
             (UINT8)((Before & ~Mask) | (Value & Mask))
             );
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Status = ExynosI2cRead8 (EXYNOS8895_HSI2C_32_BASE, Address, Register, &After);
  if (!EFI_ERROR (Status) && ((After & Mask) != (Value & Mask))) {
    Status = EFI_DEVICE_ERROR;
  }

  DEBUG ((DEBUG_INFO, "%a: addr %02x reg %02x readback %r\n",
          __func__, Address, Register, Status));
  return Status;
}

/**
  Route USB to the AP and configure the MAX77865 charger at address 0x69.

  Register map and boost sequencing follow Samsung's max77865 charger and
  muic_regmap_max77865 drivers. SAFEOUT is not the VBUS boost control.
**/
STATIC
EFI_STATUS
ConfigureMuicAndPower (
  VOID
  )
{
  EFI_STATUS  Status;
  EFI_STATUS  RestoreStatus;
  UINT8       InputStatus;
  UINT8       OriginalMode;


  Status = ExynosI2cInit (EXYNOS8895_HSI2C_30_BASE);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Status = ExynosI2cInit (EXYNOS8895_HSI2C_32_BASE);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  // Check for externally supplied VBUS before asking the CCIC to change role.
  Status = ExynosI2cRead8 (EXYNOS8895_HSI2C_32_BASE, MAX77865_I2C_ADDR_CHG,
                         MAX77865_CHG_REG_INT_OK, &InputStatus);
  if (EFI_ERROR (Status)) {
    // No answer here does not prove the port is unpowered; carry on and let
    // the boost attempt below decide. A dead 5V rail is worse than a retry.
    DEBUG ((DEBUG_WARN, "%a: INT_OK read %r, assuming no external VBUS\n",
            __func__, Status));
    InputStatus = 0;
  }

  if ((InputStatus & MAX77865_CHG_CHGIN_OK) != 0) {
    return EFI_ACCESS_DENIED;
  }

  //
  // greatlte never reports a Source attach, and the boost below does not
  // depend on the CC chip agreeing. Returning here leaves VBUS dead, which is
  // exactly what an OTG keyboard on this board was hitting.
  //
  Status = RequestTypecSource ();
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_WARN, "%a: Type-C source request %r, continuing to the boost\n",
            __func__, Status));
  }

  // The working kernel disables charger detection before routing D+/D-.
  // MUIC failures are reported but not fatal: an unswitched D+/D- still beats
  // no 5V at all, and the charger is a separate chip on the other I2C bus.
  Status = MuicUpdate (MAX77865_I2C_ADDR_MUIC, MAX77865_MUIC_REG_CONTROL1_BC,
                      BIT0, 0);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_WARN, "%a: MUIC CONTROL1_BC %r\n", __func__, Status));
  }

  Status = MuicUpdate (MAX77865_I2C_ADDR_MUIC, MAX77865_MUIC_REG_CONTROL1,
                      0xFF, MAX77865_CONTROL1_SW_USB);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_WARN, "%a: MUIC CONTROL1 %r\n", __func__, Status));
  }

  Status = ExynosI2cRead8 (EXYNOS8895_HSI2C_32_BASE, MAX77865_I2C_ADDR_CHG,
                         MAX77865_CHG_REG_INT_OK, &InputStatus);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_WARN, "%a: INT_OK re-read %r\n", __func__, Status));
    InputStatus = 0;
  }

  // An externally powered port must not also be driven by our boost.
  if ((InputStatus & MAX77865_CHG_CHGIN_OK) != 0) {
    DEBUG ((DEBUG_WARN, "%a: external CHGIN present; leaving VBUS boost unchanged\n", __func__));
    return EFI_ACCESS_DENIED;
  }

  Status = ExynosI2cRead8 (EXYNOS8895_HSI2C_32_BASE, MAX77865_I2C_ADDR_CHG,
                         MAX77865_CHG_REG_CHG_CNFG_00, &OriginalMode);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Status = MuicUpdate (MAX77865_I2C_ADDR_CHG, MAX77865_CHG_REG_CHG_CNFG_06,
                      MAX77865_CHG_PROTECT_MASK, MAX77865_CHG_PROTECT_MASK);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  gBS->Stall (20000);
  Status = MuicUpdate (MAX77865_I2C_ADDR_CHG, MAX77865_CHG_REG_CHG_CNFG_11,
                      0xFF, MAX77865_CHG_VBYP_5V);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  // The working TWRP trace reaches mode 0x1E: BUCK + BOOST + OTG + WDTEN.
  // Keep BUCK as the kernel does, but clear WDTEN because firmware does not pet it.
  Status = MuicUpdate (MAX77865_I2C_ADDR_CHG, MAX77865_CHG_REG_CHG_CNFG_00,
                      MAX77865_CHG_MODE_MASK | BIT4, MAX77865_CHG_MODE_BOOST | MAX77865_CHG_MODE_BUCK);
  if (!EFI_ERROR (Status)) {
    gBS->Stall (100000);
    Status = MuicUpdate (MAX77865_I2C_ADDR_CHG, MAX77865_CHG_REG_CHG_CNFG_00,
                        MAX77865_CHG_MODE_MASK | BIT4, MAX77865_CHG_MODE_OTG_BOOST | MAX77865_CHG_MODE_BUCK);
  }

  if (EFI_ERROR (Status)) {
    RestoreStatus = MuicUpdate (
                      MAX77865_I2C_ADDR_CHG, MAX77865_CHG_REG_CHG_CNFG_00,
                      MAX77865_CHG_MODE_MASK | BIT4, OriginalMode
                      );
    DEBUG ((DEBUG_ERROR, "%a: boost failed: %r, restore: %r\n",
            __func__, Status, RestoreStatus));
  }

  return Status;
}

/**
  Read one register for the report, or 0xEE when the chip does not answer.
**/
STATIC
UINT8
DiagRead8 (
  IN UINT32  Base,
  IN UINT8   Address,
  IN UINT8   Register
  )
{
  EFI_STATUS  Status;
  UINT8       Value;

  Value  = 0xEE;
  Status = ExynosI2cRead8 (Base, Address, Register, &Value);
  return EFI_ERROR (Status) ? 0xEE : Value;
}

/**
  Append one line to \usbdiag.txt on the first FAT volume that has it.

  The screen is not usable: the boot manager paints it black right before
  starting the loader, so anything printed earlier is gone. A file survives,
  and TWRP can read it back.
**/
STATIC
VOID
WriteDiagLog (
  IN CHAR8  *Text,
  IN UINTN  Length
  )
{
  EFI_STATUS                       Status;
  EFI_HANDLE                       *Handles;
  UINTN                            Count;
  UINTN                            Index;
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL  *Fs;
  EFI_FILE_PROTOCOL                *Root;
  EFI_FILE_PROTOCOL                *File;
  EFI_FILE_INFO                    *Info;
  UINTN                            InfoSize;
  UINTN                            Size;
  CHAR16                           Path[] = L"\\usbdiag.txt";

  Handles = NULL;
  Count   = 0;
  Status  = gBS->LocateHandleBuffer (
                   ByProtocol,
                   &gEfiSimpleFileSystemProtocolGuid,
                   NULL,
                   &Count,
                   &Handles
                   );
  if (EFI_ERROR (Status)) {
    return;
  }

  for (Index = 0; Index < Count; Index++) {
    Status = gBS->HandleProtocol (
                    Handles[Index],
                    &gEfiSimpleFileSystemProtocolGuid,
                    (VOID **)&Fs
                    );
    if (EFI_ERROR (Status)) {
      continue;
    }
    if (EFI_ERROR (Fs->OpenVolume (Fs, &Root))) {
      continue;
    }
    if (EFI_ERROR (Root->Open (
                            Root,
                            &File,
                            Path,
                            EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE | EFI_FILE_MODE_CREATE,
                            0
                            ))) {
      continue;
    }

    InfoSize = sizeof (EFI_FILE_INFO) + 128;
    Info     = AllocatePool (InfoSize);
    if (Info != NULL) {
      if (!EFI_ERROR (File->GetInfo (File, &gEfiFileInfoGuid, &InfoSize, Info))) {
        File->SetPosition (File, Info->FileSize);
      }
      FreePool (Info);
    }

    Size = Length;
    File->Write (File, &Size, Text);
    File->Close (File);
    break;
  }

  FreePool (Handles);
}

/**
  Read the chips and the xHCI port, then append the result to the log.

  @param[in] Tag           Stage name that goes into the line.
  @param[in] SourceStatus  Result of the Type-C source request, if any.
**/
STATIC
VOID
ReportUsbPower (
  IN CONST CHAR8  *Tag,
  IN EFI_STATUS   SourceStatus
  )
{
  CHAR8   Text[256];
  UINTN   Length;
  UINT8   Id;
  UINT8   Ctl1;
  UINT8   Chg00;
  UINT8   Iok;
  UINT8   Ccic;
  UINT32  Gsts;
  UINT32  Port;
  UINT32  Operation;

  Id    = DiagRead8 (EXYNOS8895_HSI2C_32_BASE, MAX77865_I2C_ADDR_MUIC, MAX77865_MUIC_REG_ID);
  Ctl1  = DiagRead8 (EXYNOS8895_HSI2C_32_BASE, MAX77865_I2C_ADDR_MUIC, MAX77865_MUIC_REG_CONTROL1);
  Chg00 = DiagRead8 (EXYNOS8895_HSI2C_32_BASE, MAX77865_I2C_ADDR_CHG, MAX77865_CHG_REG_CHG_CNFG_00);
  Iok   = DiagRead8 (EXYNOS8895_HSI2C_32_BASE, MAX77865_I2C_ADDR_CHG, MAX77865_CHG_REG_INT_OK);
  Ccic  = DiagRead8 (EXYNOS8895_HSI2C_30_BASE, S2MM005_I2C_ADDR_CCIC, 0x08);

  Operation = MmioRead32 (EXYNOS8895_DWC3_BASE + XHCI_CAPLENGTH) & 0xFF;
  Gsts      = MmioRead32 (EXYNOS8895_DWC3_BASE + DWC3_GSTS);
  Port      = MmioRead32 (EXYNOS8895_DWC3_BASE + Operation + 0x400);

  Length = AsciiSPrint (
             Text,
             sizeof (Text),
             "%a id=%02x ctl1=%02x chg00=%02x iok=%02x ccic=%02x src=%r gsts=%08x port=%08x\n",
             Tag,
             Id,
             Ctl1,
             Chg00,
             Iok,
             Ccic,
             SourceStatus,
             Gsts,
             Port
             );

  WriteDiagLog (Text, Length);
}

STATIC EFI_EVENT  mUsbPowerReportEvent;

/**
  Configure MUIC/VBUS and record what happened.

  Runs on a timer so the FAT volume with the WinPE files is up by then, and
  keeps appending a few samples so an attach that happens later is recorded.
**/
STATIC
VOID
EFIAPI
ConfigurePowerAndReport (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  STATIC UINTN  Round;
  EFI_STATUS    Status;

  Round++;
  if (Round == 1) {
    ReportUsbPower ("pre  ", EFI_SUCCESS);
    Status = ConfigureMuicAndPower ();
    ReportUsbPower ("setup", Status);
  } else {
    ReportUsbPower ("poll ", EFI_SUCCESS);
  }

  if ((Round >= 8) && (mUsbPowerReportEvent != NULL)) {
    gBS->SetTimer (Event, TimerCancel, 0);
    gBS->CloseEvent (Event);
    mUsbPowerReportEvent = NULL;
  }
}

/**
  Driver entry point.

  @param[in] ImageHandle  Image handle of this driver.
  @param[in] SystemTable  Pointer to the system table.

  @retval EFI_SUCCESS    The controller is registered as an xHCI device.
  @retval EFI_NOT_FOUND  Nothing that looks like a DWC3 is at that address.
**/
EFI_STATUS
EFIAPI
Dwc3HostDxeInitialize (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS  Status;
  UINT32      SnpsId;

  //
  // Confirm the controller is there before writing anything to it. This is a
  // plain read of a block the probe has already shown to be clocked, so it
  // cannot abort - but the check costs nothing and keeps a wrong address from
  // turning into a wrong write.
  //
  SnpsId = MmioRead32 (EXYNOS8895_DWC3_BASE + DWC3_GSNPSID);
  if ((SnpsId & DWC3_GSNPSID_MASK) != DWC3_GSNPSID_DWC_USB3) {
    DEBUG ((
      DEBUG_ERROR,
      "%a: no DWC3 at 0x%lX (GSNPSID 0x%08X)\n",
      __func__,
      EXYNOS8895_DWC3_BASE,
      SnpsId
      ));
    return EFI_NOT_FOUND;
  }

  DEBUG ((DEBUG_INFO, "%a: DWC3 revision %X\n", __func__, SnpsId & 0xFFFF));

  ReleasePhyIsolation ();
  PowerUpUsb2Phy ();
  Dwc3SoftReset ();

  if (!Dwc3SetHostMode ()) {
    //
    // Registering it anyway is deliberate. The mode bit not reading back is not
    // proof that nothing works, xHCI will report far more about why than this
    // one register can, and the alternative - refusing to install - leaves
    // nothing to look at at all.
    //
    DEBUG ((
      DEBUG_WARN,
      "%a: the core did not report host mode; handing it to xHCI regardless\n",
      __func__
      ));
  }

  //
  // The core decides what it is first and the PHY is told to match, which is
  // the order the downstream driver uses: dwc3_set_mode, then SET_DPDM_PULLDOWN.
  //
  ConfigurePhyForHost ();

  //
  // Configure MAX77865 MUIC switch to route USB lines to the AP and turn on
  // 5V VBUS boost for OTG power.
  //
  Status = ConfigureMuicAndPower ();
  DEBUG ((EFI_ERROR (Status) ? DEBUG_WARN : DEBUG_INFO,
          "%a: MUIC/VBUS configuration: %r\n", __func__, Status));

  //
  // Non-coherent, because nothing on this SoC says the USB master snoops the
  // caches and assuming it does would show up as data that is almost right.
  //
  Status = RegisterNonDiscoverableMmioDevice (
             NonDiscoverableDeviceTypeXhci,
             NonDiscoverableDeviceDmaTypeNonCoherent,
             NULL,
             NULL,
             1,
             EXYNOS8895_DWC3_BASE,
             DWC3_WINDOW_SIZE
             );
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "%a: cannot register the xHCI: %r\n", __func__, Status));
    return Status;
  }

  DEBUG ((
    DEBUG_INFO,
    "%a: xHCI registered at 0x%lX, CAPLENGTH 0x%08X, HCSPARAMS1 0x%08X\n",
    __func__,
    EXYNOS8895_DWC3_BASE,
    MmioRead32 (EXYNOS8895_DWC3_BASE + XHCI_CAPLENGTH),
    MmioRead32 (EXYNOS8895_DWC3_BASE + XHCI_HCSPARAMS1)
    ));

  //
  // The console does not exist yet, so repeat the power stage under it and
  // print what the chips answer for the screen.
  //
  Status = gBS->CreateEvent (
                  EVT_TIMER,
                  TPL_CALLBACK,
                  ConfigurePowerAndReport,
                  NULL,
                  &mUsbPowerReportEvent
                  );
  if (!EFI_ERROR (Status)) {
    gBS->SetTimer (mUsbPowerReportEvent, TimerPeriodic, 500 * 1000);
  }

  return EFI_SUCCESS;
}
