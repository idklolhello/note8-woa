// SPDX-License-Identifier: GPL-2.0-only
// Chip enumeration and CR4 boot adapted from the ioss8 WLAN patches 0126/0194
// and their upstream Linux brcmfmac sources.

#include "s8_wlan_fw.h"

_Static_assert(s8_wlan_fw_size >= 4 && s8_wlan_fw_size % 4 == 0,
               "BCM4361 firmware must contain whole words");
_Static_assert(s8_wlan_nvram_size >= 4 && s8_wlan_nvram_size % 4 == 0,
               "BCM4361 NVRAM must contain whole words and a size token");

static uint32_t bar0_window = UINT32_MAX;

static void
select_backplane_window(uint32_t address)
{
    uint32_t window = address & ~0xfffu;

    if (window != bar0_window) {
        wr(cfg, BCM_BAR0_WINDOW, window);
        bar0_window = window;
    }
}

static uint32_t
bp_rd(uint32_t address)
{
    select_backplane_window(address);
    return rd(bcm_bar0, address & 0xfffu);
}

static void
bp_wr(uint32_t address, uint32_t value)
{
    select_backplane_window(address);
    wr(bcm_bar0, address & 0xfffu, value);
}

#define BCMA_IOCTL              0x408
#define BCMA_IOCTL_CLK          0x1
#define BCMA_IOCTL_FGC          0x2
#define BCMA_RESET_CTL          0x800
#define CORE_80211              0x812
#define CORE_PCIE2              0x83c
#define CORE_ARM_CR4            0x83e
#define CR4_CPUHALT             0x20
#define D11_PHYCLOCKEN          0x4
#define D11_PHYRESET            0x8
#define WLAN_RAMBASE            0x170000u

struct bcm_core { uint16_t id; uint8_t revision; uint32_t base, wrap; };
static struct bcm_core cores[32];
static unsigned ncores;
static uint32_t erom_end;

/* EROM walk, as brcmf_chip_dmp_erom_scan()/_get_regaddr() */
static uint32_t
erom_desc(uint32_t *a, uint8_t *type)
{
    uint32_t v = 0xf;
    if (*a < erom_end) {
        v = bp_rd(*a);
        *a += 4;
    }
    if (type) {
        *type = v & 0xf;
        if ((*type & ~0x8u) == 0x5) {
            *type = 0x5;
        }
    }
    return v;
}

static int
erom_regaddr(uint32_t *a, uint32_t *base, uint32_t *wrap)
{
    uint8_t d, wtype;
    uint32_t v;
    *base = *wrap = 0;
    v = erom_desc(a, &d);
    if (d == 0x3) {                 /* master port */
        wtype = 3;
    } else if (d == 0x5) {
        *a -= 4;
        wtype = 2;
    } else {
        *a -= 4;
        return -1;
    }
    do {
        do {
            v = erom_desc(a, &d);
            if (d == 0xf) {
                *a -= 4;
                return -1;
            }
        } while (d != 0x5 && d != 0x1);
        if (d == 0x1) {
            *a -= 4;
            return 0;
        }
        if (v & 0x8) {
            erom_desc(a, NULL);
        }
        uint32_t sz = (v >> 4) & 3;
        if (sz == 3) {
            uint32_t szd = erom_desc(a, NULL);
            if (szd & 0x8) {
                erom_desc(a, NULL);
            }
        }
        if (sz != 0 && sz != 1) {
            continue;
        }
        uint32_t st = (v >> 6) & 3;
        if (*base == 0 && st == 0) {
            *base = v & 0xfffff000u;
        }
        if (*wrap == 0 && st == wtype) {
            *wrap = v & 0xfffff000u;
        }
    } while (*base == 0 || *wrap == 0);
    return 0;
}

static void
erom_scan(void)
{
    uint32_t a = bp_rd(SI_ENUM_BASE + 0xfc);
    uint8_t d = 0;
    ncores = 0;
    if ((a & 3) || a < SI_ENUM_BASE || a > 0x181fe000u) {
        return;
    }
    erom_end = a + 0x1000;
    for (int guard = 0; d != 0xf && guard < 2000 && ncores < 32; guard++) {
        uint32_t v = erom_desc(&a, &d);
        if (!(v & 1) || d != 0x1) {
            continue;
        }
        uint16_t id = (v >> 8) & 0xfff;
        v = erom_desc(&a, &d);
        if ((v & 0xf) != 0x1) {
            break;
        }
        uint8_t nmw = (v >> 14) & 0x1f, nsw = (v >> 19) & 0x1f;
        if (nmw + nsw == 0 && id != 0x827 && id != 0x840) {     /* PMU, GCI */
            continue;
        }
        uint32_t base, wrap;
        if (erom_regaddr(&a, &base, &wrap) != 0) {
            continue;
        }
        cores[ncores++] = (struct bcm_core){ id, (uint8_t)(v >> 24), base, wrap };
    }
}

