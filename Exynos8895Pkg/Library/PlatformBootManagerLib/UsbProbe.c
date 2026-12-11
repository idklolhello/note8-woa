/** @file
  Bring-up scaffolding: report what state sboot leaves the USB block in.

  Everything the USB host stack will need has to be built on top of an answer to
  one question, and the answer is not in any device tree: does sboot leave the
  USB controller clocked and its PHY out of isolation, or does it leave the whole
  block dark? Download mode runs on this controller, so it is entirely possible
  that a normal boot leaves it initialised too - and if it does, most of the
  Samsung PHY sequence never has to be ported at all.

  Reading a register of an unclocked block on this SoC does not return zero, it
  takes a synchronous external abort - the same fault that killed the first flash
  when the UART was touched. So every read here goes through a handler that
  catches the abort, steps over the load and reports the register as dead. That
  turns a probe that would cost a reflash into one that costs nothing.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>

#include <Library/BaseLib.h>
#include <Library/DebugLib.h>
#include <Library/ExynosI2cLib.h>
#include <Library/IoLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>

#include <Protocol/Cpu.h>
#include <Protocol/DebugSupport.h>
#include <Protocol/UsbIo.h>
#include <Protocol/SimpleTextIn.h>

#include <PlatformConfig.h>

#include "UsbProbe.h"

STATIC volatile BOOLEAN  mFaulted;

/**
  Note the fault and carry on.

  @param[in]     InterruptType   Which exception was taken.
  @param[in,out] SystemContext   Registers at the point of the fault.
**/
STATIC
VOID
EFIAPI
ProbeFaultHandler (
  IN EFI_EXCEPTION_TYPE  InterruptType,
  IN EFI_SYSTEM_CONTEXT  SystemContext
  )
{
  mFaulted = TRUE;

  //
  // Step over the load that faulted, or returning here would run it again and
  // fault again, forever. AArch64 instructions are all four bytes, and the
  // register the load was going to write is left holding whatever it held - the
  // caller has already put a sentinel there.
  //
  // An SError is asynchronous and its ELR does not point at a particular
  // instruction, so that one is only noted.
  //
  if (InterruptType == EXCEPT_AARCH64_SYNCHRONOUS_EXCEPTIONS) {
    SystemContext.SystemContextAArch64->ELR += 4;
  }
}

/**
  Read a register that may not be there.

  The abort handler has to be installed before this is called.

  @param[in]  Address  Register to read.
  @param[out] Value    What it said, if it said anything.

  @retval TRUE   The register answered.
  @retval FALSE  The access aborted; the block is not clocked or not powered.
**/
STATIC
BOOLEAN
SafeMmioRead32 (
  IN  UINT64  Address,
  OUT UINT32  *Value
  )
{
  mFaulted = FALSE;
  *Value   = 0;

  *Value = MmioRead32 (Address);

  //
  // Make sure the access has been taken, and any abort with it, before the
  // flag is believed.
  //
  MemoryFence ();

  return (BOOLEAN)!mFaulted;
}

typedef struct {
  CONST CHAR16    *Name;
  UINT64          Address;
} USB_REGISTER;

