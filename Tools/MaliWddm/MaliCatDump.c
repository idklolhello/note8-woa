// SPDX-License-Identifier: BSD-2-Clause-Patent
// Print generated Exynos8895MaliWddm.cat as single-line Base64 for host signing.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wincrypt.h>

void mainCRTStartup(void)
{
    static BYTE bytes[16384];
    static CHAR base64[24576];
    HANDLE file = CreateFileW(L"Exynos8895MaliWddm.cat", GENERIC_READ, FILE_SHARE_READ,
                              NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE)
        ExitProcess(GetLastError());

    DWORD length = GetFileSize(file, NULL);
    DWORD got = 0;
    BOOL ok = length > 0 && length <= sizeof(bytes) && ReadFile(file, bytes, length, &got, NULL);
    CloseHandle(file);

    DWORD encoded = sizeof(base64);
    if (!ok || got != length ||
        !CryptBinaryToStringA(bytes, got, CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, base64, &encoded))
        ExitProcess(ERROR_INVALID_DATA);

    static const CHAR prefix[] = "MALI_CATALOG_BASE64=";
    HANDLE output = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD written;
    if (!WriteFile(output, prefix, sizeof(prefix) - 1, &written, NULL) ||
        !WriteFile(output, base64, encoded, &written, NULL) ||
        !WriteFile(output, "\r\n", 2, &written, NULL))
        ExitProcess(GetLastError());

    ExitProcess(0);
}