static struct bcm_core *
core_find(uint16_t id, unsigned n)
{
    for (unsigned i = 0; i < ncores; i++) {
        if (cores[i].id == id && n-- == 0) {
            return &cores[i];
        }
    }
    return NULL;
}

static bool
core_disable(struct bcm_core *c, uint32_t prereset, uint32_t reset)
{
    if (!(bp_rd(c->wrap + BCMA_RESET_CTL) & 1)) {
        bp_wr(c->wrap + BCMA_IOCTL, prereset | BCMA_IOCTL_FGC | BCMA_IOCTL_CLK);
        (void)bp_rd(c->wrap + BCMA_IOCTL);
        bp_wr(c->wrap + BCMA_RESET_CTL, 1);
        delay(20);
        for (int i = 0; i < 300 && bp_rd(c->wrap + BCMA_RESET_CTL) != 1; i++) {
            delay(1);
        }
    }
    if (!(bp_rd(c->wrap + BCMA_RESET_CTL) & 1)) {
        return false;
    }
    bp_wr(c->wrap + BCMA_IOCTL, reset | BCMA_IOCTL_FGC | BCMA_IOCTL_CLK);
    (void)bp_rd(c->wrap + BCMA_IOCTL);
    return true;
}

static bool
core_reset(struct bcm_core *c, uint32_t prereset, uint32_t reset, uint32_t postreset)
{
    if (!core_disable(c, prereset, reset)) {
        return false;
    }
    for (int i = 0; i < 50 && (bp_rd(c->wrap + BCMA_RESET_CTL) & 1); i++) {
        bp_wr(c->wrap + BCMA_RESET_CTL, 0);
        delay(50);
    }
    if (bp_rd(c->wrap + BCMA_RESET_CTL) & 1) {
        return false;
    }
    bp_wr(c->wrap + BCMA_IOCTL, postreset | BCMA_IOCTL_CLK);
    (void)bp_rd(c->wrap + BCMA_IOCTL);
    return true;
}

static bool
valid_core_address(uint32_t address)
{
    return (address & 0xfff) == 0 &&
           address >= SI_ENUM_BASE && address < 0x18200000u;
}

static uint32_t
le32(const unsigned char *data)
{
    return (uint32_t)data[0] | ((uint32_t)data[1] << 8) |
           ((uint32_t)data[2] << 16) | ((uint32_t)data[3] << 24);
}

static bool
copy_to_tcm(uint32_t offset, const unsigned char *data, uint32_t length)
{
    for (uint32_t pos = 0; pos < length; pos += 4) {
        *(volatile uint32_t *)(bcm_bar2 + offset + pos) = le32(data + pos);
    }
    __asm__ volatile ("dsb sy" ::: "memory");

    for (uint32_t pos = 0; pos < length; pos += 4) {
        if (rd(bcm_bar2, offset + pos) != le32(data + pos)) {
            return false;
        }
    }
    return true;
}

#ifdef WLAN_CONTROL_TEST
#include "Msgbuf.h"
#endif