//
// Names padded to the same width, because the print library's field widths are
// not worth trusting for a table that only has to line up on one screen.
//
STATIC CONST USB_REGISTER  mRegisters[] = {
  { L"PMU  PHY_CONTROL  ", EXYNOS8895_PMU_BASE + EXYNOS_PMU_USBDEV_PHY_CONTROL   },
  { L"PHY  REFCLK CTRL  ", EXYNOS8895_USBPHY_REFCLK_CTRL                       },
  { L"PHY  VERSION      ", EXYNOS8895_USBPHY_BASE + EXYNOS_USBCON_VERSION        },
  { L"PHY  LINKSYSTEM   ", EXYNOS8895_USBPHY_BASE + EXYNOS_USBCON_LINKSYSTEM     },
  { L"PHY  PHYUTMI      ", EXYNOS8895_USBPHY_BASE + EXYNOS_USBCON_PHYUTMI        },
  { L"PHY  SELECTION    ", EXYNOS8895_USBPHY_BASE + 0x70                     },
  { L"PHY  PHYPIPE      ", EXYNOS8895_USBPHY_BASE + EXYNOS_USBCON_PHYPIPE        },
  { L"PHY  PHYCLKRST    ", EXYNOS8895_USBPHY_BASE + EXYNOS_USBCON_PHYCLKRST      },
  { L"PHY  PHYPARAM0    ", EXYNOS8895_USBPHY_BASE + EXYNOS_USBCON_PHYPARAM0      },
  { L"PHY  LINKPORT     ", EXYNOS8895_USBPHY_BASE + EXYNOS_USBCON_LINKPORT       },
  { L"PHY  PHYTEST       ", EXYNOS8895_USBPHY_BASE + EXYNOS_USBCON_PHYTEST            },
  { L"PHY  PHYRESUME     ", EXYNOS8895_USBPHY_BASE + EXYNOS_USBCON_PHYRESUME          },
  { L"PHY  HS LINE/TEST  ", EXYNOS8895_USBPHY_BASE + EXYNOS_USBCON_HSPHYTESTIF        },
  { L"DWC3 GSNPSID      ", EXYNOS8895_DWC3_BASE + DWC3_GSNPSID                   },
  { L"DWC3 GCTL         ", EXYNOS8895_DWC3_BASE + DWC3_GCTL                      },
  { L"DWC3 GSTS         ", EXYNOS8895_DWC3_BASE + DWC3_GSTS                      },
  { L"DWC3 GUSB2PHYCFG0 ", EXYNOS8895_DWC3_BASE + DWC3_GUSB2PHYCFG0              },
  { L"DWC3 GUSB3PIPECTL0", EXYNOS8895_DWC3_BASE + DWC3_GUSB3PIPECTL0             },
  { L"XHCI CAPLENGTH    ", EXYNOS8895_DWC3_BASE + XHCI_CAPLENGTH                 },
  { L"XHCI HCSPARAMS1   ", EXYNOS8895_DWC3_BASE + XHCI_HCSPARAMS1                },
  //
  // The MUIC's bus. Whether this block answers at all decides how much of an
  // I2C driver has to be written, and whether CONF and the timing registers
  // hold anything sensible decides whether its clock has to be worked out or
  // can simply be left as sboot set it.
  //
  { L"I2C  CTL          ", EXYNOS8895_HSI2C_32_BASE + HSI2C_CTL                  },
  { L"I2C  CONF         ", EXYNOS8895_HSI2C_32_BASE + HSI2C_CONF                 },
  { L"I2C  TIMING_FS3   ", EXYNOS8895_HSI2C_32_BASE + HSI2C_TIMING_FS3           },
  { L"I2C  TRANS_STATUS ", EXYNOS8895_HSI2C_32_BASE + HSI2C_TRANS_STATUS         },
};

/**
  Say in a line or two what the controller registers add up to.

  @param[in] Alive       Whether the DWC3 identification register answered.
  @param[in] SnpsId      Contents of GSNPSID.
  @param[in] Control     Contents of GCTL.
  @param[in] GlobalSts   Contents of GSTS.
  @param[in] Structural  Contents of the xHCI HCSPARAMS1.
**/
STATIC
VOID
ReportVerdict (
  IN BOOLEAN  Alive,
  IN UINT32   SnpsId,
  IN UINT32   Control,
  IN UINT32   GlobalSts,
  IN UINT32   Structural
  )
{
  STATIC CONST CHAR16  *Roles[] = { L"none", L"host", L"device", L"OTG" };
  UINT32               Asked;
  UINT32               Actual;

  if (!Alive) {
    Print (L"  -> the controller is dark: clocks or power first.\r\n");
    return;
  }

  if ((SnpsId & DWC3_GSNPSID_MASK) != DWC3_GSNPSID_DWC_USB3) {
    Print (L"  -> answering, but that is not a DWC3 ID. Wrong address?\r\n");
    return;
  }

  Asked  = (Control >> DWC3_GCTL_PRTCAP_SHIFT) & DWC3_GCTL_PRTCAP_MASK;
  Actual = GlobalSts & DWC3_GSTS_CURMOD_MASK;

  Print (
    L"  -> DWC3 rev %X, asked for %s, running as %s.\r\n",
    SnpsId & 0xFFFF,
    Roles[Asked],
    (Actual == DWC3_GSTS_CURMOD_HOST) ? L"host" : L"device"
    );

  //
  // HCSPARAMS1[31:24] is the number of root ports, and it only means anything
  // once the core really is a host - which makes it the one number that says
  // the switch took.
  //
  if (Actual == DWC3_GSTS_CURMOD_HOST) {
    Print (L"  -> xHCI reports %u root port(s).\r\n", (Structural >> 24) & 0xFF);
  }
}

