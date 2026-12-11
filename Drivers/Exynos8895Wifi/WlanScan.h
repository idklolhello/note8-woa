// SPDX-License-Identifier: GPL-2.0-only
// Scan transport adapted from the ioss8 WLAN patch 0197 and Linux brcmfmac.

#define WLAN_REPLY_BYTES 8192u
#define WLAN_REPLY_OFFSET REPLY_OFFSET
#define WLAN_REQUEST_OFFSET REQUEST_OFFSET
#define WLAN_REPLY_ID REPLY_ID
#define WLAN_IOCTL_GET_VAR GET_VAR
#define WLAN_IOCTL_ID REQUEST_ID
#define WLAN_DB0 0x140u
#define WLAN_EVENT_LINK 16u
#define WLAN_LINK_BEACON_LOSS 1u

static uint32_t
read_tcm(uint32_t offset)
{
    return rd(bcm_bar2, offset);
}

static void
write_tcm(uint32_t offset, uint32_t value)
{
    wr(bcm_bar2, offset, value);
}

static void
copy_bytes(void *destination, const void *source, unsigned length)
{
    uint8_t *to = destination;
    const uint8_t *from = source;
    for (unsigned i = 0; i < length; i++) {
        to[i] = from[i];
    }
}

struct wlan_control {
    volatile uint8_t *arena;
    uint32_t phys, pcie_base, h2w, h2r, d2w, d2r;
    unsigned write_index, read_index, transaction;
    unsigned scan_count, events, scan_status;
    unsigned event_slots;
    unsigned eapol_events;
    unsigned rx_slots;
    uint32_t d2h_mailbox;
    uint16_t scan_id;
    bool scan_configured, scan_done;
    bool join_pending, eapol_m1;
    uint8_t join_bssid[6];
    uint8_t rsn_ie[28];
    unsigned rsn_ie_length;
    unsigned eapol_length;
    uint8_t eapol[512];
    unsigned rx_index, rx_packets;
    unsigned rx_post, tx_write, tx_read;
    bool station_live, link_lost, flow_open, tx_broken;
    unsigned link_event, link_status, link_reason;
    WLAN_RX_FN *rx_callback;
    void *rx_context;
    unsigned dhcp_expect;
    bool dhcp_reply_received;
    uint8_t dhcp_mac[6], dhcp_xid[4], dhcp_address[4], dhcp_server[4];
};

static void wlan_scan_event(struct wlan_control *, unsigned, unsigned);

static int
wlan_completion(struct wlan_control *ctl, unsigned *offset)
{
    unsigned producer = read_tcm(ctl->d2w) & 0xffffu;
    if (producer >= 64)
        return -1;
    if (producer == ctl->read_index)
        return 0;
    *offset = 0x9000 + ctl->read_index * 24;
    maintain_dma_cache(ctl->arena + *offset, 24, false);
    return rd(ctl->arena, *offset) & 0xffu;
}

static void
wlan_release_completion(struct wlan_control *ctl, unsigned offset)
{
    *(volatile uint32_t *)(ctl->arena + offset) = 0;
    maintain_dma_cache(ctl->arena + offset, 4, true);
    ctl->read_index = (ctl->read_index + 1) % 64;
    write_tcm(ctl->d2r, ctl->read_index);
}

