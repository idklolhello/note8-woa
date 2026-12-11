// SPDX-License-Identifier: GPL-2.0-only
// BCM4361 packet-path diagnostic adapted from ioss8 patch 0199 and brcmfmac.

#define WLAN_FLOW 0x38000u
#define WLAN_TX_PAYLOAD 0x3e000u
#define WLAN_RX_START 0x40000u
#define WLAN_RX_COUNT 32u
#define WLAN_WPA2_RX_LIMIT 255u
#define WLAN_RX_BYTES 2048u
#define WLAN_RX_ID 64u
#define WLAN_TX_ID 1u

static unsigned
wlan_be16(const volatile uint8_t *p)
{
    return (unsigned)p[0] << 8 | p[1];
}

static void
wlan_put_be16(uint8_t *p, unsigned value)
{
    p[0] = value >> 8;
    p[1] = value & 255;
}

static unsigned
wlan_dhcp_discover(uint8_t frame[342], const uint8_t mac[6], const uint8_t xid[4])
{
    const unsigned ip = 14, udp = 34, bootp = 42;
    memset(frame, 0, 342);
    memset(frame, 0xff, 6);
    copy_bytes(frame + 6, mac, 6);
    wlan_put_be16(frame + 12, 0x0800);
    frame[ip] = 0x45;
    wlan_put_be16(frame + ip + 2, 328);
    frame[ip + 8] = 64;
    frame[ip + 9] = 17;
    memset(frame + ip + 16, 0xff, 4);
    unsigned sum = 0;
    for (unsigned at = ip; at < udp; at += 2)
        sum += wlan_be16(frame + at);
    while (sum >> 16)
        sum = (sum & 0xffffu) + (sum >> 16);
    wlan_put_be16(frame + ip + 10, ~sum);
    wlan_put_be16(frame + udp, 68);
    wlan_put_be16(frame + udp + 2, 67);
    wlan_put_be16(frame + udp + 4, 308);
    frame[bootp] = 1;
    frame[bootp + 1] = 1;
    frame[bootp + 2] = 6;
    copy_bytes(frame + bootp + 4, xid, 4);
    frame[bootp + 10] = 0x80;
    copy_bytes(frame + bootp + 28, mac, 6);
    static const uint8_t options[] = {99, 130, 83, 99, 53, 1, 1, 55, 3, 1, 3, 6, 255};
    copy_bytes(frame + bootp + 236, options, sizeof(options));
    return 342;
}

static bool
wlan_dhcp_reply(const volatile uint8_t *frame, unsigned bytes, const uint8_t mac[6],
                const uint8_t xid[4], unsigned message, uint8_t address[4], uint8_t server[4])
{
    if (bytes < 14 + 20 + 8 + 244 || wlan_be16(frame + 12) != 0x0800 ||
        frame[14] >> 4 != 4 || frame[23] != 17 || (wlan_be16(frame + 20) & 0x3fffu))
        return false;
    unsigned ip_header = (frame[14] & 15) * 4;
    unsigned ip_length = wlan_be16(frame + 16);
    if (ip_header < 20 || ip_length > bytes - 14 || ip_length < ip_header + 8 + 244)
        return false;
    const volatile uint8_t *udp = frame + 14 + ip_header;
    unsigned udp_length = wlan_be16(udp + 4);
    if (wlan_be16(udp) != 67 || wlan_be16(udp + 2) != 68 ||
        udp_length < 252 || udp_length > ip_length - ip_header)
        return false;
    const volatile uint8_t *bootp = udp + 8;
    if (bootp[0] != 2 || bootp[1] != 1 || bootp[2] != 6 ||
        !(bootp[16] | bootp[17] | bootp[18] | bootp[19]) ||
        wlan_read_be32(bootp + 236) != 0x63825363u)
        return false;
    for (unsigned i = 0; i < 4; i++)
        if (bootp[4+i] != xid[i])
            return false;
    for (unsigned i = 0; i < 6; i++)
        if (bootp[28+i] != mac[i])
            return false;
    unsigned found_message = 0;
    uint8_t server_id[4] = {0};
    for (unsigned i = 240; i < udp_length - 8;) {
        unsigned code = bootp[i++];
        if (code == 255)
            break;
        if (!code)
            continue;
        if (i == udp_length - 8)
            break;
        unsigned length = bootp[i++];
        if (length > udp_length - 8 - i)
            break;
        if (code == 53 && length == 1) {
            found_message = bootp[i];
        } else if (code == 54 && length == 4) {
            for (unsigned byte = 0; byte < 4; byte++) {
                server_id[byte] = bootp[i + byte];
            }
        }
        i += length;
    }
    if (found_message != message || !(server_id[0] | server_id[1] | server_id[2] | server_id[3])) {
        return false;
    }
    for (unsigned i = 0; i < 4; i++) {
        address[i] = bootp[16 + i];
        server[i] = server_id[i];
    }
    return true;
}