/**
  Print what each root port says, and how much of the bus came up above it.

  This is the row that separates the two ways USB can fail. A port with no
  connect bit set means nothing electrically arrived - VBUS, cable, or the PHY
  still not in host configuration. A port that reports a connection while no
  USB I/O handles exist means the bus is there and enumeration is what broke.

  @param[in] CapLength   Contents of the xHCI CAPLENGTH register.
  @param[in] Structural  Contents of HCSPARAMS1.
**/
STATIC
VOID
ReportPorts (
  IN UINT32  CapLength,
  IN UINT32  Structural
  )
{
  EFI_STATUS  Status;
  UINTN       Ports;
  UINTN       Index;
  UINT64      Operational;
  UINT32      PortStatus;
  UINT32      Command;
  UINT32      ControllerStatus;
  UINT32      RuntimeOffset;
  UINT32      FrameBefore;
  UINT32      FrameAfter;
  UINTN       HandleCount;
  EFI_HANDLE  *Handles;
  EFI_USB_IO_PROTOCOL           *UsbIo;
  EFI_SIMPLE_TEXT_INPUT_PROTOCOL *Input;
  EFI_USB_DEVICE_DESCRIPTOR     Device;
  EFI_USB_INTERFACE_DESCRIPTOR  Interface;

  Ports = (Structural >> XHCI_HCSPARAMS1_MAXPORTS_SHIFT) & XHCI_HCSPARAMS1_MAXPORTS_MASK;
  if (Ports == 0) {
    return;
  }

  Operational = EXYNOS8895_DWC3_BASE + (CapLength & XHCI_CAPLENGTH_MASK);

  if (SafeMmioRead32 (Operational, &Command) &&
      SafeMmioRead32 (Operational + 4, &ControllerStatus)) {
    Print (L"  xHCI CMD %08X STS %08X\r\n", Command, ControllerStatus);
  }
  if (SafeMmioRead32 (EXYNOS8895_DWC3_BASE + 0x18, &RuntimeOffset)) {
    RuntimeOffset &= ~0x1FU;
    if ((RuntimeOffset < SIZE_64KB) &&
        SafeMmioRead32 (EXYNOS8895_DWC3_BASE + RuntimeOffset, &FrameBefore)) {
      gBS->Stall (10000);
      if (SafeMmioRead32 (EXYNOS8895_DWC3_BASE + RuntimeOffset, &FrameAfter)) {
        Print (L"  xHCI MFINDEX %04X -> %04X /10ms delta %u\r\n",
               FrameBefore & 0x3FFF, FrameAfter & 0x3FFF,
               (FrameAfter - FrameBefore) & 0x3FFF);
      }
    }
  }

  for (Index = 0; Index < Ports; Index++) {
    if (!SafeMmioRead32 (
           Operational + XHCI_PORTSC_BASE + Index * XHCI_PORTSC_STRIDE,
           &PortStatus
           ))
    {
      Print (L"  port %u             -- no answer --\r\n", Index + 1);
      continue;
    }

    Print (
      L"  port %u  PORTSC %08X %s%s%s speed%u PLS%u\r\n",
      Index + 1,
      PortStatus,
      ((PortStatus & XHCI_PORTSC_PP) != 0) ? L"powered " : L"unpowered ",
      ((PortStatus & XHCI_PORTSC_CCS) != 0) ? L"connected " : L"empty ",
      ((PortStatus & XHCI_PORTSC_PED) != 0) ? L"enabled" : L"",
      (PortStatus >> XHCI_PORTSC_SPEED_SHIFT) & XHCI_PORTSC_SPEED_MASK,
      (PortStatus >> 5) & 0xF
      );
  }

  //
  // What the USB bus driver made of all that.
  //
  Status = gBS->LocateHandleBuffer (
                  ByProtocol,
                  &gEfiUsbIoProtocolGuid,
                  NULL,
                  &HandleCount,
                  &Handles
                  );
  if (EFI_ERROR (Status)) {
    HandleCount = 0;
  } else {
    for (Index = 0; Index < HandleCount; Index++) {
      Status = gBS->HandleProtocol (Handles[Index], &gEfiUsbIoProtocolGuid,
                                    (VOID **)&UsbIo);
      if (EFI_ERROR (Status) ||
          EFI_ERROR (UsbIo->UsbGetDeviceDescriptor (UsbIo, &Device)) ||
          EFI_ERROR (UsbIo->UsbGetInterfaceDescriptor (UsbIo, &Interface))) {
        continue;
      }
      Status = gBS->HandleProtocol (Handles[Index], &gEfiSimpleTextInProtocolGuid,
                                    (VOID **)&Input);
      Print (L"  USB %04X:%04X if%u %02X/%02X/%02X keyboard %s\r\n",
             Device.IdVendor, Device.IdProduct, Interface.InterfaceNumber,
             Interface.InterfaceClass, Interface.InterfaceSubClass,
             Interface.InterfaceProtocol, EFI_ERROR (Status) ? L"no" : L"yes");
    }
    gBS->FreePool (Handles);
  }

  Print (L"  -> %u USB device(s) enumerated.\r\n", HandleCount);
}

