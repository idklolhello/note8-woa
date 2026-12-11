// SPDX-License-Identifier: GPL-2.0-only
// Control exchange adapted from the ioss8 WLAN patch 0196 and Linux brcmfmac.

#define DMA_SIZE       0x40000u
#define REPLY_OFFSET   0x1a000u
#define REQUEST_OFFSET 0x1c000u
#define SCRATCH_OFFSET 0x1d000u
#define RINGUPD_OFFSET 0x1e000u
#define GET_VAR        262u
#define REQUEST_ID     0xfffeu
#define REPLY_ID       3u
#define TRANSACTION_ID 1u

static bool
tcm_contains(uint32_t address, uint32_t size, uint32_t ram_end)
{
    return !(address & 3) && address >= WLAN_RAMBASE &&
           size <= ram_end - WLAN_RAMBASE && address <= ram_end - size;
}

#include "WlanScan.h"

/* One PCIe endpoint, with requests serialized by the platform caller. */
static struct wlan_control Control;

static WLAN_STATUS
query_firmware_version(uint32_t shared, uint32_t ram_end)
{
    static const struct {
        uint32_t offset;
        uint16_t count;
        uint16_t stride;
    } common[] = {
        {0x00000, 64,   40}, {0x01000, 1024, 32}, {0x09000, 64,   24},
        {0x0a000, 1024, 24}, {0x10000, 1024, 40},
    };

    struct bcm_core *pcie = core_find(CORE_PCIE2, 0);
    if (pcie == NULL || pcie->revision != 23 || pcie->base != 0x18003000u ||
        !linked() || !tcm_contains(shared, 76, ram_end) ||
        rd(bcm_bar2, shared) != 0x30040007u || (rd(cfg, 4) & 7u) != 2u) {
        return WLAN_UNSUPPORTED;
    }

    uint32_t info = rd(bcm_bar2, shared + 48);
    if (!tcm_contains(info, 60, ram_end)) {
        return WLAN_COMPROMISED_DATA;
    }
    uint32_t rings = rd(bcm_bar2, info);
    uint32_t h2w = rd(bcm_bar2, info + 4), h2r = rd(bcm_bar2, info + 8);
    uint32_t d2w = rd(bcm_bar2, info + 12), d2r = rd(bcm_bar2, info + 16);
    if (rd(bcm_bar2, info + 52) != ((43u << 16) | 40u) ||
        (rd(bcm_bar2, info + 56) & 0xffffu) != 4 || rd(bcm_bar2, shared + 36) != 0 ||
        !tcm_contains(rings, 80, ram_end) ||
        !tcm_contains(h2w, 172, ram_end) || !tcm_contains(h2r, 172, ram_end) ||
        !tcm_contains(d2w, 16, ram_end) || !tcm_contains(d2r, 16, ram_end)) {
        return WLAN_COMPROMISED_DATA;
    }
    for (unsigned i = 0; i < 3; i++) {
        if ((i < 2 && (rd(bcm_bar2, h2w + 4 * i) || rd(bcm_bar2, h2r + 4 * i))) ||
            rd(bcm_bar2, d2w + 4 * i) || rd(bcm_bar2, d2r + 4 * i)) {
            return WLAN_NOT_READY;
        }
    }

    uint32_t phys;
    volatile uint8_t *arena;
    unsigned arena_size = DMA_SIZE;
    unsigned rx_slots = WLAN_RX_COUNT;
    uint32_t d2h_mailbox = rd(bcm_bar2, shared + 44);
    if (ProbeWpa2) {
        unsigned advertised = rd(bcm_bar2, shared + 32) >> 16;
        rx_slots = advertised && advertised < WLAN_WPA2_RX_LIMIT
                 ? advertised : WLAN_WPA2_RX_LIMIT;
    }
    unsigned advertised = rd(bcm_bar2, shared + 32) >> 16;
    rx_slots = advertised && advertised < WLAN_WPA2_RX_LIMIT ? advertised : WLAN_WPA2_RX_LIMIT;
    arena_size = WLAN_RX_START + rx_slots * WLAN_RX_BYTES;
    WLAN_STATUS status = allocate_dma(arena_size, &arena, &phys);
    if (WLAN_ERROR(status)) {
        return status;
    }
    for (unsigned offset = 0; offset < arena_size; offset += 4) {
        *(volatile uint32_t *)(arena + offset) = 0;
    }

    for (unsigned i = 0; i < sizeof(common) / sizeof(common[0]); i++) {
        uint32_t descriptor = rings + i * 16;
        wr(bcm_bar2, descriptor + 8, phys + common[i].offset);
        wr(bcm_bar2, descriptor + 12, 0);
        wr(bcm_bar2, descriptor + 4, common[i].count | ((uint32_t)common[i].stride << 16));
    }
    wr(bcm_bar2, shared + 52, 8);
    wr(bcm_bar2, shared + 56, phys + SCRATCH_OFFSET);
    wr(bcm_bar2, shared + 60, 0);
    wr(bcm_bar2, shared + 64, 1024);
    wr(bcm_bar2, shared + 68, phys + RINGUPD_OFFSET);
    wr(bcm_bar2, shared + 72, 0);

    maintain_dma_cache(arena, arena_size, true);

    bp_wr(pcie->base + 0x4c, 0);
    dbi_wr(4, 6u);
    wr(cfg, 4, 6u);
    status = WLAN_DEVICE_ERROR;
    if ((rd(cfg, 4) & 7u) == 6u) {
        print_hex(L"BCM4361 control DMA base: ", phys);
        bp_wr(pcie->base + 0x144, 1);
        Control = (struct wlan_control){
            .arena = arena, .phys = phys, .pcie_base = pcie->base,
            .h2w = h2w, .h2r = h2r, .d2w = d2w, .d2r = d2r,
            .rx_slots = rx_slots, .scan_id = 0x1233,
            .d2h_mailbox = tcm_contains(d2h_mailbox, 4, ram_end) ? d2h_mailbox : 0,
        };
        WLAN_CHAR version[257];
        uint8_t request[256] = {'v', 'e', 'r', 0};
        unsigned bytes;
        int fw_status;
        status = wlan_ioctl(&Control, GET_VAR, request, sizeof(request), sizeof(request), &bytes, &fw_status);
        if (!WLAN_ERROR(status)) {
            if (fw_status || !bytes) {
                status = WLAN_DEVICE_ERROR;
            } else {
                unsigned i = 0;
                for (; i < bytes && arena[REPLY_OFFSET + i]; i++) {
                    uint8_t c = arena[REPLY_OFFSET + i];
                    version[i] = c >= 32 && c <= 126 ? c : L' ';
                }
                version[i] = 0;
                print(L"BCM4361 GET_VAR ver: ");
                print(version);
                print(L"\r\n");
            }
        }
    }
    if (!WLAN_ERROR(status)) {
        return status;
    }
    if (linked()) {
        wr(cfg, 4, 2);
        print_hex(L"BCM4361 PCI command after control exchange: ", rd(cfg, 4) & 7u);
        print_hex(L"BCM4361 control submit read index: ", rd(bcm_bar2, h2r) & 0xffffu);
        print_hex(L"BCM4361 control completion write index: ", rd(bcm_bar2, d2w) & 0xffffu);
    }
    dbi_wr(4, 2);
    return status;
}
