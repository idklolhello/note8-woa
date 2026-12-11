/**
  @file
  Hardware description for Samsung Exynos 8895 (universal8895), dreamlte /
  dream2lte (Galaxy S8 / S8+, SM-G950F / SM-G955F) and greatlte (Galaxy Note8,
  SM-N950F / N950FD / N950N).

  Every constant here is taken from the downstream Samsung kernel device tree,
  mirrored under reference/dts/exynos8895/. The source file and node are named
  in the comment above each block so the values can be re-verified. The
  greatlte overrides are marked EXYNOS_PLATFORM_GREATLTE and come from the
  device's own stock device tree, extracted to reference/greatlte.dt.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#ifndef PLATFORM_CONFIG_H_
#define PLATFORM_CONFIG_H_

//
// DRAM banks.
// exynos8895-dreamlte_common.dtsi: memory@80000000, memory@C0000000,
// memory@880000000. dreamlte totals 4 GiB, greatlte 6 GiB; the split into
// three non-contiguous banks is the same on both.
//
#ifndef EXYNOS_PLATFORM_GREATLTE
#define EXYNOS_PLATFORM_GREATLTE  0
#endif
//
#define EXYNOS8895_DRAM_BANK0_BASE  0x0000000080000000ULL
#define EXYNOS8895_DRAM_BANK0_SIZE  0x000000003C800000ULL   // 972 MiB

#define EXYNOS8895_DRAM_BANK1_BASE  0x00000000C0000000ULL
#define EXYNOS8895_DRAM_BANK1_SIZE  0x0000000040000000ULL   // 1 GiB

#define EXYNOS8895_DRAM_BANK2_BASE  0x0000000880000000ULL
#if EXYNOS_PLATFORM_GREATLTE
//
// greatlte (Note8, 6 GiB): /proc/iomem on the device reads
//   880000000-97fffffff : System RAM
// i.e. 4 GiB, not the 2 GiB in the device tree - sboot patches the size at
// boot from the DRAM configuration (androidboot.dram_info=01,32,00,6G).
//
#define EXYNOS8895_DRAM_BANK2_SIZE  0x0000000100000000ULL   // 4 GiB
#else
#define EXYNOS8895_DRAM_BANK2_SIZE  0x0000000080000000ULL   // 2 GiB
#endif

//
// The hole between bank0 and bank1 (0xBC800000..0xC0000000) is not DRAM from
// the OS point of view; it holds bootloader/secure carve-outs. Do not map it.
//

//
// Memory-mapped peripheral window.
// Covers GIC (0x10200000), UART (0x10430000), DECON/DSIM (0x12860000) and the
// CMU top (0x15A80000), so one descriptor is enough for the whole SoC block.
//
#define EXYNOS8895_PERIPH_BASE  0x0000000010000000ULL
#define EXYNOS8895_PERIPH_SIZE  0x0000000008000000ULL   // up to 0x18000000

//
// GIC-400 (GICv2).
// exynos8895.dtsi: gic:interrupt-controller@10200000, "arm,cortex-a15-gic".
// reg[0] = distributor, reg[1] = CPU interface.
//
#define EXYNOS8895_GICD_BASE  0x0000000010201000ULL
#define EXYNOS8895_GICC_BASE  0x0000000010202000ULL

//
// ARM architected timer.
// exynos8895.dtsi: timer { compatible = "arm,armv8-timer"; clock-frequency }
// The node also carries use-physical-timer, so the physical counter is the one
// sboot leaves running.
//
#define EXYNOS8895_ARCH_TIMER_FREQ  26000000

//
// Debug UART (UART_DBG, the one broken out on the USB jig with a 619 kOhm ID
// resistor). exynos8895.dtsi: serial_0: uart@10430000, "samsung,exynos-uart",
// 256-byte FIFO. sboot has already configured baud (115200 8N1) and pinmux by
// the time we run, so we only push bytes and poll status.
//
#define EXYNOS8895_UART_DBG_BASE  0x0000000010430000ULL

// Samsung S3C/Exynos UART register offsets.
#define EXYNOS_UART_ULCON     0x00
#define EXYNOS_UART_UCON      0x04
#define EXYNOS_UART_UFCON     0x08
#define EXYNOS_UART_UMCON     0x0C
#define EXYNOS_UART_UTRSTAT   0x10
#define EXYNOS_UART_UERSTAT   0x14
#define EXYNOS_UART_UFSTAT    0x18
#define EXYNOS_UART_UMSTAT    0x1C
#define EXYNOS_UART_UTXH      0x20
#define EXYNOS_UART_URXH      0x24
#define EXYNOS_UART_UBRDIV    0x28
#define EXYNOS_UART_UFRACVAL  0x2C

// UTRSTAT bits.
#define EXYNOS_UTRSTAT_RX_READY     BIT0
#define EXYNOS_UTRSTAT_TX_BUF_EMPTY BIT1
#define EXYNOS_UTRSTAT_TX_EMPTY     BIT2

// UFSTAT bits for a 256-entry FIFO (samsung,fifo-size = <256> on serial_0).
#define EXYNOS_UFSTAT_RX_COUNT_MASK  0x1FF
#define EXYNOS_UFSTAT_TX_FULL        BIT24
#define EXYNOS_UFSTAT_TX_COUNT_SHIFT 16
#define EXYNOS_UFSTAT_TX_COUNT_MASK  0x1FF

//
// Watchdog.
// exynos8895.dtsi: watchdog@10060000, "samsung,exynos8-wdt", timeout-sec 30.
// sboot arms it before entering the kernel and the stock command line carries
// sec_watchdog.sec_pet=5, i.e. the Samsung driver is expected to pet it every
// five seconds. UEFI does not, so it has to be switched off at entry or the
// phone resets mid-boot, over and over.
//
#define EXYNOS8895_WDT_BASE  0x0000000010060000ULL

#define EXYNOS_WDT_WTCON     0x00
#define EXYNOS_WDT_WTDAT     0x04
#define EXYNOS_WDT_WTCNT     0x08
#define EXYNOS_WDT_WTCLRINT  0x0C

//
// Buttons.
//
// exynos8895-dreamlte_common.dtsi: the gpio_keys node. Four of them, and all
// four hang off the ALIVE pin controller - exynos8895.dtsi pinctrl_0:
// pinctrl@164B0000 - which is in the always-on power domain. It has to be:
// these are the same keys sboot itself samples to decide whether to enter
// download mode, long before any clock or power domain is brought up.
//
//   button@1  KEY_WINK (Bixby)  gpa0-6
//   button@2  KEY_VOLUMEDOWN    gpa0-4
//   button@3  KEY_VOLUMEUP      gpa0-3
//   button@4  KEY_POWER         gpa2-4
//
// The device tree names the banks but not where they sit inside the block.
// Those offsets come from the Samsung pin controller driver,
// drivers/pinctrl/samsung/pinctrl-exynos-arm64.c:
//
//   EXYNOS_PIN_BANK_EINTW(8, 0x020, "gpa0", 0x00)
//   EXYNOS_PIN_BANK_EINTW(8, 0x040, "gpa1", 0x04)
//   EXYNOS_PIN_BANK_EINTW(8, 0x060, "gpa2", 0x08)
//   EXYNOS_PIN_BANK_EINTW(8, 0x080, "gpa3", 0x0c)
//
// and each bank is the usual Samsung CON/DAT/PUD/DRV quartet.
//
#define EXYNOS8895_PINCTRL_ALIVE_BASE  0x00000000164B0000ULL

#define EXYNOS8895_GPA0_BASE  (EXYNOS8895_PINCTRL_ALIVE_BASE + 0x020)
#define EXYNOS8895_GPA1_BASE  (EXYNOS8895_PINCTRL_ALIVE_BASE + 0x040)
#define EXYNOS8895_GPA2_BASE  (EXYNOS8895_PINCTRL_ALIVE_BASE + 0x060)

#define EXYNOS8895_WEINT_GPA1_CON   (EXYNOS8895_PINCTRL_ALIVE_BASE + 0x704)
#define EXYNOS8895_WEINT_GPA1_MASK  (EXYNOS8895_PINCTRL_ALIVE_BASE + 0x904)
#define EXYNOS8895_WEINT_GPA1_PEND  (EXYNOS8895_PINCTRL_ALIVE_BASE + 0xA04)

#define EXYNOS_GPIO_CON  0x00   // pad function, 4 bits per pin
#define EXYNOS_GPIO_DAT  0x04   // pin level, 1 bit per pin
#define EXYNOS_GPIO_PUD  0x08   // pull up/down, 2 bits per pin

#define EXYNOS_GPIO_CON_INPUT      0x0
#define EXYNOS_GPIO_CON_PIN_MASK   0xF
#define EXYNOS_GPIO_CON_SHIFT(_p)  ((_p) * 4)

//
// Each key shorts its pad to ground, and the pull-up that holds the pad high
// the rest of the time is on the board rather than in the SoC - all four have
// samsung,pin-pud = <0>, so nothing internal is holding them. A pressed key
// therefore reads as 0.
//
#define EXYNOS8895_KEY_VOLUME_UP_PIN    3   // gpa0
#define EXYNOS8895_KEY_VOLUME_DOWN_PIN  4   // gpa0
#define EXYNOS8895_KEY_BIXBY_PIN        6   // gpa0
#define EXYNOS8895_KEY_POWER_PIN        4   // gpa2

//
// USB 3.0 dual-role controller and its PHY.
//
// exynos8895.dtsi: udc: usb@10C00000, "samsung,exynos8895-dwusb3", wrapping a
// plain synopsys,dwc3 at the same address; and usbdrd_phy0: phy@10E00000,
// "samsung,exynos8895-usbdrd-phy", with a second register block at 0x10E10000.
// dreamlte turns both on and asks for dr_mode = "otg", super-speed.
//
// The PHY is not powered by itself. pmu_system_controller sits at 0x16480000
// and USBDEV_PHY_CONTROL is at offset 0x704 in it, which is what the downstream
// driver pokes to take the PHY out of isolation
// (drivers/phy/phy-exynos-usbdrd.h).
//
#define EXYNOS8895_DWC3_BASE    0x0000000010C00000ULL
#define EXYNOS8895_USBPHY_BASE  0x0000000010E00000ULL
#define EXYNOS8895_USBPHY_2ND   0x0000000010E10000ULL

#define EXYNOS8895_PMU_BASE            0x0000000016480000ULL
#define EXYNOS_PMU_SWRESET             0x400
#define EXYNOS_PMU_SWRESET_VALUE       1
#define EXYNOS_PMU_USBDEV_PHY_CONTROL  0x704
#define EXYNOS_PMU_USBDRD_ENABLE       BIT0   // phy-exynos-usbdrd.h

//
// Samsung's own registers in front of the PHY, from
// drivers/phy/phy-samsung-usb3-cal.h.
//
// Everything there is quoted against a base that the CAL layer moves four bytes
// up when the first word of the block is non-zero - it is a version register on
// the newer blocks and absent on the older ones. On this SoC it reads
// 0x00010000, so the whole map is shifted, and these are the raw offsets with
// that shift already applied.
//
#define EXYNOS_USBCON_VERSION     0x00
#define EXYNOS_USBCON_LINKSYSTEM  0x08
#define EXYNOS_USBCON_PHYUTMI     0x0C
#define EXYNOS_USBCON_PHYPIPE     0x10
#define EXYNOS_USBCON_PHYCLKRST   0x14
#define EXYNOS_USBCON_PHYPARAM0   0x20
#define EXYNOS_USBCON_PHYTEST     0x2C
#define EXYNOS_USBCON_PHYRESUME   0x38
#define EXYNOS_USBCON_HSPHYTESTIF 0x60
#define EXYNOS_USBCON_LINKPORT    0x48

// Active DT: usbphy-refclk reg 0x10E50070, offset 0xC, mask/value BIT24.
#define EXYNOS8895_USBPHY_REFCLK_CTRL  0x0000000010E5007CULL
#define USBPHY_REFCLK_INTERNAL_SELECT BIT24
#define PHYPIPE_UTMI_FREE_CLOCK        BIT4
#define PHYCLKRST_REFCLKSEL_MASK      (BIT3 | BIT2)
// Samsung USBPHY_REFSEL_DIFF_INTERNAL (0x4) is shifted by two by CAL.
#define PHYCLKRST_REFCLKSEL_INTERNAL  (0x4U << 2)
#define PHYCLKRST_EN_UTMISUSPEND    BIT31
#define PHYCLKRST_RETENABLEN        BIT4
#define PHYCLKRST_PORTRESET         BIT1
#define PHYCLKRST_COMMONONN         BIT0
#define PHYTEST_POWERDOWN_HSP       BIT2
#define PHYTEST_POWERDOWN_SSP       BIT3
#define PHYRESUME_DIS_LINKGATE_QACT BIT13
#define PHYRESUME_DIS_ID0_QACT      BIT12
#define PHYRESUME_DIS_VBUSVALID_QACT BIT11
#define PHYRESUME_DIS_BVALID_QACT   BIT10
#define PHYRESUME_FORCE_QACT        BIT9

#define LINKSYSTEM_FLADJ_MASK      (0x3FU << 1)
#define LINKSYSTEM_FLADJ_HOST      (0x20U << 1)
#define LINKSYSTEM_XHCI_VERSION    BIT27
#define LINKSYSTEM_PHY_POWER_DOWN  BIT30
#define LINKSYSTEM_FORCE_BVALID    BIT7
#define LINKSYSTEM_FORCE_VBUSVALID BIT8

//
// PHYUTMI carries the handful of signals that decide whether the UTMI side
// behaves as a host or as a device. Host mode holds D+ and D- down. This
// board has no VBUS pad, so LINKSYSTEM forces valid signals independently
// of the UTMI external-valid override.
//
#define PHYUTMI_VBUSVLDEXTSEL  BIT10
#define PHYUTMI_VBUSVLDEXT     BIT9
#define PHYUTMI_OTGDISABLE     BIT6
#define PHYUTMI_IDPULLUP       BIT5
#define PHYUTMI_DRVVBUS        BIT4
#define PHYUTMI_DPPULLDOWN     BIT3
#define PHYUTMI_DMPULLDOWN     BIT2
#define PHYUTMI_FORCESUSPEND   BIT1
#define PHYUTMI_FORCESLEEP     BIT0

//
// Synopsys DWC3 global and device registers, from drivers/usb/dwc3/core.h.
// The controller is stock, so these are the same on every SoC that carries one.
//
#define DWC3_GCTL           0xC110
#define DWC3_GSTS           0xC118
#define DWC3_GSNPSID        0xC120
#define DWC3_GHWPARAMS0     0xC140
#define DWC3_GHWPARAMS1     0xC144
#define DWC3_GUSB2PHYCFG0   0xC200
#define DWC3_GUSB3PIPECTL0  0xC2C0
#define DWC3_DCFG           0xC700
#define DWC3_DSTS           0xC70C

// GCTL[13:12] says which role the core is in.
#define DWC3_GCTL_PRTCAP_SHIFT   12
#define DWC3_GCTL_PRTCAP_MASK    0x3
#define DWC3_GCTL_PRTCAP_HOST    1
#define DWC3_GCTL_PRTCAP_DEVICE  2
#define DWC3_GCTL_PRTCAP_OTG     3

#define DWC3_GCTL_CORESOFTRESET         BIT11
#define DWC3_GUSB2PHYCFG_SUSPHY         BIT6
#define DWC3_GUSB2PHYCFG_ENBLSLPM       BIT8
#define DWC3_GUSB2PHYCFG_PHYSOFTRST     BIT31
#define DWC3_GUSB3PIPECTL_PHYSOFTRST    BIT31

// GSTS[1:0] is the mode the core is actually in, as opposed to the one it was
// asked for.
#define DWC3_GSTS_CURMOD_MASK    0x3
#define DWC3_GSTS_CURMOD_DEVICE  0
#define DWC3_GSTS_CURMOD_HOST    1

//
// In host mode the same window is an xHCI controller, with the standard
// capability registers at offset zero.
//
#define XHCI_CAPLENGTH   0x00
#define XHCI_HCSPARAMS1  0x04

// CAPLENGTH is how far up the operational registers start, and the port
// registers are an array from 0x400 into those.
#define XHCI_CAPLENGTH_MASK  0xFF
#define XHCI_PORTSC_BASE     0x400
#define XHCI_PORTSC_STRIDE   0x10

#define XHCI_HCSPARAMS1_MAXPORTS_SHIFT  24
#define XHCI_HCSPARAMS1_MAXPORTS_MASK   0xFF

#define XHCI_PORTSC_CCS        BIT0   // something is plugged in
#define XHCI_PORTSC_PED        BIT1   // and the port is enabled
#define XHCI_PORTSC_PP         BIT9   // port power is on
#define XHCI_PORTSC_SPEED_SHIFT  10
#define XHCI_PORTSC_SPEED_MASK   0xF

// GSNPSID is 0x5533 in the top half followed by the core revision.
#define DWC3_GSNPSID_MASK      0xFFFF0000
#define DWC3_GSNPSID_DWC_USB3  0x55330000

//
// The I2C bus the MUIC sits on.
//
// The I2C buses: hsi2c_32 (MUIC/PMIC) and hsi2c_30 (CCIC).
//
// exynos8895.dtsi:
//   hsi2c_30: hsi2c@10950000 (USI12_1, CCIC / S2MM005 on 7-bit addr 0x33)
//   CCIC wiring: Samsung ccic-s2mm005_01.dtsi.
//   hsi2c_32: hsi2c@10970000 (USI13_1, MAX77865 PMIC/MUIC)
//
// USI13 SW_CONF register at 0x1082102C configures protocol multiplexing:
//   0x0A = USI_V1_SW_CONF_UART_I2C1 (hsi2c_32 + UART active)
//   0x03 = USI_V1_SW_CONF_I2C0_1    (both hsi2c_31 and hsi2c_32 active)
//
#define EXYNOS8895_USI9_BASE              0x000000001082101CULL
#define EXYNOS8895_USI12_BASE             0x0000000010821028ULL
#define EXYNOS8895_USI13_BASE             0x000000001082102CULL
#define EXYNOS_USI_SW_CONF_I2C0           0x01
#define EXYNOS_USI_SW_CONF_I2C1           0x02
#define EXYNOS_USI_SW_CONF_I2C0_1         0x03
#define EXYNOS_USI_SW_CONF_UART_I2C1      0x0A

//
// PERIC1 Pin Controller (0x10980000):
// Bank gpe3 (0x10980120): gpe3[0:1] = hsi2c_23 (Touchscreen sec_ts@48)
// Bank gpe5 (0x109800C0):
//   gpe4[6:7] = hsi2c_30 (CCIC), bank offset 0x140
//   gpe5[4:5] = USI13 UART, preserved
//   gpe5[6:7] = hsi2c_32 (IF_PMIC_SDA / IF_PMIC_SCL)
//
#define EXYNOS8895_PINCTRL_PERIC1_BASE    0x0000000010980000ULL
#define EXYNOS8895_GPE5_BASE              (EXYNOS8895_PINCTRL_PERIC1_BASE + 0x0C0)
#define EXYNOS8895_GPE3_BASE              (EXYNOS8895_PINCTRL_PERIC1_BASE + 0x120)
#define EXYNOS8895_GPE4_BASE              (EXYNOS8895_PINCTRL_PERIC1_BASE + 0x140)

#define EXYNOS8895_HSI2C_23_BASE          0x00000000108E0000ULL
#define EXYNOS8895_HSI2C_30_BASE          0x0000000010950000ULL
#define EXYNOS8895_HSI2C_31_BASE          0x0000000010960000ULL
#define EXYNOS8895_HSI2C_32_BASE          0x0000000010970000ULL
#define EXYNOS8895_HSI2C_23_IRQ           442U  // DTS SPI 410 + 32 = GIC INTID 442
#define EXYNOS8895_GPA1_0_IRQ             40U   // DTS SPI 8 + 32 = GIC INTID 40
#define SEC_TS_I2C_ADDR                   0x48

//
// greatlte adds one pad the S8 does not have: sec,tsp-id_gpio on gpe6-5. It
// selects which touch controller revision is fitted, so the driver reads it
// before the first reset. Everything else on the touch path (hsi2c_23, addr
// 0x48, IRQ on gpa1-0) is identical to dreamlte.
//
// The bank base for gpe6 is deliberately NOT defined here: the device tree
// names the bank, not its offset inside pinctrl@10980000, and the existing
// gpe3/gpe4/gpe5 offsets in this file do not form a consistent stride. Take
// the offset from pinctrl-exynos-arm64.c before adding it.
//
#define EXYNOS8895_TSP_ID_BANK  "gpe6"
#define EXYNOS8895_TSP_ID_PIN   5

//
// MAX77865 / S2MM005 7-bit slave addresses:
//
#define MAX77865_I2C_ADDR_TOPSYS          0x66  // (0xCC >> 1) PMIC / Top
#define MAX77865_I2C_ADDR_MUIC            0x25  // (0x4A >> 1) MUIC switch
#define MAX77865_I2C_ADDR_CHG             0x69  // (0xD2 >> 1) Charger
#define MAX77865_I2C_ADDR_FG              0x36  // (0x6C >> 1) Fuel gauge
#define S2MM005_I2C_ADDR_CCIC             0x33  // CCIC Type-C controller
// FUNC_STATE_Type at 0x20, upper byte: ATTACH_DONE, IS_SOURCE, IS_DFP.
// Samsung include/linux/ccic/s2mm005.h. Register indices are 16-bit.
#define S2MM005_REG_FUNC_STATE_HIGH       0x0023
#define S2MM005_ATTACHED_SOURCE_DFP       (BIT0 | BIT1 | BIT2)
#define S2MM005_VBUS_CC_SHORT             BIT5

// Backward compatibility alias
#define EXYNOS8895_MUIC_ADDRESS           MAX77865_I2C_ADDR_TOPSYS

//
// MAX77865 MUIC registers (slave 0x25)
//
#define MAX77865_MUIC_REG_ID              0x00
#define MAX77865_MUIC_REG_STATUS1         0x0D
#define MAX77865_MUIC_REG_STATUS2         0x0E
#define MAX77865_MUIC_REG_CONTROL1_BC     0x13
#define MAX77865_MUIC_REG_CONTROL1        0x19
#define MAX77865_MUIC_REG_CONTROL2        0x1A
#define MAX77865_MUIC_REG_CONTROL3        0x1B

// CONTROL1: COMP2 (bits [5:3]) and COMN1 (bits [2:0]) switch paths
// 001 = Connect COMP2/COMN1 to USB D+/D-; bit 7 disables BC comparator.
// Samsung drivers/muic/universal/muic_regmap_max77865.c: _COM_USB_AP.
#define MAX77865_CONTROL1_SW_USB          0x89
#define MAX77865_CONTROL1_SW_OPEN         0x00

// CONTROL2: CPEN (charge pump enable, bit 2)
#define MAX77865_CONTROL2_CPEN            0x04
#define MAX77865_CONTROL2_LOWPWR          0x01

//
// MAX77865 Charger / PMIC registers (slave 0x66 / 0x69)
//
#define MAX77865_CHG_REG_INT_OK           0xB2
#define MAX77865_CHG_CHGIN_OK             BIT6
#define MAX77865_CHG_REG_CHG_CNFG_00      0xB7
#define MAX77865_CHG_REG_CHG_CNFG_06      0xBD
#define MAX77865_CHG_REG_CHG_CNFG_11      0xC2
#define MAX77865_CHG_PROTECT_MASK         0x0C
#define MAX77865_CHG_MODE_MASK            0x0F
#define MAX77865_CHG_MODE_BUCK            BIT2
#define MAX77865_CHG_MODE_BOOST           0x08
#define MAX77865_CHG_VBYP_5V              0x16
#define MAX77865_CHG_MODE_OTG_BOOST       0x0A
#define MAX77865_CHG_REG_SAFEOUT_CTRL     0xC6

#define HSI2C_CTL           0x00
#define HSI2C_FIFO_CTL      0x04
#define HSI2C_TRAILIG_CTL   0x08
#define HSI2C_INT_ENABLE    0x20
#define HSI2C_INT_STATUS    0x24
#define HSI2C_TX_DATA       0x34
#define HSI2C_RX_DATA       0x38
#define HSI2C_FIFO_STATUS   0x30
#define HSI2C_CONF          0x40
#define HSI2C_AUTO_CONF     0x44
#define HSI2C_TIMEOUT       0x48
#define HSI2C_MANUAL_CMD    0x4C
#define HSI2C_TRANS_STATUS  0x50
#define HSI2C_TIMING_FS1    0x60
#define HSI2C_TIMING_FS2    0x64
#define HSI2C_TIMING_FS3    0x68
#define HSI2C_TIMING_SLA    0x6C
#define HSI2C_ADDR          0x70

//
// Display.
// exynos8895.dtsi: decon_f@0x12860000 ("samsung,exynos8-decon"),
// dsim@0x12870000. Panel for dreamlte is s6e3ha6_dream1, 1440x2960, MIPI
// command mode (exynos8895-display-lcd.dtsi: s6e3ha6_dream1_ddi).
//
// greatlte: same DECON/DSIM blocks and the same 1440x2960 geometry, but the
// DDI lookup string in the device tree is s6e3ha6_great_a2_s3 / _a3_sa
// (reference/greatlte.dt, dsim lcd_info). Reset stays gpa0-5 and the
// detection pad gpi1-1, both verified against the greatlte DT.
//
#define EXYNOS8895_DECON_F_BASE  0x0000000012860000ULL
#define EXYNOS8895_DSIM_0_BASE   0x0000000012870000ULL

//
// The panel runs in MIPI command mode: decon_f has psr_mode = <2> and
// s6e3ha6_dream1 has mode = <2>. The display driver IC keeps the frame in its
// own memory, so writing to the framebuffer changes nothing on screen until
// DECON is asked to send a new frame. Painting alone leaves sboot's logo up.
//
// Registers from drivers/video/fbdev/exynos/dpu/regs-decon.h.
//
#define EXYNOS_DECON_SHADOW_REG_UPDATE_REQ  0x60
#define EXYNOS_DECON_SHADOW_UPDATE_GLOBAL   BIT31

#define EXYNOS_DECON_HW_SW_TRIG_CONTROL     0x70
#define EXYNOS_DECON_HW_TRIG_EN             BIT0
#define EXYNOS_DECON_HW_TRIG_MASK_DECON     BIT4

#define EXYNOS8895_PANEL_WIDTH   1440
#define EXYNOS8895_PANEL_HEIGHT  2960
#define EXYNOS8895_PANEL_BPP     4      // sboot paints BGRA/XRGB 8888

//
// Bring-up display layout, shared by everything that paints markers: SEC, the
// display driver and the boot manager. It lives here because those three grew
// their own copies of the geometry and promptly disagreed - bands ran off the
// bottom of the panel and over the hex readout, which made the diagnostics
// contradict each other.
//
// Thirty bands of sixty rows end at 1800, leaving the readout clear below.
//
#define EXYNOS8895_BAND_ROWS    60
#define EXYNOS8895_BAND_PIXELS  (EXYNOS8895_PANEL_WIDTH * EXYNOS8895_BAND_ROWS)
#define EXYNOS8895_BAND_BYTES   (EXYNOS8895_BAND_PIXELS * EXYNOS8895_PANEL_BPP)

#define EXYNOS8895_HEX_TOP        1900
#define EXYNOS8895_HEX_ROW_PITCH  90
#define EXYNOS8895_HEX_SCALE      8

//
// DPU DMA channel feeding DECON_F.
//
// exynos8895.dtsi gives decon_f default_idma = <0>, and the dpp0 alias points
// at idma_g0: dpp@0x12851000. reg[0] of that node is the DMA block, which is
// where the buffer address lives - the DECON register block itself does not
// carry it, which is why it cannot be read from 0x12860000.
//
// Register layout from drivers/video/fbdev/exynos/dpu/regs-dpp.h in the
// downstream kernel (mirrored under reference/dpu/).
//
#define EXYNOS8895_IDMA_G0_BASE  0x0000000012851000ULL

#define EXYNOS_IDMA_IN_CON           0x08
#define EXYNOS_IDMA_SRC_SIZE         0x10
#define EXYNOS_IDMA_IMG_SIZE         0x18
#define EXYNOS_IDMA_IN_BASE_ADDR_Y   0x40

// IDMA_IN_CON bits [15:11] select the pixel format.
#define EXYNOS_IDMA_IMG_FORMAT_SHIFT  11
#define EXYNOS_IDMA_IMG_FORMAT_MASK   0x1F

#define EXYNOS_IDMA_FORMAT_ARGB8888  0
#define EXYNOS_IDMA_FORMAT_ABGR8888  1
#define EXYNOS_IDMA_FORMAT_RGBA8888  2
#define EXYNOS_IDMA_FORMAT_BGRA8888  3
#define EXYNOS_IDMA_FORMAT_XRGB8888  4
#define EXYNOS_IDMA_FORMAT_XBGR8888  5
#define EXYNOS_IDMA_FORMAT_RGBX8888  6
#define EXYNOS_IDMA_FORMAT_BGRX8888  7

// IDMA_SRC_SIZE: height in [29:16], width (the buffer's line pitch in pixels)
// in [15:0]. IDMA_IMG_SIZE holds the displayed rectangle in the same shape.
#define EXYNOS_IDMA_SRC_WIDTH(_v)   ((_v) & 0xFFFF)
#define EXYNOS_IDMA_SRC_HEIGHT(_v)  (((_v) >> 16) & 0x3FFF)
#define EXYNOS_IDMA_IMG_WIDTH(_v)   ((_v) & 0x1FFF)
#define EXYNOS_IDMA_IMG_HEIGHT(_v)  (((_v) >> 16) & 0x1FFF)

//
// Persistent RAM log (pstore/ramoops).
//
// This device has no usable debug channel: the UART needs a jig we do not
// have, and the recovery kernel is built without CONFIG_DEVMEM, so /dev/mem
// cannot be opened even after mknod. What it does have is pstore backed by
// ramoops - a small RAM region that survives a warm reset and that the kernel
// republishes as files under /sys/fs/pstore on the next boot. Writing the
// firmware log there turns one reboot into a full log over adb, instead of
// reading coloured bands off the panel.
//
// Geometry read off the running phone, /sys/module/ramoops/parameters:
//
//   mem_address 2449473536 (0x92000000)   mem_size     32768
//   record_size 16384                     pmsg_size    16384
//   console_size 0   ftrace_size 0        ecc          0
//
// pstore-ram carves the region up in a fixed order - dump records, console,
// ftrace, pmsg - advancing by each zone's size. With console and ftrace at
// zero that puts the single dump record at 0x92000000 and pmsg at 0x92004000.
// The firmware writes identical bytes to both, because guessing wrong would
// cost another flash-and-reboot round: whichever zone the kernel publishes,
// the log comes back. It also confirms the split - /sys/fs/pstore already
// carries a 16372-byte pmsg-ramoops-0, which is exactly one zone minus the
// 12-byte header below.
//
// Scratch at the unused end of the fixed6MiB relocation copy; outside allocator.
#define EXYNOS8895_RAM_STAGE_ROOT  0x00000000865FF000ULL

#define EXYNOS8895_RAMLOG_ZONE0      0x0000000092000000ULL  // -> dmesg-ramoops-0
#define EXYNOS8895_RAMLOG_ZONE1      0x0000000092004000ULL  // -> pmsg-ramoops-0
#define EXYNOS8895_RAMLOG_ZONE_SIZE  0x4000

//
// struct persistent_ram_buffer, fs/pstore/ram_core.c: a signature, the write
// cursor, the number of valid bytes, then the data. ecc is 0 above, so there
// is no correction footer and the data runs to the end of the zone.
//
#define EXYNOS8895_RAMLOG_SIG       0x43474244   // 'DBGC', PERSISTENT_RAM_SIG
#define EXYNOS8895_RAMLOG_HDR_SIZE  12
#define EXYNOS8895_RAMLOG_CAPACITY  (EXYNOS8895_RAMLOG_ZONE_SIZE - EXYNOS8895_RAMLOG_HDR_SIZE)

//
// Where sboot drops us.
// Where the firmware runs. Not where sboot puts it: that address changes on
// every boot and ignores the arm64 header's text_offset, so the stub in
// Exynos8895Pkg/Relocate moves the image here before anything else runs. See
// Docs/Debugging.md.
//
// Entry state is otherwise as the boot protocol says: EL1, MMU and caches off,
// x0 pointing at the device tree sboot prepared.
//
#define EXYNOS8895_UEFI_LOAD_ADDRESS  0x0000000086000000ULL

//
// Where the bring-up exception vectors are copied so VBAR_EL1 gets the
// 2048-byte alignment it requires. This sits in the unused tail of the
// firmware image: the volume uses well under a megabyte of its eight, and
// MemoryInitPei reserves the whole image, so nothing allocates over it.
//
#define EXYNOS8895_VECTOR_SCRATCH  0x0000000086700000ULL

#endif // PLATFORM_CONFIG_H_
