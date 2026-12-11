// SPDX-License-Identifier: GPL-2.0-only

#define ELBI_PA         0x116a0000UL
#define PCS_PA          0x116c0000UL
#define PHY_PA          0x116d0000UL
#define DBI_PA          0x11700000UL
#define CFG_PA          0x11bff000UL
#define PMU_PA          0x16480000UL
#define SYSREG_FSYS1_PA 0x11420000UL
#define SYSREG_PCIE_OFF 0x1044
#define CMU_FSYS1_PA    0x11400000UL
#define CMU_TOP_PA      0x15a80000UL
#define GPJ1_PA         0x11430000UL    /* pinctrl_fsys1 bank 0: CON DAT PUD DRV */

/* ELBI (Samsung wrapper) */
#define ELBI_IRQ_EN_PULSE               0x00c
#define ELBI_IRQ_EN_LEVEL               0x010
#define ELBI_IRQ_EN_SPECIAL             0x014
#define ELBI_SW_WAKE                    0x018
#define  SW_WAKE_BUS_EN                 (1u << 1)
#define ELBI_APP_LTSSM_ENABLE           0x02c
#define ELBI_IRQ_TOE_EN_PULSE2          0x034
#define ELBI_L1_BUG_FIX_ENABLE          0x038
#define ELBI_RDLH_LINKUP                0x074
#define ELBI_APP_REQ_EXIT_L1_MODE       0x0f4
#define ELBI_LINKDOWN_RST_CTRL_SEL      0x1b8
#define ELBI_SOFT_CORE_RESET            0x1d0
#define ELBI_STATE_HISTORY_CHECK        0x274
#define ELBI_PCS_G_RST                  0x288
#define ELBI_PHY_CMN_RST                0x28c
#define ELBI_MAC_RST                    0x290
#define ELBI_QCH_SEL                    0x2c8

#define PMU_WAKEUP_MASK                 0x610
#define PMU_PCIE_PHY_CONTROL            0x71c
#define SYSREG_PCIE                     0x0
#define SYSREG_PCIE_PHY_CONTROL         0xc
#define PCS_RX_ELECIDLE                 0xec

/* DesignWare port logic */
#define DBI_LINK_CONTROL                0x710
#define DBI_GEN2_CTRL                   0x80c
#define DBI_MISC_CONTROL_1              0x8bc
#define DBI_ATU_VIEWPORT                0x900
#define DBI_ATU_CR1                     0x904
#define DBI_ATU_CR2                     0x908
#define DBI_ATU_LOWER_BASE              0x90c
#define DBI_ATU_UPPER_BASE              0x910
#define DBI_ATU_LIMIT                   0x914
#define DBI_ATU_LOWER_TARGET            0x918
#define DBI_ATU_UPPER_TARGET            0x91c
#define DBI_AUX_CLK_FREQ                0xb40
#define DBI_L1_SUBSTATES                0xb44
#define ATU_TYPE_CFG0                   4

/* Root port memory window from the dreamlte device tree. */
#define PCI_MEMORY_BASE 0x11800000u
#define PCI_MEMORY_LIMIT 0x11bfffffu

#define BCM_BAR0_CPU     0x11b00000u
#define BCM_BAR0_BUS     0x11c00000u
#define BCM_BAR0_SIZE    0x10000u
#define BCM_BAR2_CPU     0x11800000u
#define BCM_BAR2_SIZE    0x300000u
#define BCM_BAR0_WINDOW  0x80
#define SI_ENUM_BASE     0x18000000u
