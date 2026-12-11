// SPDX-License-Identifier: GPL-2.0-only
// Bounded WPA2-Personal/CCMP handshake used by the WinPE diagnostic.

static WLAN_STATUS
wpa2_hmac(const uint8_t *key, unsigned key_length, const uint8_t *message,
          unsigned length, uint8_t digest[20])
{
    BCRYPT_ALG_HANDLE algorithm;
    BCRYPT_HASH_HANDLE hash;
    NTSTATUS status = BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA1_ALGORITHM,
                                                   NULL, BCRYPT_ALG_HANDLE_HMAC_FLAG);
    if (!NT_SUCCESS(status)) {
        return status;
    }
    status = BCryptCreateHash(algorithm, &hash, NULL, 0, (PUCHAR)key, key_length, 0);
    if (NT_SUCCESS(status)) {
        status = BCryptHashData(hash, (PUCHAR)message, length, 0);
        if (NT_SUCCESS(status)) {
            status = BCryptFinishHash(hash, digest, 20, 0);
        }
        BCryptDestroyHash(hash);
    }
    BCryptCloseAlgorithmProvider(algorithm, 0);
    return status;
}

static int
wpa2_compare(const uint8_t *a, const uint8_t *b, unsigned length)
{
    for (unsigned i = 0; i < length; i++) {
        if (a[i] != b[i]) {
            return (int)a[i] - b[i];
        }
    }
    return 0;
}

static void
wpa2_sorted_pair(uint8_t *destination, const uint8_t *a, const uint8_t *b, unsigned length)
{
    bool a_first = wpa2_compare(a, b, length) < 0;
    copy_bytes(destination, a_first ? a : b, length);
    copy_bytes(destination + length, a_first ? b : a, length);
}

static WLAN_STATUS
wpa2_derive_ptk(const uint8_t station[6], const uint8_t ap[6],
                const uint8_t snonce[32], const uint8_t anonce[32], uint8_t ptk[60])
{
    /* PRF-384 with ASCII label, NUL separator, sorted addresses/nonces and counter. */
    uint8_t input[100] = "Pairwise key expansion";
    wpa2_sorted_pair(input + 23, station, ap, 6);
    wpa2_sorted_pair(input + 35, snonce, anonce, 32);
    WLAN_STATUS status = WLAN_SUCCESS;
    for (unsigned i = 0; i < 3; i++) {
        input[99] = (uint8_t)i;
        status = wpa2_hmac(JoinPmk, sizeof(JoinPmk), input, sizeof(input), ptk + i * 20);
        if (WLAN_ERROR(status)) {
            break;
        }
    }
    RtlSecureZeroMemory(input, sizeof(input));
    return status;
}

static WLAN_STATUS
wpa2_create_flow(struct wlan_control *ctl, const uint8_t station[6])
{
    for (unsigned i = 0; (read_tcm(ctl->h2r) & 0xffffu) != ctl->write_index; i++) {
        if (!linked() || i == 100) {
            return WLAN_TIMEOUT;
        }
        delay(1000);
    }
    unsigned offset = ctl->write_index * 40;
    for (unsigned i = 0; i < 40; i++) {
        ctl->arena[offset + i] = 0;
    }
    wr(ctl->arena, offset, 3);
    for (unsigned i = 0; i < 6; i++) {
        ctl->arena[offset + 8 + i] = ctl->join_bssid[i];
        ctl->arena[offset + 14 + i] = station[i];
    }
    wr(ctl->arena, offset + 20, 2u << 16);
    wr(ctl->arena, offset + 28, 512u | (48u << 16));
    wr(ctl->arena, offset + 32, ctl->phys + WLAN_FLOW);
    maintain_dma_cache(ctl->arena + offset, 40, true);
    ctl->write_index = (ctl->write_index + 1) % 64;
    write_tcm(ctl->h2w, ctl->write_index);
    bp_wr(ctl->pcie_base + WLAN_DB0, 1);

    for (unsigned i = 0; i < 150 && linked(); i++) {
        int type = wlan_completion(ctl, &offset);
        if (type < 0) {
            return WLAN_COMPROMISED_DATA;
        }
        if (type == 4) {
            uint32_t result = rd(ctl->arena, offset + 8);
            wlan_release_completion(ctl, offset);
            print_hex(L"BCM4361 EAPOL flow result: ", result);
            return result == (2u << 16) ? WLAN_SUCCESS : WLAN_DEVICE_ERROR;
        }
        if (type == 0x0e) {
            wlan_scan_event(ctl, rd(ctl->arena, offset + 4),
                            rd(ctl->arena, offset + 12) & 0xffffu);
        }
        if (type) {
            wlan_release_completion(ctl, offset);
        } else {
            delay(10000);
        }
    }
    return WLAN_TIMEOUT;
}

