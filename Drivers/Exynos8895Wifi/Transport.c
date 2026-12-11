// SPDX-License-Identifier: GPL-2.0-only
// One-shot BCM4361 transport probe for Windows on Galaxy S8 (dreamlte).

#include <ntddk.h>
#include <bcrypt.h>
#include <stdbool.h>
#include <stdint.h>
#include "WlanRegisters.h"

typedef NTSTATUS WLAN_STATUS;
typedef WCHAR WLAN_CHAR;

#define WLAN_ERROR(status) (!NT_SUCCESS(status))
#define WLAN_SUCCESS STATUS_SUCCESS
#define WLAN_TIMEOUT STATUS_IO_TIMEOUT
#define WLAN_NOT_FOUND STATUS_DEVICE_NOT_CONNECTED
#define WLAN_UNSUPPORTED STATUS_NOT_SUPPORTED
#define WLAN_DEVICE_ERROR STATUS_IO_DEVICE_ERROR
#define WLAN_BAD_BUFFER_SIZE STATUS_INVALID_BUFFER_SIZE
#define WLAN_COMPROMISED_DATA STATUS_DEVICE_DATA_ERROR
#define WLAN_NOT_READY STATUS_DEVICE_NOT_READY

#define WLAN_FIRMWARE_TEST
#define WLAN_CONTROL_TEST

static volatile uint8_t *elbi, *pcs, *phy, *dbi, *cfg, *pmu, *sysreg;
static volatile uint8_t *cmu_fsys1, *cmu_top, *gpj1, *bcm_bar0, *bcm_bar2;

static const struct {
    ULONG Physical;
    SIZE_T Length;
    volatile uint8_t **Address;
} Resources[] = {
    {ELBI_PA, 0x1000, &elbi}, {PCS_PA, 0x1000, &pcs}, {PHY_PA, 0x1000, &phy},
    {DBI_PA, 0x1000, &dbi}, {CFG_PA, 0x1000, &cfg}, {PMU_PA, 0x1000, &pmu},
    {SYSREG_FSYS1_PA, 0x2000, &sysreg}, {CMU_FSYS1_PA, 0x3000, &cmu_fsys1},
    {CMU_TOP_PA, 0x3000, &cmu_top}, {GPJ1_PA, 0x1000, &gpj1},
    {BCM_BAR0_CPU, BCM_BAR0_SIZE, &bcm_bar0}, {BCM_BAR2_CPU, BCM_BAR2_SIZE, &bcm_bar2},
};

static PVOID DmaAllocation;
static WCHAR ProbeLog[2048];
static ULONG LogLength;

#include "WlanTransport.h"

static WLAN_BSS ScanResults[WLAN_MAX_BSS_ENTRIES];
static unsigned ScanResultCount;
static UCHAR JoinSsid[32];
static unsigned JoinSsidLength;
static bool ProbeWpa2;
static UCHAR JoinPmk[32];
static bool JoinPmkPresent;
static ULONG Wpa2LeaseConfirmed;

/* Return RSN capabilities, or -1 if the peer cannot use the WPA2 test. */
static int
wpa2_rsn_capabilities(const struct scan_bss *entry)
{
    static const UCHAR ccmp[4] = {0, 0x0f, 0xac, 4};
    static const UCHAR psk[4] = {0, 0x0f, 0xac, 2};
    const UCHAR *ie = entry->InformationElements;
    unsigned limit = entry->IeLength;
    for (unsigned offset = 0; offset + 2 <= limit;) {
        unsigned type = ie[offset];
        unsigned length = ie[offset + 1];
        offset += 2;
        if (length > limit - offset) {
            break;
        }
        if (type == 48 && length >= 18) {
            const UCHAR *rsn = ie + offset;
            unsigned pairwise_count = rsn[6] | ((unsigned)rsn[7] << 8);
            if (rsn[0] != 1 || rsn[1] != 0 ||
                RtlCompareMemory(rsn + 2, ccmp, 4) != 4 ||
                pairwise_count > (length - 10) / 4) {
                return -1;
            }
            bool pairwise_ccmp = false;
            for (unsigned i = 0; i < pairwise_count; i++) {
                pairwise_ccmp |= RtlCompareMemory(rsn + 8 + i * 4, ccmp, 4) == 4;
            }
            unsigned akm = 8 + 4 * pairwise_count;
            unsigned akm_count = rsn[akm] | ((unsigned)rsn[akm + 1] << 8);
            if (!pairwise_ccmp || akm_count > (length - akm - 2) / 4) {
                return -1;
            }
            unsigned capabilities = akm + 2 + 4 * akm_count;
            int flags = capabilities + 2 <= length
                      ? rsn[capabilities] | ((int)rsn[capabilities + 1] << 8) : 0;
            if (flags & 0x40) {
                return -1;  /* This test cannot negotiate mandatory PMF. */
            }
            for (unsigned i = 0; i < akm_count; i++) {
                if (RtlCompareMemory(rsn + akm + 2 + i * 4, psk, 4) == 4) {
                    return flags;
                }
            }
            return -1;
        }
        offset += length;
    }
    return -1;
}