static WLAN_STATUS
wlan_ioctl(struct wlan_control *ctl, unsigned command, const void *input,
    unsigned input_bytes, unsigned output_bytes, unsigned *reply_bytes, int *fw_status)
{
    enum { CONTROL_DEPTH = 64, SUBMIT_STRIDE = 40 };
    *reply_bytes = 0;
    *fw_status = 0;
    if (!linked() || input_bytes > 1518 || output_bytes > WLAN_REPLY_BYTES) {
        return WLAN_DEVICE_ERROR;
    }
    for (unsigned retry = 0; (read_tcm(ctl->h2r) & 0xffffu) != ctl->write_index; retry++) {
        if (retry == 100 || !linked()) {
            return WLAN_TIMEOUT;
        }
        delay(1000);
    }

    volatile uint8_t *arena = ctl->arena;
    for (unsigned i = 0; i < WLAN_REPLY_BYTES; i += 4)
        *(volatile uint32_t *)(arena + WLAN_REPLY_OFFSET + i) = 0;
    for (unsigned i = 0; i < input_bytes; i++)
        arena[WLAN_REQUEST_OFFSET + i] = ((const uint8_t *)input)[i];
    unsigned post = ctl->write_index * SUBMIT_STRIDE;
    unsigned req = ((ctl->write_index + 1) % CONTROL_DEPTH) * SUBMIT_STRIDE;
    for (unsigned i = 0; i < SUBMIT_STRIDE; i += 4) {
        *(volatile uint32_t *)(arena + post + i) = 0;
        *(volatile uint32_t *)(arena + req + i) = 0;
    }
    unsigned trans = ++ctl->transaction & 0xffffu;
    if (trans == 0) {
        trans = ++ctl->transaction & 0xffffu;
    }
    wr(arena, post, 0x0b);
    wr(arena, post + 4, WLAN_REPLY_ID);
    wr(arena, post + 8, WLAN_REPLY_BYTES);
    wr(arena, post + 16, ctl->phys + WLAN_REPLY_OFFSET);
    wr(arena, req, 0x09);
    wr(arena, req + 4, WLAN_IOCTL_ID);
    wr(arena, req + 8, command);
    wr(arena, req + 12, trans | (input_bytes << 16));
    wr(arena, req + 16, output_bytes);
    wr(arena, req + 24, ctl->phys + WLAN_REQUEST_OFFSET);
    maintain_dma_cache(arena + post, SUBMIT_STRIDE, true);
    maintain_dma_cache(arena + req, SUBMIT_STRIDE, true);
    maintain_dma_cache(arena + REPLY_OFFSET, WLAN_REPLY_BYTES, true);
    maintain_dma_cache(arena + REQUEST_OFFSET, input_bytes, true);
    ctl->write_index = (ctl->write_index + 2) % CONTROL_DEPTH;
    write_tcm(ctl->h2w, ctl->write_index);
    bp_wr(ctl->pcie_base + WLAN_DB0, 1);

    for (unsigned retry = 0; retry < 200 && linked(); retry++) {
        unsigned off;
        int type;
        while ((type = wlan_completion(ctl, &off)) > 0) {
            uint32_t id = rd(arena, off + 4);
            int status = (int16_t)rd(arena, off + 8);
            uint32_t response = rd(arena, off + 12);
            uint32_t reply_command = rd(arena, off + 16);
            if (type == 0x0e)
                wlan_scan_event(ctl, id, response & 0xffffu);
            wlan_release_completion(ctl, off);
            if (type != 0x0c)
                continue;
            unsigned bytes = response & 0xffffu;
            if (id != WLAN_REPLY_ID || (response >> 16) != trans ||
                reply_command != command || bytes > output_bytes)
                return WLAN_DEVICE_ERROR;
            maintain_dma_cache(arena + REPLY_OFFSET, bytes, false);
            *reply_bytes = bytes;
            *fw_status = status;
            return 0;
        }
        if (type < 0)
            return WLAN_DEVICE_ERROR;
        delay(10000);
    }
    return WLAN_TIMEOUT;
}