static WLAN_STATUS
wpa2_send_packet(struct wlan_control *ctl, const uint8_t ethernet[14],
                 const uint8_t *payload, unsigned length, unsigned slot)
{
    unsigned completion = ctl->tx_read;
    unsigned next = (slot + 1) % 512;
    unsigned item = WLAN_FLOW + slot * 48;
    wr(ctl->arena, item, 0x0f);
    wr(ctl->arena, item + 4, slot + 1);
    for (unsigned i = 0; i < 14; i++) {
        ctl->arena[item + 8 + i] = ethernet[i];
    }
    ctl->arena[item + 22] = 1;  /* Inline Ethernet header. */
    ctl->arena[item + 23] = 1;
    for (unsigned i = 0; i < length; i++) {
        ctl->arena[WLAN_TX_PAYLOAD + i] = payload[i];
    }
    wr(ctl->arena, item + 32, ctl->phys + WLAN_TX_PAYLOAD);
    wr(ctl->arena, item + 40, length << 16);
    maintain_dma_cache(ctl->arena + WLAN_TX_PAYLOAD, length, true);
    maintain_dma_cache(ctl->arena + item, 48, true);
    write_tcm(ctl->h2w + 8, next);
    bp_wr(ctl->pcie_base + WLAN_DB0, 1);

    for (unsigned retry = 0; retry < 100 && linked(); retry++) {
        unsigned producer = read_tcm(ctl->d2w + 4) & 0xffffu;
        if (producer >= 1024) {
            return WLAN_COMPROMISED_DATA;
        }
        if (producer != completion) {
            unsigned at = 0xa000 + completion * 24;
            maintain_dma_cache(ctl->arena + at, 24, false);
            if ((rd(ctl->arena, at) & 0xffu) == 0x10) {
                unsigned result = rd(ctl->arena, at + 8) & 0xffffu;
                unsigned transmitted = rd(ctl->arena, at + 12) >> 16;
                uint32_t request_id = rd(ctl->arena, at + 4);
                print_hex(L"BCM4361 WPA2 TX result: ", (result << 16) | transmitted);
                *(volatile uint32_t *)(ctl->arena + at) = 0;
                write_tcm(ctl->d2r + 4, (completion + 1) % 1024);
                ctl->tx_read = (completion + 1) % 1024;
                ctl->tx_write = next;
                return request_id == slot + 1 && !result && !transmitted
                     ? WLAN_SUCCESS : WLAN_DEVICE_ERROR;
            }
        }
        WLAN_STATUS status = poll_wpa2_receive(ctl);
        if (WLAN_ERROR(status)) {
            return status;
        }
        delay(5000);
    }
    print(L"BCM4361 WPA2 TX completion timed out.\r\n");
    return WLAN_TIMEOUT;
}

static WLAN_STATUS
wpa2_send_reply(struct wlan_control *ctl, const uint8_t station[6], const uint8_t ptk[60],
                const uint8_t *request, const uint8_t *snonce, unsigned slot)
{
    uint8_t packet[127] = {0};
    unsigned ie_length = snonce ? ctl->rsn_ie_length : 0;
    unsigned length = 99 + ie_length;
    packet[0] = request[0];
    packet[1] = 3;
    wlan_put_be16(packet + 2, length - 4);
    packet[4] = 2;
    wlan_put_be16(packet + 5, snonce ? 0x010a : 0x030a);
    copy_bytes(packet + 9, request + 9, 8);
    if (snonce) {
        copy_bytes(packet + 17, snonce, 32);
        copy_bytes(packet + 99, ctl->rsn_ie, ie_length);
    }
    wlan_put_be16(packet + 97, ie_length);
    uint8_t mic[20];
    WLAN_STATUS status = wpa2_hmac(ptk, 16, packet, length, mic);
    if (!WLAN_ERROR(status)) {
        uint8_t ethernet[14] = {0};
        copy_bytes(ethernet, ctl->join_bssid, 6);
        copy_bytes(ethernet + 6, station, 6);
        wlan_put_be16(ethernet + 12, 0x888e);
        copy_bytes(packet + 81, mic, 16);
        status = wpa2_send_packet(ctl, ethernet, packet, length, slot);
    }
    RtlSecureZeroMemory(mic, sizeof(mic));
    RtlSecureZeroMemory(packet, sizeof(packet));
    return status;
}