static WLAN_STATUS
start_bcm_firmware(void)
{
    struct bcm_core *cr4;
    struct bcm_core *d11;
    uint32_t chip;
    uint32_t ram_size = 0;
    uint32_t chip_ram_end;
    uint32_t shared;
    uint32_t flags;

    if (!enable_atu_window(1, 0, BCM_BAR2_CPU,
                           BCM_BAR2_CPU + BCM_BAR2_SIZE - 1, BCM_BAR2_CPU) ||
        !enable_atu_window(2, 0, BCM_BAR0_CPU,
                           BCM_BAR0_CPU + BCM_BAR0_SIZE - 1, BCM_BAR0_BUS)) {
        print(L"BCM4361 memory windows did not enable.\r\n");
        return WLAN_TIMEOUT;
    }
    wr(cfg, 0x04, 0);
    wr(cfg, 0x10, BCM_BAR0_BUS);
    wr(cfg, 0x14, 0);
    wr(cfg, 0x18, BCM_BAR2_CPU);
    wr(cfg, 0x1c, 0);
    wr(cfg, 0x04, 0x0002);  /* Memory decoding, endpoint bus mastering off. */
    if ((rd(cfg, 0x04) & 0x0006) != 0x0002 ||
        (rd(cfg, 0x10) & ~0xfu) != BCM_BAR0_BUS ||
        (rd(cfg, 0x18) & ~0xfu) != BCM_BAR2_CPU) {
        print(L"BCM4361 BAR readback failed.\r\n");
        return WLAN_DEVICE_ERROR;
    }
    chip = bp_rd(SI_ENUM_BASE);
    print_hex(L"BCM4361 ChipCommon ID: ", chip);
    if ((chip & 0x000fffff) != 0x00034361) {
        return WLAN_UNSUPPORTED;
    }

    erom_scan();
    cr4 = core_find(CORE_ARM_CR4, 0);
    if (cr4 == NULL || !valid_core_address(cr4->base) || !valid_core_address(cr4->wrap)) {
        print(L"BCM4361 CR4 core missing.\r\n");
        return WLAN_DEVICE_ERROR;
    }
    uint32_t halt = bp_rd(cr4->wrap + BCMA_IOCTL) & CR4_CPUHALT;
    if (!core_reset(cr4, halt, CR4_CPUHALT, CR4_CPUHALT)) {
        print(L"BCM4361 CR4 halt failed.\r\n");
        return WLAN_DEVICE_ERROR;
    }
    for (unsigned i = 0; (d11 = core_find(CORE_80211, i)) != NULL; i++) {
        if (!valid_core_address(d11->wrap) ||
            !core_disable(d11, D11_PHYRESET | D11_PHYCLOCKEN, D11_PHYCLOCKEN)) {
            print(L"BCM4361 D11 reset failed.\r\n");
            return WLAN_DEVICE_ERROR;
        }
    }

    uint32_t capabilities = bp_rd(cr4->base + 4);
    uint32_t banks = (capabilities & 0xf) + ((capabilities >> 4) & 0xf);
    for (uint32_t bank = 0; bank < banks; bank++) {
        bp_wr(cr4->base + 0x40, bank);
        uint32_t info = bp_rd(cr4->base + 0x44);
        ram_size += ((info & 0x7f) + 1) * ((info & 0x200) ? 1024 : 8192);
    }
    print_hex(L"BCM4361 TCM bytes: ", ram_size);
    if (ram_size > BCM_BAR2_SIZE - WLAN_RAMBASE ||
        ram_size < s8_wlan_fw_size + s8_wlan_nvram_size) {
        return WLAN_BAD_BUFFER_SIZE;
    }
    chip_ram_end = WLAN_RAMBASE + ram_size;
    if (!copy_to_tcm(WLAN_RAMBASE, s8_wlan_fw, s8_wlan_fw_size) ||
        !copy_to_tcm(chip_ram_end - s8_wlan_nvram_size, s8_wlan_nvram, s8_wlan_nvram_size)) {
        print(L"BCM4361 TCM readback mismatch.\r\n");
        return WLAN_DEVICE_ERROR;
    }

    print(L"BCM4361 TCM readback verified.\r\n");
    uint32_t token = rd(bcm_bar2, chip_ram_end - 4);
    wr(bcm_bar2, 0, le32(s8_wlan_fw));
    if (!core_reset(cr4, CR4_CPUHALT, 0, 0)) {
        print(L"BCM4361 CR4 release failed.\r\n");
        return WLAN_DEVICE_ERROR;
    }
    for (unsigned attempt = 0; attempt < 100; attempt++) {
        delay(50000);
        shared = rd(bcm_bar2, chip_ram_end - 4);
        if (shared != token && !(shared & 3) &&
            shared >= WLAN_RAMBASE && shared <= chip_ram_end - 4) {
            flags = rd(bcm_bar2, shared);
            print_hex(L"BCM4361 firmware shared RAM: ", shared);
            print_hex(L"BCM4361 firmware flags: ", flags);
#ifdef WLAN_CONTROL_TEST
            return query_firmware_version(shared, chip_ram_end);
#else
            return (flags & 0xff) == 7 ? WLAN_SUCCESS : WLAN_UNSUPPORTED;
#endif
        }
    }
    print(L"BCM4361 firmware startup timed out.\r\n");
    return WLAN_TIMEOUT;
}
