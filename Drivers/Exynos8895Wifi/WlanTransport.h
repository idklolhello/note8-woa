// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#define WLAN_MAX_BSS_ENTRIES 64
#define WLAN_MAX_BSS_IES 768

typedef struct scan_bss {
    UCHAR Bssid[6];
    UCHAR SsidLength;
    UCHAR Channel;
    USHORT Chanspec;
    USHORT Capability;
    SHORT Rssi;
    USHORT IeLength;
    UCHAR Ssid[32];
    UCHAR InformationElements[WLAN_MAX_BSS_IES];
#ifdef WLAN_NATIVE
    USHORT BeaconInterval;
#endif
} WLAN_BSS;

ULONG WlanTransportResourceBit(PHYSICAL_ADDRESS address, ULONG length);
ULONG WlanTransportResourceMask(void);
NTSTATUS WlanTransportStart(UCHAR mac[6]);
NTSTATUS WlanTransportScan(const WLAN_BSS **entries, ULONG *count);
void WlanTransportStop(void);

#ifdef WLAN_NATIVE
#define SCAN_OK 0
#define JOIN_OK 0
#define JOIN_SETUP_FAILED 1
#define JOIN_TIMEOUT 2
#define TX_OK 0
#define TX_NO_FLOWRING 1
#define TX_BAD_LENGTH 3
#define RSN_IE_ID 48
#define RSN_IE_MAX 64
#define WLAN_ASSOC_IES_MAX 1024
#define WLC_E_DEAUTH_IND 6
#define WLC_E_DISASSOC_IND 11

typedef void WLAN_RX_FN(void *context, const UCHAR *frame, ULONG length);
typedef void WLAN_LINK_FN(void *context, ULONG event, ULONG status, ULONG reason);

typedef struct {
    UCHAR Bssid[6], SsidLen, Ssid[32];
    USHORT Chanspec;
    BOOLEAN Rsn;
} WLAN_CONNECT, *PWLAN_CONNECT;

typedef struct {
    LONG SetSsid;
    ULONG Flags;
    USHORT ReqCap, ReqListen, RespCap, RespStatus, RespAid;
    ULONG ReqIesLen, RespIesLen;
    UCHAR ReqIes[WLAN_ASSOC_IES_MAX], RespIes[WLAN_ASSOC_IES_MAX];
    BOOLEAN FlowOpen;
} WLAN_ASSOC_INFO, *PWLAN_ASSOC_INFO;

void WlanTransportPoll(WLAN_RX_FN *receive, WLAN_LINK_FN *lost, void *context);
ULONG WlanTransportConnect(const UCHAR mac[6], const WLAN_CONNECT *request, WLAN_ASSOC_INFO *result);
ULONG WlanTransportTx(const UCHAR *frame, ULONG length);
NTSTATUS WlanTransportRadio(BOOLEAN enabled);
NTSTATUS WlanTransportDisconnect(void);
NTSTATUS WlanTransportSetKey(ULONG index, const UCHAR *key, const UCHAR *peer, const UCHAR *rsc);
#endif
