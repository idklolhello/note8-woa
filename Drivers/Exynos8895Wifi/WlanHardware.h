// SPDX-License-Identifier: GPL-2.0-only
// Shared Exynos 8895 PCIe channel 0 and BCM4361 diagnostic.
// Link sequence adapted from Floppikrob/ios-galaxy-s8 patch 0126,
// LinuxS8 and Samsung's downstream Exynos PCIe driver.

static void
set(volatile uint8_t *base, uint32_t offset, uint32_t clear, uint32_t bits)
{
    wr(base, offset, (rd(base, offset) & ~clear) | bits);
}

/* ---- PHY tables, vendor pci-exynos8895_cal.c, 26 MHz Gen1 ---- */
static const uint8_t cmn_config_val[48] = {
	0x01, 0xE1, 0x05, 0x00, 0x88, 0x88, 0x88, 0x04, 0x31, 0x45, 0x65, 0x24, 0x33, 0x08, 0xA4, 0xFC,
	0xC6, 0x05, 0xE6, 0x80, 0x00, 0x00, 0x00, 0x00, 0x60, 0x11, 0x00, 0x90, 0x10, 0x04, 0x4E, 0x8E,
	0xC0, 0xFF, 0x9B, 0x52, 0x22, 0x73, 0x47, 0x8C, 0x40, 0x00, 0x22, 0xFF, 0xFF, 0xFF, 0x00, 0x80,
};
static const uint8_t trsv_config_val[156] = {
	0x31, 0x40, 0x37, 0x99, 0x85, 0x00, 0xC0, 0xFF, 0xFF, 0x3F, 0x8C, 0xC8, 0x02, 0x01, 0x88, 0x80,
	0x06, 0x90, 0x68, 0x66, 0x09, 0x31, 0x42, 0x44, 0xC6, 0x18, 0x03, 0x33, 0x58, 0xE7, 0x20, 0x22,
	0x80, 0x38, 0x05, 0x85, 0x00, 0x00, 0x00, 0x7E, 0x00, 0x00, 0x55, 0x15, 0xAC, 0xAA, 0x3E, 0x00,
	0x00, 0x00, 0x00, 0x3F, 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x40, 0x05, 0x85, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x81, 0x40, 0x37, 0x99, 0x85, 0x00, 0xC0, 0xFF, 0xFF, 0x3F, 0x8C, 0xC8, 0x02, 0x01, 0x88, 0x80,
	0x06, 0x90, 0x68, 0x66, 0x09, 0x31, 0x42, 0x44, 0xC6, 0x18, 0x03, 0x33, 0x58, 0xE7, 0x20, 0x22,
	0x80, 0x38, 0x05, 0x85, 0x00, 0x00, 0x00, 0x7E, 0x00, 0x00, 0x55, 0x15, 0xAC, 0xAA, 0x3E, 0x00,
	0x00, 0x00, 0x00, 0x3F, 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x40, 0x05, 0x85, 0xFF, 0x00,
};

static bool
linked(void)
{
    uint32_t st = rd(elbi, ELBI_RDLH_LINKUP) & 0x1f;
    return st >= 0x0d && st <= 0x14;
}

static void
rx_elecidle(bool ignore)
{
    set(pcs, PCS_RX_ELECIDLE, 1u << 3, ignore ? 1u << 3 : 0);
}

/* Before the link is up, DBI is read with the rx elecidle check off. */
static uint32_t
dbi_rd(uint32_t o)
{
    bool l = linked();
    if (!l) {
        rx_elecidle(true);
    }
    uint32_t v = rd(dbi, o);
    if (!l) {
        rx_elecidle(false);
    }
    return v;
}

static void
dbi_wr(uint32_t o, uint32_t v)
{
    bool l = linked();
    if (!l) {
        rx_elecidle(true);
    }
    wr(dbi, o, v);
    if (!l) {
        rx_elecidle(false);
    }
}