static bool
wlan_dhcp_offer(const volatile uint8_t *frame, unsigned bytes,
                const uint8_t mac[6], const uint8_t xid[4])
{
    uint8_t address[4], server[4];
    return wlan_dhcp_reply(frame, bytes, mac, xid, 2, address, server);
}

static void
wlan_capture_dhcp(struct wlan_control *ctl, const volatile uint8_t *frame, unsigned bytes)
{
    if (ctl->dhcp_expect == 0 || ctl->dhcp_reply_received) {
        return;
    }
    uint8_t address[4], server[4];
    if (!wlan_dhcp_reply(frame, bytes, ctl->dhcp_mac, ctl->dhcp_xid, ctl->dhcp_expect,
                         address, server)) {
        return;
    }
    if (ctl->dhcp_expect == 2) {
        copy_bytes(ctl->dhcp_address, address, sizeof(address));
        copy_bytes(ctl->dhcp_server, server, sizeof(server));
    } else if (RtlCompareMemory(ctl->dhcp_address, address, sizeof(address)) != sizeof(address) ||
               RtlCompareMemory(ctl->dhcp_server, server, sizeof(server)) != sizeof(server)) {
        return;
    }
    ctl->dhcp_reply_received = true;
}

static void
wlan_write_rx_buffer(struct wlan_control *ctl, unsigned slot, unsigned id)
{
    unsigned at = 0x1000 + slot * 32;
    wr(ctl->arena, at, 0x11);
    wr(ctl->arena, at + 4, WLAN_RX_ID + id);
    wr(ctl->arena, at + 8, WLAN_RX_BYTES << 16);
    wr(ctl->arena, at + 24, ctl->phys + WLAN_RX_START + WLAN_RX_BYTES * id);
    maintain_dma_cache(ctl->arena + at, 32, true);
}

static WLAN_STATUS
wlan_post_rx(struct wlan_control *ctl)
{
    if (read_tcm(ctl->h2w + 4) || read_tcm(ctl->h2r + 4)) {
        return WLAN_NOT_READY;
    }
    for (unsigned i = 0; i < ctl->rx_slots; i++) {
        wlan_write_rx_buffer(ctl, i, i);
    }
    ctl->rx_post = ctl->rx_slots;
    write_tcm(ctl->h2w + 4, ctl->rx_slots);
    bp_wr(ctl->pcie_base + WLAN_DB0, 1);
    return WLAN_SUCCESS;
}

static WLAN_STATUS
poll_wpa2_receive(struct wlan_control *ctl)
{
    WLAN_STATUS status = post_event_buffers(ctl);
    if (WLAN_ERROR(status)) {
        return status;
    }
    unsigned at;
    int type;
    while ((type = wlan_completion(ctl, &at)) > 0) {
        if (type == 0x0e) {
            wlan_scan_event(ctl, rd(ctl->arena, at + 4), rd(ctl->arena, at + 12) & 0xffffu);
        }
        wlan_release_completion(ctl, at);
    }
    if (type < 0) {
        return WLAN_COMPROMISED_DATA;
    }
    unsigned producer = read_tcm(ctl->d2w + 8) & 0xffffu;
    if (producer >= 1024) {
        return WLAN_COMPROMISED_DATA;
    }
    bool repost = false;
    while (ctl->rx_index != producer) {
        at = 0x10000 + ctl->rx_index * 40;
        maintain_dma_cache(ctl->arena + at, 40, false);
        if ((rd(ctl->arena, at) & 0xffu) != 0x12) {
            break;
        }
        unsigned id = rd(ctl->arena, at + 4);
        unsigned bytes = rd(ctl->arena, at + 12) >> 16;
        unsigned offset = rd(ctl->arena, at + 16) & 0xffffu;
        if (id < WLAN_RX_ID || id >= WLAN_RX_ID + ctl->rx_slots ||
            offset > WLAN_RX_BYTES || bytes > WLAN_RX_BYTES - offset) {
            return WLAN_COMPROMISED_DATA;
        }
        volatile uint8_t *frame = ctl->arena + WLAN_RX_START +
            (id - WLAN_RX_ID) * WLAN_RX_BYTES + offset;
        maintain_dma_cache(frame, bytes, false);
        if (ctl->rx_callback != NULL && bytes >= 14) {
            uint8_t copy[WLAN_RX_BYTES];
            for (unsigned i = 0; i < bytes; i++) {
                copy[i] = frame[i];
            }
            ctl->rx_callback(ctl->rx_context, copy, bytes);
        }
        unsigned next = (ctl->rx_post + 1) % 1024;
        if (next == (read_tcm(ctl->h2r + 4) & 0xffffu)) {
            return WLAN_DEVICE_ERROR;
        }
        wlan_write_rx_buffer(ctl, ctl->rx_post, id - WLAN_RX_ID);
        ctl->rx_post = next;
        repost = true;
        ctl->rx_packets++;
        ctl->rx_index = (ctl->rx_index + 1) % 1024;
        write_tcm(ctl->d2r + 8, ctl->rx_index);
    }
    if (repost) {
        write_tcm(ctl->h2w + 4, ctl->rx_post);
        bp_wr(ctl->pcie_base + WLAN_DB0, 1);
    }
    return WLAN_SUCCESS;
}

