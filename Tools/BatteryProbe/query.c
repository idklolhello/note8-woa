// SPDX-License-Identifier: BSD-2-Clause-Patent
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winioctl.h>
#include <setupapi.h>
#include <poclass.h>

static const GUID BatteryGuid = {0x72631e54, 0x78a4, 0x11d0, {0xbc,0xf7,0,0xaa,0,0xb7,0xb3,0x2a}};
static const WCHAR BatteryId[] = L"ACPI\\EXYN88B0\\0";

static void PrintValue(const char *name, DWORD value)
{
    char buffer[80];
    DWORD length = 0, written;
    const char *digits = "0123456789ABCDEF";
    for (; *name; name++)
        buffer[length++] = *name;
    buffer[length++] = '=';
    for (int shift = 28; shift >= 0; shift -= 4)
        buffer[length++] = digits[(value >> shift) & 15];
    buffer[length++] = '\r';
    buffer[length++] = '\n';
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), buffer, length, &written, NULL);
}

void mainCRTStartup(void)
{
    HDEVINFO list = SetupDiGetClassDevsW(&BatteryGuid, NULL, NULL, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (list == INVALID_HANDLE_VALUE) {
        PrintValue("ENUM_ERROR", GetLastError());
        ExitProcess(1);
    }
    for (DWORD i = 0;; i++) {
        SP_DEVICE_INTERFACE_DATA iface = {sizeof(iface)};
        SP_DEVINFO_DATA node = {sizeof(node)};
        static BYTE storage[2048];
        WCHAR instance[128];
        PSP_DEVICE_INTERFACE_DETAIL_DATA_W detail = (PSP_DEVICE_INTERFACE_DETAIL_DATA_W)storage;
        detail->cbSize = sizeof(*detail);
        if (!SetupDiEnumDeviceInterfaces(list, NULL, &BatteryGuid, i, &iface))
            break;
        if (!SetupDiGetDeviceInterfaceDetailW(list, &iface, detail, sizeof(storage), NULL, &node) ||
            !SetupDiGetDeviceInstanceIdW(list, &node, instance, ARRAYSIZE(instance), NULL) ||
            lstrcmpiW(instance, BatteryId) != 0)
            continue;

        HANDLE file = CreateFileW(detail->DevicePath, GENERIC_READ | GENERIC_WRITE,
                                  FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
        if (file == INVALID_HANDLE_VALUE) {
            PrintValue("OPEN_ERROR", GetLastError());
            break;
        }
        DWORD returned, wait = 0, tag;
        BATTERY_INFORMATION info;
        BATTERY_STATUS state;
        if (DeviceIoControl(file, IOCTL_BATTERY_QUERY_TAG, &wait, sizeof(wait), &tag, sizeof(tag), &returned, NULL) &&
            returned == sizeof(tag) && tag != 0) {
            BATTERY_QUERY_INFORMATION query = {tag, BatteryInformation, 0};
            BATTERY_WAIT_STATUS watch = {tag, 0, 0, 0, 0};
            if (DeviceIoControl(file, IOCTL_BATTERY_QUERY_INFORMATION, &query, sizeof(query),
                                &info, sizeof(info), &returned, NULL) && returned == sizeof(info) &&
                DeviceIoControl(file, IOCTL_BATTERY_QUERY_STATUS, &watch, sizeof(watch),
                                &state, sizeof(state), &returned, NULL) && returned == sizeof(state)) {
                PrintValue("TAG", tag);
                PrintValue("DESIGN_MWH", info.DesignedCapacity);
                PrintValue("FULL_MWH", info.FullChargedCapacity);
                PrintValue("VOLTAGE_MV", state.Voltage);
                PrintValue("CAPACITY_MWH", state.Capacity);
                PrintValue("POWER_STATE", state.PowerState);
                CloseHandle(file);
                SetupDiDestroyDeviceInfoList(list);
                ExitProcess(0);
            }
        }
        PrintValue("BATTERY_QUERY_ERROR", GetLastError());
        CloseHandle(file);
        break;
    }
    SetupDiDestroyDeviceInfoList(list);
    ExitProcess(1);
}