static void
dbi_wr16(uint32_t o, uint16_t v)
{
    uint32_t w = dbi_rd(o & ~3u);
    unsigned sh = (o & 2) * 8;
    dbi_wr(o & ~3u, (w & ~(0xffffu << sh)) | ((uint32_t)v << sh));
}

static void
dbi_ro_wr(bool en)
{
    uint32_t v = dbi_rd(DBI_MISC_CONTROL_1);
    dbi_wr(DBI_MISC_CONTROL_1, en ? (v | 1) : (v & ~1u));
}

static unsigned
dbi_find_cap(unsigned id)
{
    unsigned p = dbi_rd(0x34) & 0xfc;
    for (int n = 0; p >= 0x40 && n < 48; n++) {
        uint32_t h = dbi_rd(p);
        if ((h & 0xff) == id) {
            return p;
        }
        p = (h >> 8) & 0xfc;
    }
    return 0;
}

static bool
enable_atu_window(uint32_t index, uint32_t type, uint32_t base,
                  uint32_t limit, uint32_t target)
{
    dbi_wr(DBI_ATU_VIEWPORT, index);
    dbi_wr(DBI_ATU_CR2, 0);
    dbi_wr(DBI_ATU_LOWER_BASE, base);
    dbi_wr(DBI_ATU_UPPER_BASE, 0);
    dbi_wr(DBI_ATU_LIMIT, limit);
    dbi_wr(DBI_ATU_LOWER_TARGET, target);
    dbi_wr(DBI_ATU_UPPER_TARGET, 0);
    dbi_wr(DBI_ATU_CR1, type);
    dbi_wr(DBI_ATU_CR2, 1u << 31);
    for (int i = 0; i < 50; i++) {
        if (dbi_rd(DBI_ATU_CR2) & (1u << 31)) {
            return true;
        }
        delay(10);
    }
    return false;
}

#ifdef WLAN_FIRMWARE_TEST
#include "Bcm4361.h"
#endif

static void
phy_tables(void)
{
    for (unsigned i = 0; i < sizeof(cmn_config_val); i++) {
        wr(phy, i * 4, cmn_config_val[i]);
    }
    for (unsigned i = 0; i < sizeof(trsv_config_val); i++) {
        wr(phy, (0x30 + i) * 4, trsv_config_val[i]);
    }
}

static void
phy_config(void)
{
    volatile uint8_t *sr = sysreg + SYSREG_PCIE_OFF;
    uint32_t v;

    set(sr, SYSREG_PCIE, 1u << 1, 0);
    v = rd(sr, SYSREG_PCIE_PHY_CONTROL);
    v &= ~(0xf0u | 0x3cu | 0x2u);
    v |= 0x3u << 2;
    wr(sr, SYSREG_PCIE_PHY_CONTROL, v);

    wr(elbi, ELBI_MAC_RST, 0);
    delay(10);
    wr(elbi, ELBI_PHY_CMN_RST, 0);
    delay(10);
    wr(elbi, ELBI_PCS_G_RST, 1);
    delay(10);
    wr(elbi, ELBI_PCS_G_RST, 0);
    delay(10);
    wr(elbi, ELBI_PCS_G_RST, 1);
    delay(10);

    phy_tables();
    wr(phy, 0x5c * 4, 0x14);                /* tx amplitude */
    wr(pcs, 0xf8, 0x70);                    /* tx latency, refclk out */
    wr(pcs, 0x100, 0x87);
    wr(pcs, 0x104, 0x50);
    set(pcs, 0xc, 1u << 1, 1u << 4);        /* PRGM_TIMEOUT_L1SS_VAL */

    wr(elbi, ELBI_MAC_RST, 1);
    delay(10);
    wr(elbi, ELBI_PHY_CMN_RST, 1);
    delay(10);
    phy_tables();                           /* the vendor writes them again */
}

static void
perst(bool assert)
{
    set(gpj1, 0x4, 1u << 2, assert ? 0 : 1u << 2);     /* active low */
}