/**
  Bring the MUIC's bus up and see what is on it.

  A scan rather than a read of one address on purpose. The device tree puts
  max77865 at 0x66, its own header defines the MUIC block at 0x4A as an eight
  bit address - 0x25 as a seven bit one - and Samsung's driver invents further
  addresses for the sub-blocks. Rather than pick one and read a failure that
  could mean either "no bus" or "wrong address", this walks the bus: every
  address that acknowledges is a chip that is really there, and an empty scan
  means the controller itself is not working.

  Read-only. Nothing here enables the boost that would put 5 V on the connector;
  doing that while a host or a charger is on the other end is not something to
  try before the bus is known to work at all.
**/
STATIC
VOID
PrintI2cState (
  IN UINT64  Base,
  IN UINT64  Pins
  )
{
  Print (L"  CTL %08X CONF %08X INT_EN %08X\r\n",
         MmioRead32 (Base + HSI2C_CTL), MmioRead32 (Base + HSI2C_CONF),
         MmioRead32 (Base + HSI2C_INT_ENABLE));
  Print (L"  INT %08X TRANS %08X AUTO %08X FIFO %08X\r\n",
         MmioRead32 (Base + HSI2C_INT_STATUS), MmioRead32 (Base + HSI2C_TRANS_STATUS),
         MmioRead32 (Base + HSI2C_AUTO_CONF), MmioRead32 (Base + HSI2C_FIFO_STATUS));
  Print (L"  GPIO CON %08X DATA %08X\r\n",
         MmioRead32 (Pins + EXYNOS_GPIO_CON), MmioRead32 (Pins + EXYNOS_GPIO_DAT));
}