static const struct scan_bss *
find_join_bss(void)
{
    const struct scan_bss *best = NULL;
    for (unsigned i = 0; i < ScanResultCount; i++) {
        const struct scan_bss *entry = &ScanResults[i];
        if (entry->SsidLength == JoinSsidLength &&
            (entry->Capability & 0x0001) && entry->Channel && entry->Chanspec &&
            RtlCompareMemory(entry->Ssid, JoinSsid, JoinSsidLength) == JoinSsidLength &&
            (ProbeWpa2 ? wpa2_rsn_capabilities(entry) >= 0 : !(entry->Capability & 0x0010)) &&
            (best == NULL || entry->Rssi > best->Rssi)) {
            best = entry;
        }
    }
    return best;
}


static uint16_t
scan_le16(const volatile uint8_t *value)
{
    return (uint16_t)(value[0] | ((uint16_t)value[1] << 8));
}

static void
record_bss(const volatile uint8_t *data, unsigned length)
{
    if (length < 128) {
        return;
    }
    unsigned offset = scan_le16(data + 116);
    const volatile uint8_t *size = data + 120;
    uint32_t bytes = (uint32_t)size[0] | ((uint32_t)size[1] << 8) |
                     ((uint32_t)size[2] << 16) | ((uint32_t)size[3] << 24);
    if (offset < 128 || offset > length || bytes > length - offset ||
        bytes > sizeof(ScanResults[0].InformationElements)) {
        return;
    }

    unsigned index = 0;
    for (; index < ScanResultCount; index++) {
        unsigned i = 0;
        while (i < 6 && ScanResults[index].Bssid[i] == data[8 + i]) {
            i++;
        }
        if (i == 6 && ScanResults[index].Chanspec == scan_le16(data + 72)) {
            break;
        }
    }
    if (index == RTL_NUMBER_OF(ScanResults)) {
        return;
    }
    struct scan_bss *entry = &ScanResults[index];
    RtlZeroMemory(entry, sizeof(*entry));
    for (unsigned i = 0; i < 6; i++) {
        entry->Bssid[i] = data[8 + i];
    }
    entry->SsidLength = data[18];
    entry->Channel = data[88];
    entry->Chanspec = scan_le16(data + 72);
    entry->Capability = scan_le16(data + 16);
    entry->BeaconInterval = scan_le16(data + 14);
    entry->Rssi = (SHORT)scan_le16(data + 78);
    entry->IeLength = (USHORT)bytes;
    for (unsigned i = 0; i < entry->SsidLength; i++) {
        entry->Ssid[i] = data[19 + i];
    }
    for (unsigned i = 0; i < bytes; i++) {
        entry->InformationElements[i] = data[offset + i];
    }
    if (index == ScanResultCount) {
        ScanResultCount++;
    }
}

static void
print(const WCHAR *message)
{
    while (*message != 0 && LogLength + 1 < RTL_NUMBER_OF(ProbeLog)) {
        ProbeLog[LogLength++] = *message++;
    }
    ProbeLog[LogLength] = 0;
}

static void
print_hex(const WCHAR *label, uint32_t value)
{
    const WCHAR digits[] = L"0123456789ABCDEF";
    WCHAR display[] = L"0x00000000\r\n";

    for (unsigned i = 0; i < 8; i++) {
        display[2 + i] = digits[(value >> (28 - 4 * i)) & 0xf];
    }
    print(label);
    print(display);
}

static void
delay(ULONG microseconds)
{
    if (microseconds < 1000) {
        KeStallExecutionProcessor(microseconds);
    } else {
        LARGE_INTEGER duration;
        duration.QuadPart = -(LONGLONG)microseconds * 10;
        KeDelayExecutionThread(KernelMode, FALSE, &duration);
    }
}

static uint32_t
rd(volatile uint8_t *base, uint32_t offset)
{
    return READ_REGISTER_ULONG((volatile ULONG *)(base + offset));
}

static void
wr(volatile uint8_t *base, uint32_t offset, uint32_t value)
{
    WRITE_REGISTER_ULONG((volatile ULONG *)(base + offset), value);
}

static void
maintain_dma_cache(volatile uint8_t *address, SIZE_T length, bool clean)
{
    // The entire arena is mapped uncached.
    UNREFERENCED_PARAMETER(address);
    UNREFERENCED_PARAMETER(length);
    UNREFERENCED_PARAMETER(clean);
    KeMemoryBarrier();
}