static WLAN_STATUS
wait_wpa2_m1(struct wlan_control *ctl)
{
    for (unsigned retry = 0; retry < 900 && linked(); retry++) {
        WLAN_STATUS status = poll_wpa2_receive(ctl);
        if (WLAN_ERROR(status)) {
            return status;
        }
        if (ctl->eapol_m1) {
            print(L"BCM4361 WPA2 message 1 received from the selected BSS.\r\n");
            return WLAN_SUCCESS;
        }
        delay(10000);
    }
    print_hex(L"BCM4361 WPA2 RX buffers posted: ", ctl->rx_slots);
    print_hex(L"BCM4361 WPA2 RX buffers consumed: ", read_tcm(ctl->h2r + 4) & 0xffffu);
    print_hex(L"BCM4361 WPA2 RX completion producer: ", read_tcm(ctl->d2w + 8) & 0xffffu);
    if (ctl->d2h_mailbox) {
        print_hex(L"BCM4361 WPA2 firmware mailbox: ", read_tcm(ctl->d2h_mailbox));
    }
    print_hex(L"BCM4361 WPA2 EAPOL events: ", ctl->eapol_events);
    print_hex(L"BCM4361 WPA2 RX frames: ", ctl->rx_packets);
    print(L"BCM4361 WPA2 message 1 timed out.\r\n");
    return WLAN_TIMEOUT;
}