static WLAN_STATUS
wpa2_unwrap(const uint8_t kek[16], uint8_t *data, unsigned bytes)
{
    if (bytes < 24 || (bytes & 7)) {
        return WLAN_COMPROMISED_DATA;
    }
    BCRYPT_ALG_HANDLE algorithm;
    BCRYPT_KEY_HANDLE key;
    NTSTATUS status = BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_AES_ALGORITHM, NULL, 0);
    if (!NT_SUCCESS(status)) {
        return status;
    }
    status = BCryptSetProperty(algorithm, BCRYPT_CHAINING_MODE,
                               (PUCHAR)BCRYPT_CHAIN_MODE_ECB, sizeof(BCRYPT_CHAIN_MODE_ECB), 0);
    if (NT_SUCCESS(status)) {
        status = BCryptGenerateSymmetricKey(algorithm, &key, NULL, 0, (PUCHAR)kek, 16, 0);
    }
    if (NT_SUCCESS(status)) {
        unsigned n = bytes / 8 - 1;
        uint8_t input[16], output[16];
        for (unsigned round = 6; round != 0 && NT_SUCCESS(status); round--) {
            for (unsigned i = n; i != 0; i--) {
                copy_bytes(input, data, 8);
                unsigned step = n * (round - 1) + i;
                input[7] ^= (uint8_t)step;
                input[6] ^= (uint8_t)(step >> 8);
                copy_bytes(input + 8, data + 8 * i, 8);
                ULONG done;
                status = BCryptDecrypt(key, input, sizeof(input), NULL, NULL, 0,
                                       output, sizeof(output), &done, 0);
                if (!NT_SUCCESS(status) || done != sizeof(output)) {
                    status = STATUS_DATA_ERROR;
                    break;
                }
                copy_bytes(data, output, 8);
                copy_bytes(data + 8 * i, output + 8, 8);
            }
        }
        RtlSecureZeroMemory(input, sizeof(input));
        RtlSecureZeroMemory(output, sizeof(output));
        BCryptDestroyKey(key);
    }
    BCryptCloseAlgorithmProvider(algorithm, 0);
    if (NT_SUCCESS(status)) {
        uint8_t mismatch = 0;
        for (unsigned i = 0; i < 8; i++) {
            mismatch |= data[i] ^ 0xa6;
        }
        if (mismatch) {
            status = STATUS_DATA_ERROR;
        }
    }
    return status;
}

static WLAN_STATUS
wpa2_install_key(struct wlan_control *ctl, const uint8_t key[16], const uint8_t *rsc,
                 const uint8_t *peer, unsigned index)
{
    uint32_t words[41] = {0};
    uint8_t *data = (uint8_t *)words;
    words[0] = index;
    words[1] = 16;
    copy_bytes(data + 8, key, 16);
    words[28] = 4; /* CRYPTO_ALGO_AES_CCM in the Broadcom wsec key ABI. */
    if (peer) {
        copy_bytes(data + 156, peer, 6);
    } else {
        words[29] = 2; /* Primary GTK. */
        if (rsc) {
            words[33] = 1; /* RX IV initialized. */
            copy_bytes(data + 140, rsc + 2, 4);
            copy_bytes(data + 144, rsc, 2);
        }
    }
    WLAN_STATUS status = wlan_set_command(ctl, 45, words, sizeof(words));
    RtlSecureZeroMemory(words, sizeof(words));
    for (unsigned i = 0; i < sizeof(words); i++) {
        ctl->arena[REQUEST_OFFSET + i] = 0;
    }
    return status;
}