static WLAN_STATUS
allocate_dma(SIZE_T size, volatile uint8_t **arena, uint32_t *physical)
{
    // Direct mapping, within bank 0 below 4 GiB. This diagnostic has no IOMMU.
    PHYSICAL_ADDRESS lowest, highest, boundary;
    lowest.QuadPart = 0x80000000;
    highest.QuadPart = 0xbc7fffff;
    boundary.QuadPart = 0;
    DmaAllocation = MmAllocateContiguousMemorySpecifyCache(
        size, lowest, highest, boundary, MmNonCached);
    if (DmaAllocation == NULL) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    *arena = DmaAllocation;
    *physical = MmGetPhysicalAddress(DmaAllocation).LowPart;
    return STATUS_SUCCESS;
}

#include "WlanHardware.h"

static BOOLEAN
MatchRegistryString(HANDLE key, PCWSTR value, PCWSTR expected)
{
    union {
        KEY_VALUE_PARTIAL_INFORMATION Alignment;
        UCHAR Bytes[160];
    } buffer;
    UNICODE_STRING name, actual, expectedString;
    ULONG length;

    RtlInitUnicodeString(&name, value);
    NTSTATUS status = ZwQueryValueKey(key, &name, KeyValuePartialInformation,
                                    buffer.Bytes, sizeof(buffer.Bytes), &length);
    KEY_VALUE_PARTIAL_INFORMATION *info = &buffer.Alignment;
    if (!NT_SUCCESS(status) || info->Type != REG_SZ ||
        info->DataLength < sizeof(WCHAR) || info->DataLength % sizeof(WCHAR) ||
        info->DataLength > sizeof(buffer.Bytes) - FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data)) {
        return FALSE;
    }
    actual.Buffer = (WCHAR *)info->Data;
    actual.Length = (USHORT)(info->DataLength - sizeof(WCHAR));
    actual.MaximumLength = (USHORT)info->DataLength;
    RtlInitUnicodeString(&expectedString, expected);
    return RtlEqualUnicodeString(&actual, &expectedString, FALSE);
}

static BOOLEAN
MatchSmbiosString(const UCHAR *begin, const UCHAR *end, UCHAR index, PCSTR expected)
{
    if (!index) {
        return FALSE;
    }
    while (begin < end && *begin) {
        const UCHAR *text = begin;
        while (begin < end && *begin) {
            begin++;
        }
        if (--index == 0) {
            while (text < begin && *expected && *text == (UCHAR)*expected) {
                text++;
                expected++;
            }
            return text == begin && *expected == '\0';
        }
        if (begin < end) {
            begin++;
        }
    }
    return FALSE;
}

static BOOLEAN
MatchRawSmbios(void)
{
    static UCHAR table[4096];
    ULONG length;
    if (!NT_SUCCESS(ExGetSystemFirmwareTable(0x52534d42u, 0, table, sizeof(table), &length)) ||
        length < 8 || length > sizeof(table) || le32(table + 4) > length - 8) {
        return FALSE;
    }
    const UCHAR *record = table + 8;
    const UCHAR *end = record + le32(table + 4);
    BOOLEAN bios = FALSE, product = FALSE;

    while (end - record >= 4 && record[1] >= 4 && record[1] <= end - record) {
        const UCHAR *strings = record + record[1];
        const UCHAR *next = strings;
        while (end - next > 1 && (next[0] || next[1])) {
            next++;
        }
        if (end - next < 2) {
            break;
        }
        if (record[0] == 0 && record[1] > 4) {
            bios = MatchSmbiosString(strings, next + 1, record[4], "UEFI-8895");
        } else if (record[0] == 1 && record[1] > 5) {
            // Accept both boards this driver ships for: S8 (dreamlte) and Note8 (greatlte).
            product = MatchSmbiosString(strings, next + 1, record[5], "Galaxy S8 (dreamlte)") ||
                      MatchSmbiosString(strings, next + 1, record[5], "Galaxy Note8 (greatlte)");
        }
        record = next + 2;
    }
    return bios && product;
}