static void
link_bringup(void)
{
    rx_elecidle(true);
    wr(elbi, ELBI_SOFT_CORE_RESET, 0);
    delay(20);
    wr(elbi, ELBI_SOFT_CORE_RESET, 1);
    perst(false);
    delay(20000);
    set(elbi, ELBI_APP_REQ_EXIT_L1_MODE, 0, (1u << 0) | (1u << 4));
    wr(elbi, ELBI_LINKDOWN_RST_CTRL_SEL, 1u << 1);
    set(elbi, ELBI_QCH_SEL, 0xfffu, 0);
    phy_config();
    set(elbi, ELBI_SW_WAKE, SW_WAKE_BUS_EN, 0);
    wr(elbi, ELBI_L1_BUG_FIX_ENABLE, 1);
    wr(elbi, ELBI_IRQ_EN_PULSE, 0);
    wr(elbi, ELBI_IRQ_TOE_EN_PULSE2, 0);
    wr(elbi, ELBI_IRQ_EN_LEVEL, 0);
    wr(elbi, ELBI_IRQ_EN_SPECIAL, 0);
}

/* The parts of dw_pcie_setup_rc() this root complex needs, then exynos_pcie_setup_rc(). */
static void
setup_rc(void)
{
    unsigned exp, pm;
    uint32_t v;

    dbi_ro_wr(true);
    v = dbi_rd(DBI_LINK_CONTROL);
    v = (v & ~(0x3fu << 16)) | (0x1u << 16);        /* x1 */
    dbi_wr(DBI_LINK_CONTROL, v);
    v = dbi_rd(DBI_GEN2_CTRL);
    v = (v & ~(0x1fu << 8)) | (0x1u << 8);
    dbi_wr(DBI_GEN2_CTRL, v);
    dbi_wr(0x10, 0);                                /* RC BAR0/1 */
    dbi_wr(0x14, 0);
    dbi_wr(0x3c, (dbi_rd(0x3c) & 0xffff00ffu) | 0x100);     /* INTA */
    dbi_wr(0x18, 0x00ff0100u);                      /* primary 0, secondary 1, subordinate ff */
    dbi_wr(0x20, ((PCI_MEMORY_BASE >> 16) & 0xfff0u) | (PCI_MEMORY_LIMIT & 0xfff00000u));
    dbi_wr(0x24, 0x0000fff0u);                      /* no prefetchable window */
    dbi_wr(0x28, 0);
    dbi_wr(0x2c, 0);
    dbi_wr(0x1c, (dbi_rd(0x1c) & 0xffff0000u) | 0x00f0u);   /* no I/O window */
    dbi_wr16(0x08 + 2, 0x0604);                     /* class: PCI bridge */
    dbi_wr16(0x00, 0x144d);                         /* Samsung */
    dbi_wr16(0x02, 0xecec);

    exp = dbi_find_cap(0x10);
    pm = dbi_find_cap(0x01);
    if (exp) {
        v = dbi_rd(exp + 0x0c);                 /* LNKCAP */
        v &= ~((0x7u << 15) | (0x3fu << 4) | 0xfu);
        v |= (0x7u << 15) | (0x1u << 4) | 0x2u;
        dbi_wr(exp + 0x0c, v);
        v = dbi_rd(exp + 0x30);                 /* LNKCTL2: 2.5 GT/s */
        dbi_wr(exp + 0x30, (v & ~0xfu) | 0x1u);
    }
    dbi_wr(DBI_AUX_CLK_FREQ, 0x1a);
    dbi_wr(DBI_L1_SUBSTATES, 0xea);
    if (pm) {
        dbi_wr(pm + 0x4, 0);
    }
    dbi_wr(0x04, 0x0002u);   /* memory decode only */
    dbi_ro_wr(false);

    set(sysreg + SYSREG_PCIE_OFF, SYSREG_PCIE_PHY_CONTROL, (1u << 16) | (1u << 14) | (1u << 12),
        (1u << 14) | (1u << 12));
    print_hex(L"Root port PCIe capability: ", exp);
}

