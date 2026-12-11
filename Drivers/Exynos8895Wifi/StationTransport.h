// SPDX-License-Identifier: GPL-2.0-only
// Included by the BCM4361 transport after its common msgbuf implementation.

static NTSTATUS
read_firmware_variable(const char *name, UCHAR *data, unsigned capacity, ULONG *length)
{
    unsigned input = 0;
    while (name[input++] != 0) {}
    unsigned bytes;
    int firmwareStatus;
    NTSTATUS status = wlan_ioctl(&Control, GET_VAR, name, input, capacity, &bytes, &firmwareStatus);
    *length = bytes;
    if (NT_SUCCESS(status)) {
        if (firmwareStatus != 0) {
            return STATUS_IO_DEVICE_ERROR;
        }
        for (unsigned i = 0; i < *length; i++) {
            data[i] = Control.arena[REPLY_OFFSET + i];
        }
    }
    return status;
}

static NTSTATUS
read_association(WLAN_ASSOC_INFO *result)
{
    UCHAR info[32];
    ULONG bytes;
    NTSTATUS status = read_firmware_variable("assoc_info", info, sizeof(info), &bytes);
    if (!NT_SUCCESS(status) || bytes < sizeof(info)) {
        return NT_SUCCESS(status) ? STATUS_DEVICE_DATA_ERROR : status;
    }
    unsigned requestLength = le32(info);
    unsigned responseLength = le32(info + 4);
    result->Flags = le32(info + 8);
    result->ReqCap = scan_le16(info + 12);
    result->ReqListen = scan_le16(info + 14);
    result->RespCap = scan_le16(info + 22);
    result->RespStatus = scan_le16(info + 24);
    result->RespAid = scan_le16(info + 26);

    // Firmware lengths include the fixed fields. The two iovars carry only IEs.
    unsigned requestFixed = (result->Flags & 1) ? 10 : 4;
    if (requestLength < requestFixed || responseLength < 6 ||
        requestLength - requestFixed > sizeof(result->ReqIes) ||
        responseLength - 6 > sizeof(result->RespIes)) {
        return STATUS_DEVICE_DATA_ERROR;
    }
    requestLength -= requestFixed;
    responseLength -= 6;
    if (requestLength != 0) {
        status = read_firmware_variable("assoc_req_ies", result->ReqIes, requestLength, &result->ReqIesLen);
    }
    if (NT_SUCCESS(status) && responseLength != 0) {
        status = read_firmware_variable("assoc_resp_ies", result->RespIes, responseLength, &result->RespIesLen);
    }
    return status;
}

NTSTATUS
WlanTransportDisconnect(void)
{
    Control.station_live = false;
    if (!Control.flow_open && !Control.join_pending) {
        return STATUS_SUCCESS;
    }
    UCHAR scb[12] = {8};
    copy_bytes(scb + 6, Control.join_bssid, 6);
    Control.join_pending = false;
    return wlan_set_command(&Control, 52, scb, sizeof(scb));
}

