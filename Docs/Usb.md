# USB host on Galaxy S8

**English** · [Русский](Usb.ru.md) · [Project status](../driver_status.md)

USB Host has been verified on the Exynos Galaxy S8 (`dreamlte`). Sexynos-WOA initializes the Synopsys DWC3 controller and PHY in firmware. EDK II supplies xHCI, keyboard and mass-storage support. Windows uses its inbox xHCI driver for `ACPI\PNP0D10`. For a repeatable check, attach a USB keyboard through an OTG adapter before switching on the phone.

## Board wiring

| Block | Address or bus |
| --- | --- |
| DWC3 | `0x10C00000`, SPI 337 |
| USB DRD PHY | `0x10E00000` and `0x10E10000` |
| PHY reference clock setup | `0x10E50070` |
| USB PHY PMU control | `0x16480000 + 0x704` |
| S2MM005 Type-C controller | HSI2C30, `0x10950000`, USI12_1, GPE4[6:7] |
| MAX77865 MUIC | HSI2C32, address `0x66` |
| MAX77865 charger | Address `0x69` |

## Firmware flow

1. [Dwc3HostDxe](../Exynos8895Pkg/Drivers/Dwc3HostDxe/Dwc3HostDxe.c) prepares the PHY power state and configures DWC3 as host. The PHY sequence restores QACT, the digital supply and primary HSP power before resetting the interface. The controller is exposed through the usual EDK II USB stack.
2. The [Type-C policy](../Exynos8895Pkg/Drivers/Dwc3HostDxe/UsbTypecPolicy.h) checks S2MM005 role and readiness. The driver checks the charger input before enabling VBUS boost and avoids enabling it while external CHGIN is present. MAX77865 MUIC switching uses CONTROL1 (`0x19`) and the AP USB route (`0x89`).
3. Early bring-up showed that source-ready VBUS and xHCI enumeration are separate checks. The current PHY setup asserts LINKSYSTEM BVALID/VBUSVALID for this board wiring. EDK II console registration includes the USB boot-keyboard device path.

## Troubleshooting

- If a keyboard works in firmware but disappears in Windows, check `ACPI\PNP0D10` and the USB root hub in Device Manager.
- If firmware sees no peripheral, verify the OTG adapter, cable and power first. Reboot with the accessory attached. Runtime role swap and all hot-plug/charging combinations have not been validated.
- `UsbProbeReport` is available in diagnostic boots. It reports registers and enumerated devices. A TWRP ADB connection uses the phone as a USB peripheral and does not verify host mode.

Board reference: [Samsung downstream CCIC device tree](https://github.com/jesec/android_kernel_samsung_universal8895/blob/tw-7.0/arch/arm64/boot/dts/exynos/ccic-s2mm005_01.dtsi) · [Samsung PHY calibration source](https://github.com/jesec/android_kernel_samsung_universal8895/blob/tw-7.0/drivers/phy/phy-samsung-usb3-cal.c).