static uint32_t
wlan_read_le32(const volatile uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 |
        (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static uint32_t
wlan_read_be32(const volatile uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 |
        (uint32_t)p[2] << 8 | (uint32_t)p[3];
}

static bool
wlan_is_eapol_m1(const volatile uint8_t *packet, unsigned bytes)
{
    if (bytes >= 14 && packet[12] == 0x88 && packet[13] == 0x8e) {
        packet += 14;
        bytes -= 14;
    }
    if (bytes < 99 || packet[0] < 1 || packet[0] > 3 || packet[1] != 3 || packet[4] != 2) {
        return false;
    }
    unsigned length = ((unsigned)packet[2] << 8) | packet[3];
    unsigned info = ((unsigned)packet[5] << 8) | packet[6];
    return length >= 95 && length <= bytes - 4 && (info & 0x0fc8u) == 0x0088u;
}

static void
wlan_capture_key(struct wlan_control *ctl, const volatile uint8_t *packet, unsigned bytes)
{
    if (bytes >= 14 && packet[0] != 1 && packet[0] != 2 && packet[0] != 3 &&
        packet[12] == 0x88 && packet[13] == 0x8e) {
        packet += 14;
        bytes -= 14;
    }
    if (bytes < 99 || packet[0] < 1 || packet[0] > 3 || packet[1] != 3 || packet[4] != 2) {
        return;
    }
    unsigned length = 4 + (((unsigned)packet[2] << 8) | packet[3]);
    if (length < 99 || length > bytes || length > sizeof(ctl->eapol)) {
        return;
    }
    bool m1 = wlan_is_eapol_m1(packet, length);
    unsigned info = ((unsigned)packet[5] << 8) | packet[6];
    bool m3 = (info & 0x03c8u) == 0x03c8u;  /* Pairwise, install, ack, MIC, secure. */
    if ((!ctl->eapol_length && (m1 || m3)) ||
        (m3 && ctl->eapol_length && !(ctl->eapol[5] & 1))) {
        for (unsigned i = 0; i < length; i++) {
            ctl->eapol[i] = packet[i];
        }
        ctl->eapol_length = length;
        ctl->eapol_m1 |= m1;
    }
}

#define WLAN_EVENT_START 0x20000u
#define WLAN_EVENT_COUNT 12u
#define WLAN_EVENT_FIRST_ID 16u

static WLAN_STATUS
post_event_buffers(struct wlan_control *ctl)
{
    unsigned read = read_tcm(ctl->h2r) & 0xffffu;
    if (read >= 64 || !linked()) {
        return WLAN_DEVICE_ERROR;
    }
    unsigned previous = ctl->write_index;
    for (unsigned slot = 0; slot < WLAN_EVENT_COUNT; slot++) {
        unsigned bit = 1u << slot;
        if (ctl->event_slots & bit) {
            continue;
        }
        unsigned next = (ctl->write_index + 1) % 64;
        if (next == read) {
            break;
        }
        unsigned offset = ctl->write_index * 40;
        for (unsigned word = 0; word < 40; word += 4) {
            *(volatile uint32_t *)(ctl->arena + offset + word) = 0;
        }
        wr(ctl->arena, offset, 0x0d);
        wr(ctl->arena, offset + 4, WLAN_EVENT_FIRST_ID + slot);
        wr(ctl->arena, offset + 8, WLAN_REPLY_BYTES);
        wr(ctl->arena, offset + 16, ctl->phys + WLAN_EVENT_START + slot * WLAN_REPLY_BYTES);
        maintain_dma_cache(ctl->arena + offset, 40, true);
        ctl->write_index = next;
        ctl->event_slots |= bit;
    }
    if (ctl->write_index != previous) {
        write_tcm(ctl->h2w, ctl->write_index);
        bp_wr(ctl->pcie_base + WLAN_DB0, 1);
    }
    return WLAN_SUCCESS;
}

static void
wlan_scan_event(struct wlan_control *ctl, unsigned id, unsigned bytes)
{
    if (id < WLAN_EVENT_FIRST_ID || id >= WLAN_EVENT_FIRST_ID + WLAN_EVENT_COUNT) {
        return;
    }
    unsigned slot = id - WLAN_EVENT_FIRST_ID;
    unsigned bit = 1u << slot;
    if (!(ctl->event_slots & bit)) {
        return;
    }
    ctl->event_slots &= ~bit;
    if (bytes < 72 || bytes > WLAN_REPLY_BYTES) {
        return;
    }
    volatile uint8_t *frame = ctl->arena + WLAN_EVENT_START + slot * WLAN_REPLY_BYTES;
    maintain_dma_cache(frame, bytes, false);
    if (frame[12] != 0x88 || frame[13] != 0x6c || frame[19] != 0 ||
        frame[20] != 0x10 || frame[21] != 0x18 || frame[22] != 0 || frame[23] != 1)
        return;
    ctl->events++;
    unsigned event = wlan_read_be32(frame + 28);
    unsigned status = wlan_read_be32(frame + 32);
    unsigned length = wlan_read_be32(frame + 44);
    if (length > bytes - 72)
        return;
    const volatile uint8_t *data = frame + 72;
    if (ctl->station_live && frame[70] == 0 &&
        (event == 6 || event == 11 || (event == WLAN_EVENT_LINK && !(frame[27] & 1)))) {
        ctl->link_lost = true;
        ctl->link_event = event;
        ctl->link_status = status;
        ctl->link_reason = wlan_read_be32(frame + 36);
    }
    if (ctl->join_pending && frame[70] == 0) {
        if (event == 25) {
            ctl->eapol_events++;
            unsigned i = 0;
            while (i < 6 && frame[48 + i] == ctl->join_bssid[i]) {
                i++;
            }
            if (i == 6) {
                wlan_capture_key(ctl, data, length);
            }
        } else if (event == 0 || event == 3 || event == 7 || event == 11 || event == 16) {
            unsigned reason = wlan_read_be32(frame + 36);
            print_hex(L"BCM4361 station event: ", event);
            print_hex(L"BCM4361 station status: ", status);
            print_hex(L"BCM4361 station reason: ", reason);
            if (event == WLAN_EVENT_LINK && !(frame[27] & 1) && reason == WLAN_LINK_BEACON_LOSS) {
                print(L"BCM4361 link dropped after beacon loss.\r\n");
            }
        }
    }
    if (event != 69) {
        return;
    }
    if (status == 8) {
        if (length < 64 || ((unsigned)data[9] << 8 | data[8]) != ctl->scan_id ||
            data[10] != 1 || data[11] != 0)
            return;
        unsigned total = wlan_read_le32(data), record = wlan_read_le32(data + 16);
        if (total <= length && total >= 64 && record == total - 12 &&
            wlan_read_le32(data + 12) == 109 && data[30] <= 32) {
            ctl->scan_count++;
            if (record >= 80) {
                record_bss(data + 12, record);
            }
        }
    } else {
        if (length >= 12 && ((unsigned)data[9] << 8 | data[8]) != ctl->scan_id)
            return;
        ctl->scan_status = status;
        ctl->scan_done = true;
    }
}

/* Match brcmfmac's CLM download in Linux v6.12 common.c. */
static WLAN_STATUS
wlan_load_clm(struct wlan_control *ctl)
{
#ifndef s8_wlan_clm_size
#error WLAN_SCAN_TEST requires the local BCM4361 CLM payload
#endif
    enum { CHUNK = 1400 };
    uint8_t request[20 + CHUNK];
    for (unsigned offset = 0; offset < s8_wlan_clm_size;) {
        unsigned size = (s8_wlan_clm_size - offset < CHUNK ? s8_wlan_clm_size - offset : CHUNK);
        uint32_t header[3] = {
            0x00021000u | (offset == 0 ? 2u : 0u) |
                (offset + size == s8_wlan_clm_size ? 4u : 0u),
            size, 0
        };
        copy_bytes(request, "clmload", 8);
        copy_bytes(request + 8, header, sizeof(header));
        copy_bytes(request + 20, s8_wlan_clm + offset, size);
        unsigned bytes;
        int status;
        WLAN_STATUS error = wlan_ioctl(ctl, 263, request, size + 20, size + 20, &bytes, &status);
        if (WLAN_ERROR(error) || status) {
            print_hex(L"CLM failed at offset: ", offset);
            print_hex(L"CLM firmware status: ", (uint32_t)status);
            return WLAN_ERROR(error) ? error : WLAN_DEVICE_ERROR;
        }
        offset += size;
    }
    print_hex(L"BCM4361 CLM bytes accepted: ", s8_wlan_clm_size);
    return 0;
}

static WLAN_STATUS
wlan_configure_scan(struct wlan_control *ctl)
{
    const uint32_t up = 1;
    unsigned bytes;
    int status;
    WLAN_STATUS error = wlan_load_clm(ctl);
    if (WLAN_ERROR(error))
        return error;
    error = wlan_ioctl(ctl, 2, &up, 4, 4, &bytes, &status);
    print_hex(L"BCM4361 UP firmware status: ", (uint32_t)status);
    if (WLAN_ERROR(error) || status)
        return WLAN_ERROR(error) ? error : WLAN_DEVICE_ERROR;

    /* Match brcmf_do_escan: hold radio awake through the scan. */
    const uint8_t mpc[8] = {'m', 'p', 'c', 0, 0, 0, 0, 0};
    error = wlan_ioctl(ctl, 263, mpc, sizeof(mpc), sizeof(mpc), &bytes, &status);
    print_hex(L"BCM4361 MPC firmware status: ", (uint32_t)status);
    if (WLAN_ERROR(error) || status)
        return WLAN_ERROR(error) ? error : WLAN_DEVICE_ERROR;

    /* Legacy event mask: retain the active mask and enable ESCAN_RESULT. */
    char events[36] = "event_msgs";
    error = wlan_ioctl(ctl, WLAN_IOCTL_GET_VAR, events, sizeof(events), sizeof(events), &bytes, &status);
    if (WLAN_ERROR(error) || status || bytes < 16) {
        print_hex(L"BCM4361 GET event_msgs firmware status: ", (uint32_t)status);
        return WLAN_ERROR(error) ? error : WLAN_DEVICE_ERROR;
    }
    for (unsigned i = 0; i < 16; i++)
        events[11+i] = ctl->arena[WLAN_REPLY_OFFSET+i];
    events[11+69/8] |= 1u << (69 % 8);
    {
        events[11] |= (1u << 0) | (1u << 3) | (1u << 7);
        events[11] |= (1u << 6);
        events[11 + 11/8] |= 1u << (11 % 8);
        events[11 + 16/8] |= 1u << (16 % 8);
        events[11 + 25/8] |= 1u << (25 % 8);
    }
    error = wlan_ioctl(ctl, 263, events, 27, 27, &bytes, &status);
    print_hex(L"BCM4361 SET event_msgs firmware status: ", (uint32_t)status);
    if (WLAN_ERROR(error) || status)
        return WLAN_ERROR(error) ? error : WLAN_DEVICE_ERROR;

    return WLAN_SUCCESS;
}

static WLAN_STATUS
wlan_escan(struct wlan_control *ctl)
{
    WLAN_STATUS error;
    if (!ctl->scan_configured) {
        error = wlan_configure_scan(ctl);
        if (WLAN_ERROR(error)) {
            return error;
        }
        ctl->scan_configured = true;
    }
    if (++ctl->scan_id == 0) {
        ctl->scan_id = 1;
    }
    ctl->scan_done = false;
    ctl->scan_status = 0;
    ctl->scan_count = 0;
    ScanResultCount = 0;
    unsigned bytes;
    int status;

    error = post_event_buffers(ctl);
    if (WLAN_ERROR(error)) {
        return error;
    }
    for (unsigned i = 0; i < 100 && (read_tcm(ctl->h2r) & 0xffffu) != ctl->write_index; i++)
        delay(10000);

    /* brcmf_run_escan in Linux v6.12. Use the v1 structure first,
     * and fall back to v2 if firmware explicitly rejects the request. */
    for (unsigned version = 1; version <= 2; version++) {
        uint8_t buffer[88] = "escan";
        uint32_t params[20] = {0};
        params[0] = version;
        params[1] = ((uint32_t)ctl->scan_id << 16) | 1;
        unsigned start = version == 2 ? 3 : 2;
        if (version == 2)
            params[2] = 0x00480002;
        params[start+9] = 0xffffffffu;
        params[start+10] = version == 2 ? 0x0002ffffu : 0x0102ffffu;
        unsigned timers = start + 11;
        if (version == 2)
            params[timers++] = 1;
        params[timers] = 0xffffffffu;
        params[timers+1] = 0xffffffffu;
        params[timers+2] = 60;
        params[timers+3] = 0xffffffffu;
        unsigned request_bytes = version == 2 ? 80 : 72;
        copy_bytes(buffer + 6, params, request_bytes);
        error = wlan_ioctl(ctl, 263, buffer, 6+request_bytes, 6+request_bytes, &bytes, &status);
        print_hex(L"BCM4361 passive escan firmware status: ", (uint32_t)status);
        if (WLAN_ERROR(error))
            return error;
        if (!status)
            break;
        if (version == 2 || (status != -2 && status != -23 && status != -24 && status != -26))
            return WLAN_DEVICE_ERROR;
    }

    for (unsigned retry = 0; retry < 1400 && linked() && !ctl->scan_done; retry++) {
        error = post_event_buffers(ctl);
        if (WLAN_ERROR(error)) {
            return error;
        }
        unsigned at;
        int type = wlan_completion(ctl, &at);
        if (type < 0)
            return WLAN_DEVICE_ERROR;
        if (!type) {
            delay(10000);
            continue;
        }
        if (type == 0x0e)
            wlan_scan_event(ctl, rd(ctl->arena, at + 4), rd(ctl->arena, at + 12) & 0xffffu);
        wlan_release_completion(ctl, at);
    }
    print_hex(L"BCM4361 scan complete: ", ctl->scan_done);
    print_hex(L"BCM4361 scan result: ", ctl->scan_status);
    print_hex(L"BCM4361 BSS events: ", ctl->scan_count);
    print_hex(L"BCM4361 vendor events: ", ctl->events);
    if (!ctl->scan_done)
        return WLAN_TIMEOUT;
    return ctl->scan_status == 0 ? WLAN_SUCCESS : WLAN_DEVICE_ERROR;
}

static WLAN_STATUS
wlan_set_command(struct wlan_control *ctl, unsigned command, const void *data, unsigned length)
{
    unsigned reply;
    int status;
    WLAN_STATUS transport = wlan_ioctl(ctl, command, data, length, length, &reply, &status);
    if (WLAN_ERROR(transport)) {
        return transport;
    }
    return status == 0 ? WLAN_SUCCESS : WLAN_DEVICE_ERROR;
}

static WLAN_STATUS
wlan_join_beacon_policy(struct wlan_control *ctl)
{
    /* brcmfmac's beacon timeout when firmware roaming is disabled. */
    const uint8_t bcn_timeout[] = {'b','c','n','_','t','i','m','e','o','u','t',0, 4,0,0,0};
    const uint8_t roam_off[] = {'r','o','a','m','_','o','f','f',0, 1,0,0,0};
    unsigned reply;
    int fw_status;
    WLAN_STATUS status = wlan_ioctl(ctl, 263, bcn_timeout, sizeof(bcn_timeout),
                                    sizeof(bcn_timeout), &reply, &fw_status);
    if (WLAN_ERROR(status)) {
        return status;
    }
    print_hex(L"BCM4361 beacon timeout configuration status: ", (uint32_t)fw_status);
    status = wlan_ioctl(ctl, 263, roam_off, sizeof(roam_off), sizeof(roam_off), &reply, &fw_status);
    if (!WLAN_ERROR(status)) {
        print_hex(L"BCM4361 roaming disable status: ", (uint32_t)fw_status);
    }
    return status;
}

/* The BCM4361 DHD ABI starts CIS tuples after the 12-byte header and
 * the 208-byte PCIe OTP prefix. Read only the vendor and board tuples. */
static void
wlan_log_module_id(struct wlan_control *ctl)
{
    uint8_t request[1280] = "cisdump";
    request[17] = 5; /* Length 0x500 in the little-endian cis_rw request. */
    unsigned bytes;
    int fw_status;
    WLAN_STATUS transport = wlan_ioctl(ctl, GET_VAR, request, sizeof(request),
                                       sizeof(request), &bytes, &fw_status);
    if (WLAN_ERROR(transport) || fw_status) {
        print_hex(L"BCM4361 CIS firmware status: ", (uint32_t)fw_status);
        return;
    }
    const volatile uint8_t *cis = ctl->arena + WLAN_REPLY_OFFSET;
    for (unsigned offset = 220; offset < bytes;) {
        unsigned type = cis[offset++];
        if (type == 0) {
            continue;
        }
        if (type == 0xff || offset == bytes) {
            break;
        }
        unsigned length = cis[offset++];
        if (length > bytes - offset) {
            break;
        }
        if (type == 0x80 && length == 3 && (cis[offset] == 0x81 || cis[offset] == 0x1b)) {
            print_hex(cis[offset] == 0x81 ? L"BCM4361 OTP vendor tuple: " :
                                           L"BCM4361 OTP board tuple: ",
                      ((unsigned)cis[offset + 1] << 8) | cis[offset + 2]);
        }
        offset += length;
    }
}

#include "WlanData.h"
#include "WlanWpa2.h"

static WLAN_STATUS
wlan_join_target(struct wlan_control *ctl)
{
    if (!JoinSsidLength) {
        return WLAN_SUCCESS;
    }
    const struct scan_bss *target = find_join_bss();
    if (target == NULL) {
        print(ProbeWpa2 ? L"BCM4361 requested compatible WPA2 BSS was not present.\r\n" :
                         L"BCM4361 requested open network was not present.\r\n");
        return WLAN_NOT_FOUND;
    }
    print_hex(L"BCM4361 selected BSS channel: ", target->Channel);
    print_hex(L"BCM4361 selected BSS chanspec: ", target->Chanspec);
    print_hex(L"BCM4361 selected BSS RSSI (dBm, signed): ", (uint32_t)(int)target->Rssi);

    const uint32_t station = 1;
    const uint32_t open_auth = 0;
    uint8_t wsec[9] = "wsec";
    uint8_t wpa_auth[13] = "wpa_auth";
    if (ProbeWpa2) {
        wsec[5] = 4;       /* CCMP */
        wpa_auth[9] = 0x80; /* WPA2 Personal */
    }
    WLAN_STATUS status = wlan_set_command(ctl, 20, &station, sizeof(station));
    if (!WLAN_ERROR(status)) {
        status = wlan_set_command(ctl, 22, &open_auth, sizeof(open_auth));
    }
    if (!WLAN_ERROR(status)) {
        status = wlan_set_command(ctl, 263, wsec, sizeof(wsec));
    }
    if (!WLAN_ERROR(status)) {
        status = wlan_set_command(ctl, 263, wpa_auth, sizeof(wpa_auth));
    }
    if (WLAN_ERROR(status)) {
        return status;
    }
    if (ProbeWpa2) {
        wlan_log_module_id(ctl);
        uint8_t rsn[] = {
            'w','p','a','i','e',0, 0x30,20,1,0, 0,0x0f,0xac,4,
            1,0,0,0x0f,0xac,4, 1,0,0,0x0f,0xac,2, 0,0,
            0,0, 0,0x0f,0xac,6 /* Optional PMKID count and BIP-CMAC cipher. */
        };
        unsigned reply;
        int fw_status;
        status = wlan_ioctl(ctl, 86, &open_auth, sizeof(open_auth), sizeof(open_auth),
                            &reply, &fw_status);
        if (WLAN_ERROR(status)) {
            return status;
        }
        print_hex(L"BCM4361 WPA2 power-save disable status: ", (uint32_t)fw_status);
        status = wlan_join_beacon_policy(ctl);
        if (WLAN_ERROR(status)) {
            return status;
        }

        unsigned rsn_size = sizeof(rsn) - 6;
        if (!JoinPmkPresent && (wpa2_rsn_capabilities(target) & 0x80)) {
            const uint8_t mfp[] = {'m', 'f', 'p', 0, 1, 0, 0, 0};
            status = wlan_ioctl(ctl, 263, mfp, sizeof(mfp), sizeof(mfp), &reply, &fw_status);
            if (WLAN_ERROR(status)) {
                return status;
            }
            print_hex(L"BCM4361 WPA2 optional PMF status: ", (uint32_t)fw_status);
            if (fw_status == 0) {
                rsn[7] += 6;
                rsn[26] = 0x80;
                rsn_size = sizeof(rsn);
            }
        }
        status = wlan_set_command(ctl, 263, rsn, rsn_size);
        ctl->rsn_ie_length = rsn_size - 6;
        copy_bytes(ctl->rsn_ie, rsn + 6, ctl->rsn_ie_length);
        if (!WLAN_ERROR(status)) {
            status = wlan_post_rx(ctl);
        }
        if (WLAN_ERROR(status)) {
            return status;
        }
        ctl->join_pending = true;
        copy_bytes(ctl->join_bssid, target->Bssid, sizeof(ctl->join_bssid));
    }

    uint8_t request[75] = "join";
    uint32_t params[17] = {0};
    params[0] = target->SsidLength;
    copy_bytes((uint8_t *)params + 4, target->Ssid, target->SsidLength);
    params[9] = 0xff; /* Firmware's default scan type. */
    params[10] = params[11] = params[12] = params[13] = UINT32_MAX;
    if (ProbeWpa2 && target->Channel <= 11) {
        params[9] = 0; /* Directed active probe on the observed 2.4 GHz channel. */
        params[10] = 4;
        params[11] = params[12] = 160;
    }
    copy_bytes((uint8_t *)params + 56, target->Bssid, sizeof(target->Bssid));
    params[16] = 1;  /* Only the channel reported by scan. */
    copy_bytes(request + 5, params, sizeof(params));
    uint16_t channel = target->Chanspec;
    if (ProbeWpa2) {
        channel = (target->Channel <= 14 ? 0x1000u : 0xd000u) | target->Channel;
    }
    request[73] = (uint8_t)channel;
    request[74] = (uint8_t)(channel >> 8);
    status = wlan_set_command(ctl, 263, request, sizeof(request));
    if (WLAN_ERROR(status)) {
        return status;
    }
    if (ProbeWpa2) {
        return wlan_wpa2_connect(ctl);
    }

    for (unsigned attempt = 0; attempt < 25; attempt++) {
        const uint8_t query[6] = {0};
        unsigned reply;
        int fw_status;
        delay(200000);
        status = wlan_ioctl(ctl, 23, query, sizeof(query), sizeof(query), &reply, &fw_status);
        if (WLAN_ERROR(status)) {
            return status;
        }
        if (fw_status == 0 && reply == sizeof(query)) {
            unsigned i = 0;
            while (i < reply && ctl->arena[REPLY_OFFSET + i] == target->Bssid[i]) {
                i++;
            }
            if (i == reply) {
                print(L"BCM4361 associated with requested open BSS.\r\n");
                WLAN_STATUS data_status = wlan_dhcp_probe(ctl);
                WLAN_STATUS disconnect_status = wlan_set_command(ctl, 52, query, 0);
                return WLAN_ERROR(data_status) ? data_status : disconnect_status;
            }
        }
    }
    print(L"BCM4361 association timed out.\r\n");
    return WLAN_TIMEOUT;
}