static WLAN_STATUS
wpa2_finish(struct wlan_control *ctl, const uint8_t station[6], const uint8_t ptk[60],
             const uint8_t anonce[32], const uint8_t replay[8])
{
    uint8_t *packet = ctl->eapol;
    unsigned bytes = ctl->eapol_length;
    unsigned key_info = wlan_be16(packet + 5);
    unsigned encrypted = wlan_be16(packet + 97);
    if ((key_info & 0x13cbu) != 0x13cau ||
        wpa2_compare(packet + 17, anonce, 32) ||
        wpa2_compare(packet + 9, replay, 8) <= 0 ||
        encrypted != bytes - 99) {
        return WLAN_COMPROMISED_DATA;
    }

    uint8_t expected[16], mic[20];
    copy_bytes(expected, packet + 81, sizeof(expected));
    RtlSecureZeroMemory(packet + 81, sizeof(expected));
    WLAN_STATUS status = wpa2_hmac(ptk, 16, packet, bytes, mic);
    uint8_t diff = 0;
    if (!WLAN_ERROR(status)) {
        for (unsigned i = 0; i < sizeof(expected); i++) {
            diff |= expected[i] ^ mic[i];
        }
    }
    RtlSecureZeroMemory(expected, sizeof(expected));
    RtlSecureZeroMemory(mic, sizeof(mic));
    if (WLAN_ERROR(status) || diff) {
        print(L"BCM4361 WPA2 message 3 MIC verification failed.\r\n");
        return WLAN_DEVICE_ERROR;
    }
    print(L"BCM4361 WPA2 message 3 MIC verified.\r\n");

    uint8_t *key_data = packet + 99;
    status = wpa2_unwrap(ptk + 16, key_data, encrypted);
    if (WLAN_ERROR(status)) {
        return status;
    }
    for (unsigned offset = 8; offset + 2 <= encrypted;) {
        unsigned type = key_data[offset], size = key_data[offset + 1];
        offset += 2;
        if (size > encrypted - offset) {
            break;
        }
        const uint8_t *kde = key_data + offset;
        if (type == 0xdd && size == 22 && wlan_read_be32(kde) == 0x000fac01u) {
            status = wpa2_send_reply(ctl, station, ptk, packet, NULL, 1);
            if (!WLAN_ERROR(status)) {
                status = wpa2_install_key(ctl, ptk + 32, NULL, ctl->join_bssid, 0);
            }
            if (!WLAN_ERROR(status)) {
                status = wpa2_install_key(ctl, kde + 6, packet + 65, NULL, kde[4] & 3);
            }
            if (!WLAN_ERROR(status)) {
                print(L"BCM4361 WPA2 message 4 sent and CCMP keys installed.\r\n");
            }
            return status;
        }
        offset += size;
    }
    return WLAN_COMPROMISED_DATA;
}

static WLAN_STATUS
wpa2_wait_dhcp(struct wlan_control *ctl)
{
    for (unsigned i = 0; i < 350 && linked(); i++) {
        WLAN_STATUS status = poll_wpa2_receive(ctl);
        if (WLAN_ERROR(status) || ctl->dhcp_reply_received) {
            return status;
        }
        delay(10000);
    }
    return WLAN_TIMEOUT;
}