ULONG
WlanTransportConnect(const UCHAR mac[6], const WLAN_CONNECT *request, WLAN_ASSOC_INFO *result)
{
    RtlZeroMemory(result, sizeof(*result));
    result->SetSsid = -1;
    if (!elbi || request->SsidLen == 0 || request->SsidLen > 32 || request->Chanspec == 0) {
        return JOIN_SETUP_FAILED;
    }
    if (Control.rx_post != 0 || Control.flow_open || Control.tx_broken) {
        // A join uses one firmware flow ring. Reset the endpoint before changing peers.
        UCHAR restartedMac[6];
        WlanTransportStop();
        if (!NT_SUCCESS(WlanTransportStart(restartedMac)) || RtlCompareMemory(mac, restartedMac, 6) != 6) {
            return JOIN_SETUP_FAILED;
        }
    }
    if (!Control.scan_configured) {
        if (!NT_SUCCESS(wlan_configure_scan(&Control))) {
            return JOIN_SETUP_FAILED;
        }
        Control.scan_configured = true;
    }
    if (!NT_SUCCESS(post_event_buffers(&Control)) || !NT_SUCCESS(wlan_post_rx(&Control))) {
        return JOIN_SETUP_FAILED;
    }

    uint32_t infrastructure = 1, openAuth = 0;
    UCHAR wsec[9] = "wsec", wpaAuth[13] = "wpa_auth";
    UCHAR mfp[8] = "mfp";
    UCHAR wpaIe[] = {'w','p','a','i','e',0, 0x30,20,1,0, 0,0x0f,0xac,4,
                    1,0,0,0x0f,0xac,4, 1,0,0,0x0f,0xac,2, 0,0};
    if (request->Rsn) {
        wsec[5] = 4;
        wpaAuth[9] = 0x80;
    }
    if (!NT_SUCCESS(wlan_set_command(&Control, 20, &infrastructure, sizeof(infrastructure))) ||
        !NT_SUCCESS(wlan_set_command(&Control, 22, &openAuth, sizeof(openAuth))) ||
        !NT_SUCCESS(wlan_set_command(&Control, 263, wsec, sizeof(wsec))) ||
        !NT_SUCCESS(wlan_set_command(&Control, 263, wpaAuth, sizeof(wpaAuth))) ||
        (request->Rsn && (!NT_SUCCESS(wlan_set_command(&Control, 263, mfp, sizeof(mfp))) ||
                         !NT_SUCCESS(wlan_set_command(&Control, 263, wpaIe, sizeof(wpaIe)))))) {
        return JOIN_SETUP_FAILED;
    }

    UCHAR join[75] = "join";
    uint32_t params[17] = {0};
    params[0] = request->SsidLen;
    copy_bytes((UCHAR *)params + 4, request->Ssid, request->SsidLen);
    params[9] = 0xff;
    params[10] = params[11] = params[12] = params[13] = UINT32_MAX;
    if ((request->Chanspec & 0xc000) == 0 && (request->Chanspec & 0xff) <= 11) {
        params[9] = 0;
        params[10] = 4;
        params[11] = params[12] = 160;
    }
    copy_bytes((UCHAR *)params + 56, request->Bssid, 6);
    params[16] = 1;
    copy_bytes(join + 5, params, sizeof(params));
    join[73] = (UCHAR)request->Chanspec;
    join[74] = (UCHAR)(request->Chanspec >> 8);
    copy_bytes(Control.join_bssid, request->Bssid, 6);
    Control.join_pending = true;
    if (!NT_SUCCESS(wlan_set_command(&Control, 263, join, sizeof(join)))) {
        WlanTransportDisconnect();
        return JOIN_SETUP_FAILED;
    }

    ULONG outcome = JOIN_TIMEOUT;
    for (unsigned attempt = 0; attempt < 50 && linked(); attempt++) {
        UCHAR bssid[6] = {0};
        unsigned bytes;
        int firmwareStatus;
        delay(100000);
        if (!NT_SUCCESS(wlan_ioctl(&Control, 23, bssid, sizeof(bssid), sizeof(bssid), &bytes, &firmwareStatus))) {
            outcome = JOIN_SETUP_FAILED;
            break;
        }
        if (firmwareStatus == 0 && bytes == 6) {
            for (unsigned i = 0; i < bytes; i++) {
                bssid[i] = Control.arena[REPLY_OFFSET + i];
            }
            if (RtlCompareMemory(bssid, request->Bssid, 6) == 6) {
                if (NT_SUCCESS(read_association(result)) && result->RespStatus == 0 &&
                    NT_SUCCESS(wpa2_create_flow(&Control, mac))) {
                    result->SetSsid = 0;
                    result->FlowOpen = TRUE;
                    Control.flow_open = true;
                    Control.station_live = true;
                    return JOIN_OK;
                }
                outcome = JOIN_SETUP_FAILED;
                break;
            }
        }
    }
    WlanTransportDisconnect();
    return outcome;
}

void
WlanTransportPoll(WLAN_RX_FN *receive, WLAN_LINK_FN *lost, void *context)
{
    if (!elbi || !linked() || !Control.scan_configured) {
        return;
    }
    Control.rx_callback = Control.station_live ? receive : NULL;
    Control.rx_context = context;
    NTSTATUS status = poll_wpa2_receive(&Control);
    if (Control.station_live && (Control.link_lost || !NT_SUCCESS(status))) {
        Control.station_live = false;
        lost(context, Control.link_event, Control.link_status, Control.link_reason);
    }
    Control.link_lost = false;
}

ULONG
WlanTransportTx(const UCHAR *frame, ULONG length)
{
    if (!Control.station_live || Control.tx_broken || !linked()) {
        return TX_NO_FLOWRING;
    }
    if (length < 14 || length > 1518) {
        return TX_BAD_LENGTH;
    }
    NTSTATUS status = wpa2_send_packet(&Control, frame, frame + 14, length - 14, Control.tx_write);
    if (!NT_SUCCESS(status)) {
        // A timeout leaves DMA ownership ambiguous. Do not reuse the TX buffer.
        if (status == STATUS_IO_TIMEOUT || status == STATUS_DEVICE_DATA_ERROR) {
            Control.tx_broken = true;
            Control.link_lost = true;
        }
        return TX_NO_FLOWRING;
    }
    return TX_OK;
}

NTSTATUS
WlanTransportRadio(BOOLEAN enabled)
{
    if (!elbi || !linked()) {
        return STATUS_DEVICE_NOT_READY;
    }
    uint32_t radio = (1u << 16) | (enabled ? 0 : 1u);
    return wlan_set_command(&Control, 37, &radio, sizeof(radio));
}

NTSTATUS
WlanTransportSetKey(ULONG index, const UCHAR *key, const UCHAR *peer, const UCHAR *rsc)
{
    if (!Control.station_live || index > 3 || Control.tx_broken) {
        return STATUS_DEVICE_NOT_READY;
    }
    NTSTATUS status = wpa2_install_key(&Control, key, rsc, peer, index);
    if (NT_SUCCESS(status) && peer != NULL) {
        (void)wlan_set_command(&Control, 121, peer, 6);
    }
    return status;
}