static void
step_power(void)
{
    static const uint32_t gates[] = { 0x2000, 0x203c, 0x2044, 0x2048, 0x2050, 0x2058, 0x205c };
    set(cmu_top, 0x2078, 0, 1u << 21);
    for (unsigned i = 0; i < sizeof(gates) / sizeof(gates[0]); i++) {
        set(cmu_fsys1, gates[i], 0, 1u << 21);
    }
    print_hex(L"FSYS1 DBI clock gate: ", rd(cmu_fsys1, 0x203c));

    /* gpj1-0 CLKREQ function 2; gpj1-2 PERST# output, asserted; gpj1-3 WLAN_REG_ON output */
    perst(true);
    set(gpj1, 0x0, 0xf | (0xf << 8) | (0xf << 12), 0x2 | (0x1 << 8) | (0x1 << 12));
    set(gpj1, 0x4, 1u << 3, 1u << 3);
    print_hex(L"GPJ1 data after WLAN power-on: ", rd(gpj1, 4));
    delay(100000);

    set(pmu, PMU_WAKEUP_MASK, 1u << 5, 0);
    set(pmu, PMU_PCIE_PHY_CONTROL, 0, 1u << 0);
    wr(phy, 0x20 * 4, 0xc0);                /* phy all power down clear, ch0 */
    wr(phy, 0xa7 * 4, 0x7e);
    set(elbi, ELBI_STATE_HISTORY_CHECK, 0, 1u << 0);
    print_hex(L"PMU PCIe PHY control: ", rd(pmu, PMU_PCIE_PHY_CONTROL));
}

static WLAN_STATUS
step_link(void)
{
    for (unsigned attempt = 0; attempt < 10; attempt++) {
        perst(true);
        wr(elbi, ELBI_APP_LTSSM_ENABLE, 0);
        delay(10000);
        link_bringup();
        setup_rc();
        rx_elecidle(false);
        wr(elbi, ELBI_APP_LTSSM_ENABLE, 1);
        for (int i = 0; i < 200; i++) {
            if (linked()) {
                print_hex(L"PCIe link up, LTSSM: ", rd(elbi, ELBI_RDLH_LINKUP));
                return WLAN_SUCCESS;
            }
            delay(100);
        }
        print_hex(L"PCIe link attempt timed out, LTSSM: ", rd(elbi, ELBI_RDLH_LINKUP));
    }
    return WLAN_TIMEOUT;
}

static WLAN_STATUS
start_wlan_hardware(void)
{
    WLAN_STATUS status;
    uint32_t id;

    step_power();
    status = step_link();
    if (!WLAN_ERROR(status)) {
        delay(100000);
        /* Map bus 1, device 0, function 0 through the config aperture. */
        if (enable_atu_window(0, ATU_TYPE_CFG0, CFG_PA, CFG_PA + 0xfff, 1u << 24) &&
            linked()) {
            id = rd(cfg, 0);
            print_hex(L"Endpoint vendor/device: ", id);
            if (id == 0x441f14e4u) {
                print_hex(L"Endpoint class/revision: ", rd(cfg, 8));
                print_hex(L"Endpoint PCI command: ", rd(cfg, 4) & 0xffff);
#ifdef WLAN_FIRMWARE_TEST
                status = start_bcm_firmware();
#endif
            } else {
                status = WLAN_NOT_FOUND;
            }
        } else {
            print(L"PCIe configuration window or link is unavailable.\r\n");
            status = WLAN_TIMEOUT;
        }
    }
    return status;
}

static void
stop_wlan_hardware(void)
{
    if (linked()) {
        wr(cfg, 4, 0);
    }
    dbi_wr(4, 0);
    for (uint32_t window = 0; window <= 2; window++) {
        dbi_wr(DBI_ATU_VIEWPORT, window);
        dbi_wr(DBI_ATU_CR2, 0);
    }

    wr(elbi, ELBI_APP_LTSSM_ENABLE, 0);
    perst(true);
    set(gpj1, 4, 1u << 3, 0);
}