static WLAN_STATUS
wlan_dhcp_probe(struct wlan_control *ctl)
{
    char address[16] = "cur_etheraddr";
    unsigned bytes;
    int status;
    WLAN_STATUS error = wlan_ioctl(ctl, WLAN_IOCTL_GET_VAR, address, sizeof(address), sizeof(address), &bytes, &status);
    if (WLAN_ERROR(error) || status || bytes < 6)
        return WLAN_ERROR(error) ? error : WLAN_DEVICE_ERROR;
    uint8_t mac[6], xid[4];
    for (unsigned i = 0; i < 6; i++)
        mac[i] = ctl->arena[WLAN_REPLY_OFFSET + i];
    if ((mac[0] & 1) || !(mac[0] | mac[1] | mac[2] | mac[3] | mac[4] | mac[5]))
        return WLAN_DEVICE_ERROR;
    LARGE_INTEGER ticks = KeQueryPerformanceCounter(NULL);
    uint32_t transaction = (uint32_t)ticks.QuadPart ^ (uint32_t)(ticks.QuadPart >> 32);
    copy_bytes(xid, &transaction, sizeof(xid));

    /* Post only a bounded pool. The whole DMA arena stays reserved until reset. */
    if (read_tcm(ctl->h2w + 8) || read_tcm(ctl->h2r + 8))
        return WLAN_NOT_READY;
    error = wlan_post_rx(ctl);
    if (WLAN_ERROR(error)) {
        return error;
    }

    if ((read_tcm(ctl->h2r) & 0xffffu) != ctl->write_index)
        return WLAN_NOT_READY;
    unsigned base = ctl->write_index * 40;
    for (unsigned i = 0; i < 40; i++)
        ctl->arena[base + i] = 0;
    wr(ctl->arena, base, 3);
    for (unsigned i = 0; i < 6; i++) {
        ctl->arena[base + 8 + i] = 0xff;
        ctl->arena[base + 14 + i] = mac[i];
    }
    wr(ctl->arena, base + 20, 2u << 16); /* tid0; first flow ID after rings 0 and 1 */
    wr(ctl->arena, base + 28, 512u | (48u << 16));
    wr(ctl->arena, base + 32, ctl->phys + WLAN_FLOW);
    maintain_dma_cache(ctl->arena + base, 40, true);
    ctl->write_index = (ctl->write_index + 1) % 64;
    write_tcm(ctl->h2w, ctl->write_index);
    bp_wr(ctl->pcie_base + WLAN_DB0, 1);
    bool flow = false;
    for (unsigned i = 0; i < 200 && linked() && !flow; i++) {
        unsigned at;
        int type = wlan_completion(ctl, &at);
        if (type < 0)
            return WLAN_DEVICE_ERROR;
        if (!type) {
            delay(10000);
            continue;
        }
        if (type == 4) {
            uint32_t result = rd(ctl->arena, at + 8);
            print_hex(L"BCM4361 DHCP flow creation result: ", result);
            flow = (result & 0xffffu) == 0 && (result >> 16) == 2;
            wlan_release_completion(ctl, at);
            if (!flow)
                return WLAN_DEVICE_ERROR;
        } else {
            if (type == 0x0e)
                wlan_scan_event(ctl, rd(ctl->arena, at + 4), rd(ctl->arena, at + 12) & 0xffffu);
            wlan_release_completion(ctl, at);
        }
    }
    if (!flow)
        return WLAN_TIMEOUT;

    uint8_t frame[342];
    unsigned length = wlan_dhcp_discover(frame, mac, xid);
    wr(ctl->arena, WLAN_FLOW, 0x0f);
    wr(ctl->arena, WLAN_FLOW + 4, WLAN_TX_ID);
    for (unsigned i = 0; i < 14; i++)
        ctl->arena[WLAN_FLOW + 8 + i] = frame[i];
    ctl->arena[WLAN_FLOW + 22] = 1; /* 802.3 Ethernet header inline */
    ctl->arena[WLAN_FLOW + 23] = 1;
    for (unsigned i = 14; i < length; i++)
        ctl->arena[WLAN_TX_PAYLOAD + i - 14] = frame[i];
    wr(ctl->arena, WLAN_FLOW + 32, ctl->phys + WLAN_TX_PAYLOAD);
    wr(ctl->arena, WLAN_FLOW + 40, (length - 14) << 16);
    maintain_dma_cache(ctl->arena + WLAN_FLOW, 48, true);
    maintain_dma_cache(ctl->arena + WLAN_TX_PAYLOAD, length - 14, true);
    write_tcm(ctl->h2w + 8, 1);
    bp_wr(ctl->pcie_base + WLAN_DB0, 1);

    unsigned tx_index = 0, rx_index = 0, packets = 0;
    bool tx_done = false, offer = false;
    for (unsigned retry = 0; retry < 600 && linked(); retry++) {
        unsigned tx_write = read_tcm(ctl->d2w + 4) & 0xffffu;
        unsigned rx_write = read_tcm(ctl->d2w + 8) & 0xffffu;
        if (tx_write >= 1024 || rx_write >= 1024)
            return WLAN_DEVICE_ERROR;
        if (tx_index != tx_write) {
            unsigned at = 0xa000 + tx_index * 24;
            maintain_dma_cache(ctl->arena + at, 24, false);
            if ((rd(ctl->arena, at) & 255u) == 0x10) {
                uint32_t result = rd(ctl->arena, at + 8);
                unsigned tx_status = rd(ctl->arena, at + 12) >> 16;
                tx_done = rd(ctl->arena, at + 4) == WLAN_TX_ID && !(result & 0xffffu) && !tx_status;
                print_hex(L"BCM4361 DHCP TX firmware status: ", tx_status);
                tx_index = (tx_index + 1) % 1024;
                write_tcm(ctl->d2r + 4, tx_index);
            }
        }
        while (rx_index != rx_write && packets < WLAN_RX_COUNT) {
            unsigned at = 0x10000 + rx_index * 40;
            maintain_dma_cache(ctl->arena + at, 40, false);
            if ((rd(ctl->arena, at) & 255u) != 0x12)
                break;
            uint32_t id = rd(ctl->arena, at + 4);
            unsigned n = rd(ctl->arena, at + 12) >> 16;
            unsigned offset = rd(ctl->arena, at + 16) & 0xffffu;
            if (id < WLAN_RX_ID || id >= WLAN_RX_ID + WLAN_RX_COUNT ||
                offset > WLAN_RX_BYTES || n > WLAN_RX_BYTES - offset)
                return WLAN_DEVICE_ERROR;
            packets++;
            volatile uint8_t *frame_data = ctl->arena + WLAN_RX_START +
                (id - WLAN_RX_ID) * WLAN_RX_BYTES + offset;
            maintain_dma_cache(frame_data, n, false);
            offer |= wlan_dhcp_offer(frame_data, n, mac, xid);
            rx_index = (rx_index + 1) % 1024;
            write_tcm(ctl->d2r + 8, rx_index);
        }
        if (tx_done && offer)
            break;
        delay(10000);
    }
    print_hex(L"BCM4361 DHCP TX completed: ", tx_done);
    print_hex(L"BCM4361 DHCP RX frames: ", packets);
    print_hex(L"BCM4361 matching DHCP offer: ", offer);
    return tx_done && offer ? WLAN_SUCCESS : WLAN_TIMEOUT;
}
