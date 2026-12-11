# BCM4361 Wi-Fi

**English** · [Русский](README.ru.md)

The WiFiCx/NetAdapterCx driver for Galaxy S8 (`dreamlte`) is exposed by UEFI as `ACPI\EXYN8897`. Tests confirmed 2.4/5 GHz scanning and WPA2 connections in Windows 11 ARM64 22621. Windows manages WPA2 keys and DHCP. The driver manages the BCM4361 firmware rings.

Run `python3 Tools/build_wifi_driver.py /path/to/firmware` from the repo root. The directory must contain local `s8_wlan_fw.h` with BCM4361 firmware, board NVRAM and CLM. The build uses the Windows SDK/WDK, WiFiCx 1.0, NetAdapterCx 2.2 and KMDF 1.33. A new INF or SYS needs a new matching catalog from Windows MakeCat. If you already have a build log with `WIFI_CATALOG_BASE64`, the existing signing workflow is `python3 Tools/build_wifi_driver.py --catalog-log LOG`.

The WiFiCx code uses the Exynos9820WlanCx base from ilyatbn/exynos-woa (`b5696c1`). The terms are in [LICENSE.WiFiCx](LICENSE.WiFiCx). The BCM4361 transport was imported from the GPL-2.0-only UEFI-8895 sources.