static WLAN_STATUS
wpa2_verify_dhcp(struct wlan_control *ctl, const uint8_t station[6])
{
    uint8_t frame[342];
    copy_bytes(ctl->dhcp_mac, station, sizeof(ctl->dhcp_mac));
    WLAN_STATUS status = BCryptGenRandom(NULL, ctl->dhcp_xid, sizeof(ctl->dhcp_xid),
                                         BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    if (WLAN_ERROR(status)) {
        return status;
    }
    ctl->dhcp_expect = 2; /* DHCPOFFER */
    unsigned bytes = wlan_dhcp_discover(frame, ctl->dhcp_mac, ctl->dhcp_xid);
    status = wpa2_send_packet(ctl, frame, frame + 14, bytes - 14, 2);
    if (!WLAN_ERROR(status)) {
        status = wpa2_wait_dhcp(ctl);
    }
    if (WLAN_ERROR(status)) {
        print(L"BCM4361 did not receive a matching DHCP offer over WPA2.\r\n");
        return status;
    }
    print(L"BCM4361 received matching DHCP offer over WPA2.\r\n");

    /* Keep the same XID and cookie, then replace the DISCOVER options. */
    uint8_t request[] = {53, 1, 3, 50, 4, 0, 0, 0, 0, 54, 4, 0, 0, 0, 0, 255};
    copy_bytes(request + 5, ctl->dhcp_address, 4);
    copy_bytes(request + 11, ctl->dhcp_server, 4);
    copy_bytes(frame + 42 + 240, request, sizeof(request));
    ctl->dhcp_expect = 5; /* DHCPACK */
    ctl->dhcp_reply_received = false;
    status = wpa2_send_packet(ctl, frame, frame + 14, bytes - 14, 3);
    if (!WLAN_ERROR(status)) {
        status = wpa2_wait_dhcp(ctl);
    }
    ctl->dhcp_expect = 0;
    if (WLAN_ERROR(status)) {
        print(L"BCM4361 did not receive a matching DHCP ACK over WPA2.\r\n");
    } else {
        Wpa2LeaseConfirmed = 1;
        print(L"BCM4361 received DHCP ACK over WPA2.\r\n");
    }
    return status;
}

static WLAN_STATUS
wlan_wpa2_connect(struct wlan_control *ctl)
{
    WLAN_STATUS status = wait_wpa2_m1(ctl);
    if (WLAN_ERROR(status) || !JoinPmkPresent) {
        return WLAN_ERROR(status) ? status : WLAN_UNSUPPORTED;
    }
    if ((wlan_be16(ctl->eapol + 5) & 7) != 2) {
        return WLAN_UNSUPPORTED;
    }

    uint8_t m1[99], station[6], snonce[32], ptk[60];
    copy_bytes(m1, ctl->eapol, sizeof(m1));
    ctl->eapol_length = 0;
    const char address[16] = "cur_etheraddr";
    unsigned reply;
    int fw_status;
    status = wlan_ioctl(ctl, GET_VAR, address, sizeof(address), sizeof(address), &reply, &fw_status);
    if (WLAN_ERROR(status) || fw_status || reply < sizeof(station)) {
        return WLAN_ERROR(status) ? status : WLAN_DEVICE_ERROR;
    }
    for (unsigned i = 0; i < sizeof(station); i++) {
        station[i] = ctl->arena[REPLY_OFFSET + i];
    }
    status = BCryptGenRandom(NULL, snonce, sizeof(snonce), BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    if (!WLAN_ERROR(status)) {
        status = wpa2_derive_ptk(station, ctl->join_bssid, snonce, m1 + 17, ptk);
    }
    RtlSecureZeroMemory(JoinPmk, sizeof(JoinPmk));
    if (!WLAN_ERROR(status)) {
        status = wpa2_create_flow(ctl, station);
    }
    if (!WLAN_ERROR(status)) {
        status = wpa2_send_reply(ctl, station, ptk, m1, snonce, 0);
    }
    if (!WLAN_ERROR(status)) {
        print(L"BCM4361 WPA2 message 2 sent.\r\n");
        status = WLAN_TIMEOUT;
        for (unsigned i = 0; i < 400 && linked(); i++) {
            WLAN_STATUS poll = poll_wpa2_receive(ctl);
            if (WLAN_ERROR(poll)) {
                status = poll;
                break;
            }
            if (ctl->eapol_length && (ctl->eapol[5] & 1)) {
                status = wpa2_finish(ctl, station, ptk, m1 + 17, m1 + 9);
                if (!WLAN_ERROR(status)) {
                    status = wpa2_verify_dhcp(ctl, station);
                }
                break;
            }
            delay(10000);
        }
        if (status == WLAN_TIMEOUT) {
            print(L"BCM4361 WPA2 message 3 timed out.\r\n");
        }
    }
    RtlSecureZeroMemory(ctl->eapol, sizeof(ctl->eapol));
    RtlSecureZeroMemory(ptk, sizeof(ptk));
    RtlSecureZeroMemory(snonce, sizeof(snonce));
    return status;
}