static BOOLEAN
IsDreamlte(void)
{
    UNICODE_STRING path;
    OBJECT_ATTRIBUTES attributes;
    HANDLE key;
    RtlInitUnicodeString(&path, L"\\Registry\\Machine\\HARDWARE\\DESCRIPTION\\System\\BIOS");
    InitializeObjectAttributes(&attributes, &path, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    if (NT_SUCCESS(ZwOpenKey(&key, KEY_QUERY_VALUE, &attributes))) {
        BOOLEAN match = MatchRegistryString(key, L"BIOSVendor", L"UEFI-8895") &&
                        (MatchRegistryString(key, L"SystemProductName", L"Galaxy S8 (dreamlte)") ||
                         MatchRegistryString(key, L"SystemProductName", L"Galaxy Note8 (greatlte)"));
        ZwClose(key);
        if (match) {
            return TRUE;
        }
    }
    return MatchRawSmbios();
}


static NTSTATUS
MapWlanResources(void)
{
    if (!IsDreamlte()) {
        print(L"SMBIOS platform check failed.\r\n");
        return STATUS_NOT_SUPPORTED;
    }

    ULONG mapped = 0;
    NTSTATUS status = STATUS_INSUFFICIENT_RESOURCES;
    for (; mapped < RTL_NUMBER_OF(Resources); mapped++) {
        PHYSICAL_ADDRESS address;
        address.QuadPart = Resources[mapped].Physical;
        *Resources[mapped].Address = MmMapIoSpaceEx(
            address, Resources[mapped].Length, PAGE_READWRITE | PAGE_NOCACHE);
        if (*Resources[mapped].Address == NULL) {
            print_hex(L"Unable to map MMIO base: ", Resources[mapped].Physical);
            break;
        }
    }
    if (mapped == RTL_NUMBER_OF(Resources)) {
        return STATUS_SUCCESS;
    }
    while (mapped != 0) {
        mapped--;
        MmUnmapIoSpace((PVOID)*Resources[mapped].Address, Resources[mapped].Length);
        *Resources[mapped].Address = NULL;
    }
    return status;
}

static NTSTATUS
StopAndUnmap(void)
{
    stop_wlan_hardware();
    NTSTATUS status = STATUS_SUCCESS;
    if (DmaAllocation != NULL) {
        delay(10000);
        if ((rd(gpj1, 4) & ((1u << 2) | (1u << 3))) == 0) {
            MmFreeContiguousMemory(DmaAllocation);
            DmaAllocation = NULL;
        } else {
            print(L"WLAN reset readback failed. DMA allocation retained until reboot.\r\n");
            status = STATUS_IO_DEVICE_ERROR;
        }
    }
    for (ULONG i = RTL_NUMBER_OF(Resources); i != 0; i--) {
        MmUnmapIoSpace((PVOID)*Resources[i - 1].Address, Resources[i - 1].Length);
        *Resources[i - 1].Address = NULL;
    }
    return status;
}

ULONG
WlanTransportResourceBit(PHYSICAL_ADDRESS address, ULONG length)
{
    for (ULONG i = 0; i < RTL_NUMBER_OF(Resources); i++) {
        if (address.QuadPart == Resources[i].Physical && length == Resources[i].Length) {
            return 1u << i;
        }
    }
    return 0;
}

ULONG
WlanTransportResourceMask(void)
{
    return (1u << RTL_NUMBER_OF(Resources)) - 1;
}

NTSTATUS
WlanTransportStart(UCHAR mac[6])
{
    if (DmaAllocation != NULL || elbi != NULL) {
        return STATUS_DEVICE_BUSY;
    }
    NTSTATUS status = MapWlanResources();
    if (NT_SUCCESS(status)) {
        status = start_wlan_hardware();
        if (NT_SUCCESS(status)) {
            const char request[] = "cur_etheraddr";
            unsigned count;
            int firmwareStatus;
            status = wlan_ioctl(&Control, GET_VAR, request, sizeof(request), sizeof(request),
                                &count, &firmwareStatus);
            if (NT_SUCCESS(status)) {
                if (firmwareStatus || count < 6) {
                    status = STATUS_DEVICE_DATA_ERROR;
                } else {
                    for (unsigned i = 0; i < 6; i++) {
                        mac[i] = Control.arena[REPLY_OFFSET + i];
                    }
                    const UCHAR zero[6] = {0};
                    if ((mac[0] & 1) || RtlCompareMemory(mac, zero, sizeof(zero)) == sizeof(zero)) {
                        status = STATUS_DEVICE_DATA_ERROR;
                    }
                }
            }
        }
        if (!NT_SUCCESS(status)) {
            StopAndUnmap();
        }
    }
    return status;
}

NTSTATUS
WlanTransportScan(const WLAN_BSS **entries, ULONG *count)
{
    *entries = NULL;
    *count = 0;
    if (elbi == NULL) {
        return STATUS_DEVICE_NOT_READY;
    }
    NTSTATUS status = wlan_escan(&Control);
    if (NT_SUCCESS(status)) {
        *entries = ScanResults;
        *count = ScanResultCount;
    }
    return status;
}

void
WlanTransportStop(void)
{
    if (elbi != NULL) {
        StopAndUnmap();
    }
}

#include "StationTransport.h"