STATIC
VOID
ScanMuicBus (
  VOID
  )
{
  EFI_STATUS  Status;
  UINTN       Address;
  UINT8       Value;
  UINTN       Found;
  UINTN       Index;
  UINT8       Function[4];
  UINT8       LowPower[4];
  UINT8       ChargerMode;
  UINT8       ChargerInput;
  UINT8       ChargerProtect;
  UINT8       ChargerVoltage;
  CONST UINT8 Addresses[] = {
    MAX77865_I2C_ADDR_MUIC, MAX77865_I2C_ADDR_TOPSYS,
    MAX77865_I2C_ADDR_CHG, MAX77865_I2C_ADDR_FG
  };

  Status = ExynosI2cInit (EXYNOS8895_HSI2C_32_BASE);
  if (EFI_ERROR (Status)) {
    Print (L"\r\nI2C: HSI2C_32 would not initialise (%r).\r\n", Status);
    return;
  }

  Print (L"\r\nI2C scan of HSI2C_32 (MAX77865 MUIC/PMIC bus):\r\n");

  PrintI2cState (EXYNOS8895_HSI2C_32_BASE, EXYNOS8895_GPE5_BASE);
  Found = 0;

  for (Index = 0; Index < ARRAY_SIZE (Addresses); Index++) {
    Address = Addresses[Index];
    Status = ExynosI2cProbe (EXYNOS8895_HSI2C_32_BASE, (UINT8)Address);
    if (EFI_ERROR (Status)) {
      continue;
    }

    Value = 0;
    ExynosI2cRead8 (EXYNOS8895_HSI2C_32_BASE, (UINT8)Address, 0x00, &Value);

    if (Address == MAX77865_I2C_ADDR_MUIC) {
      UINT8 Ctrl1 = 0;
      ExynosI2cRead8 (EXYNOS8895_HSI2C_32_BASE, (UINT8)Address, MAX77865_MUIC_REG_CONTROL1, &Ctrl1);
      Print (
        L"  0x%02X: MAX77865 MUIC (ID 0x%02X, CTRL1 0x%02X%s)\r\n",
        Address, Value, Ctrl1,
        (Ctrl1 == MAX77865_CONTROL1_SW_USB) ? L" -> USB D+/D- AP" : L""
        );
    } else if (Address == MAX77865_I2C_ADDR_TOPSYS) {
      Print (L"  0x%02X: MAX77865 TOPSYS/PMIC (Rev 0x%02X)\r\n", Address, Value);
    } else if (Address == MAX77865_I2C_ADDR_CHG) {
      Print (L"  0x%02X: MAX77865 CHARGER (Reg0 0x%02X)\r\n", Address, Value);
      Status = ExynosI2cRead8 (EXYNOS8895_HSI2C_32_BASE, (UINT8)Address,
                              MAX77865_CHG_REG_INT_OK, &ChargerInput);
      if (!EFI_ERROR (Status)) {
        Status = ExynosI2cRead8 (EXYNOS8895_HSI2C_32_BASE, (UINT8)Address,
                                MAX77865_CHG_REG_CHG_CNFG_00, &ChargerMode);
      }
      if (!EFI_ERROR (Status)) {
        Status = ExynosI2cRead8 (EXYNOS8895_HSI2C_32_BASE, (UINT8)Address,
                                MAX77865_CHG_REG_CHG_CNFG_06, &ChargerProtect);
      }
      if (!EFI_ERROR (Status)) {
        Status = ExynosI2cRead8 (EXYNOS8895_HSI2C_32_BASE, (UINT8)Address,
                                MAX77865_CHG_REG_CHG_CNFG_11, &ChargerVoltage);
      }
      if (!EFI_ERROR (Status)) {
        Print (L"  CHG INPUT %02X MODE %02X PROTECT %02X VBYP %02X\r\n",
               ChargerInput, ChargerMode, ChargerProtect, ChargerVoltage);
      } else {
        Print (L"  CHG state read: %r\r\n", Status);
      }
    } else if (Address == MAX77865_I2C_ADDR_FG) {
      Print (L"  0x%02X: MAX77865 FUEL GAUGE\r\n", Address);
    } else {
      Print (L"  0x%02X answers, register 0 = 0x%02X\r\n", Address, Value);
    }
    Found++;
  }

  if (Found == 0) {
    Print (
      L"  nothing answered. Last INT_STATUS 0x%08X, TRANS_STATUS 0x%08X\r\n",
      ExynosI2cLastStatus (),
      MmioRead32 (EXYNOS8895_HSI2C_32_BASE + HSI2C_TRANS_STATUS)
      );
  }

  // The CCIC uses a 16-bit register index. Read its known address only;
  // sending such an index to arbitrary slaves could write a device register.
  Status = ExynosI2cInit (EXYNOS8895_HSI2C_30_BASE);
  if (!EFI_ERROR (Status)) {
    Print (L"HSI2C30 after init:\r\n");
    PrintI2cState (EXYNOS8895_HSI2C_30_BASE, EXYNOS8895_GPE4_BASE);
    Status = ExynosI2cRead16Block (EXYNOS8895_HSI2C_30_BASE, S2MM005_I2C_ADDR_CCIC,
                                 0x0020, Function, sizeof (Function));
    if (!EFI_ERROR (Status)) {
      Print (L"S2MM005 FUNC %02X %02X %02X %02X, PD %u\r\n",
             Function[0], Function[1], Function[2], Function[3], Function[0]);
      Status = ExynosI2cRead16Block (EXYNOS8895_HSI2C_30_BASE, S2MM005_I2C_ADDR_CCIC,
                                   0x0060, LowPower, sizeof (LowPower));
    }
    if (!EFI_ERROR (Status)) {
      Print (L"S2MM005 LP   %02X %02X %02X %02X\r\n",
             LowPower[0], LowPower[1], LowPower[2], LowPower[3]);
    } else {
      Print (L"S2MM005 state read: %r\r\n", Status);
    }
  } else {
    Print (L"S2MM005 HSI2C30 init: %r\r\n", Status);
  }

}

/**
  Wait for a key, or for the patience of anyone who is not looking to run out.
**/
VOID
WaitForKeyOrTimeout (
  VOID
  )
{
  EFI_STATUS     Status;
  EFI_EVENT      Timeout;
  EFI_EVENT      Events[2];
  UINTN          Index;
  EFI_INPUT_KEY  Key;

  Status = gBS->CreateEvent (EVT_TIMER, TPL_CALLBACK, NULL, NULL, &Timeout);
  if (EFI_ERROR (Status)) {
    gBS->Stall (30 * 1000 * 1000);
    return;
  }

  gBS->SetTimer (Timeout, TimerRelative, 30 * 10 * 1000 * 1000ULL);

  Events[0] = gST->ConIn->WaitForKey;
  Events[1] = Timeout;

  Status = gBS->WaitForEvent (ARRAY_SIZE (Events), Events, &Index);
  if (!EFI_ERROR (Status) && (Index == 0)) {
    gST->ConIn->ReadKeyStroke (gST->ConIn, &Key);
  }

  gBS->CloseEvent (Timeout);
}

/**
  Read the USB registers and print what they say to the console.
**/
VOID
UsbProbeReport (
  VOID
  )
{
  EFI_STATUS             Status;
  EFI_CPU_ARCH_PROTOCOL  *Cpu;
  UINTN                  Index;
  UINT32                 Value;
  BOOLEAN                Alive;
  UINT32                 SnpsId;
  UINT32                 Control;
  UINT32                 GlobalSts;
  UINT32                 Structural;
  UINT32                 CapLength;

  Status = gBS->LocateProtocol (&gEfiCpuArchProtocolGuid, NULL, (VOID **)&Cpu);
  if (EFI_ERROR (Status)) {
    Print (L"\r\nUSB probe skipped: no CPU protocol to catch aborts with.\r\n");
    return;
  }

  //
  // Take over the synchronous abort and SError vectors for the duration. Both,
  // because which one an unanswered device read arrives as is a property of the
  // interconnect and not something to assume.
  //
  Status = Cpu->RegisterInterruptHandler (
                  Cpu,
                  EXCEPT_AARCH64_SYNCHRONOUS_EXCEPTIONS,
                  ProbeFaultHandler
                  );
  if (EFI_ERROR (Status)) {
    Print (L"\r\nUSB probe skipped: the abort vector is taken (%r).\r\n", Status);
    return;
  }

  Cpu->RegisterInterruptHandler (Cpu, EXCEPT_AARCH64_SERROR, ProbeFaultHandler);

  Print (L"\r\nUSB, after Dwc3HostDxe has had its go:\r\n");

  Alive      = FALSE;
  SnpsId     = 0;
  Control    = 0;
  GlobalSts  = 0;
  Structural = 0;
  CapLength  = 0;

  for (Index = 0; Index < ARRAY_SIZE (mRegisters); Index++) {
    if (SafeMmioRead32 (mRegisters[Index].Address, &Value)) {
      Print (L"  %s  0x%08X\r\n", mRegisters[Index].Name, Value);
      DEBUG ((
        DEBUG_INFO,
        "%a: %s 0x%lX = 0x%08X\n",
        __func__,
        mRegisters[Index].Name,
        mRegisters[Index].Address,
        Value
        ));
    } else {
      Print (L"  %s  -- no answer --\r\n", mRegisters[Index].Name);
      DEBUG ((
        DEBUG_WARN,
        "%a: %s 0x%lX aborted\n",
        __func__,
        mRegisters[Index].Name,
        mRegisters[Index].Address
        ));
      Value = 0;
    }

    if (mRegisters[Index].Address == EXYNOS8895_DWC3_BASE + DWC3_GSNPSID) {
      Alive  = (BOOLEAN)(Value != 0);
      SnpsId = Value;
    }

    if (mRegisters[Index].Address == EXYNOS8895_DWC3_BASE + DWC3_GCTL) {
      Control = Value;
    }

    if (mRegisters[Index].Address == EXYNOS8895_DWC3_BASE + DWC3_GSTS) {
      GlobalSts = Value;
    }

    if (mRegisters[Index].Address == EXYNOS8895_DWC3_BASE + XHCI_CAPLENGTH) {
      CapLength = Value;
    }

    if (mRegisters[Index].Address == EXYNOS8895_DWC3_BASE + XHCI_HCSPARAMS1) {
      Structural = Value;
    }
  }

  ReportVerdict (Alive, SnpsId, Control, GlobalSts, Structural);

  if ((GlobalSts & DWC3_GSTS_CURMOD_MASK) == DWC3_GSTS_CURMOD_HOST) {
    ReportPorts (CapLength, Structural);
  }

  ScanMuicBus ();

  //
  // Give the vectors back before anything else can fault into a handler that
  // quietly swallows it.
  //
  Cpu->RegisterInterruptHandler (Cpu, EXCEPT_AARCH64_SYNCHRONOUS_EXCEPTIONS, NULL);
  Cpu->RegisterInterruptHandler (Cpu, EXCEPT_AARCH64_SERROR, NULL);

  Print (L"\r\nPress any key for the menu.\r\n");
  WaitForKeyOrTimeout ();
}
