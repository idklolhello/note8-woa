# BCM4361 Wi-Fi

[English](README.md) · **Русский**

Драйвер WiFiCx и NetAdapterCx для Galaxy S8 (`dreamlte`) объявляется в UEFI как `ACPI\EXYN8897`. В Windows 11 ARM64 22621 проверены сканирование 2,4/5 ГГц и подключение по WPA2. Ключами WPA2 и DHCP управляет Windows. Драйвер обслуживает кольца прошивки BCM4361.

Запустите из корня репозитория `python3 Tools/build_wifi_driver.py /путь/к/firmware`. В каталоге должен находиться локальный `s8_wlan_fw.h` с прошивкой BCM4361, NVRAM платы и CLM. Для сборки нужны Windows SDK/WDK, WiFiCx 1.0, NetAdapterCx 2.2 и KMDF 1.33. После изменения INF или SYS нужен новый каталог Windows MakeCat. Если уже есть журнал со строкой `WIFI_CATALOG_BASE64`, его можно использовать для подписи командой `python3 Tools/build_wifi_driver.py --catalog-log LOG`.

Код WiFiCx основан на Exynos9820WlanCx из проекта ilyatbn/exynos-woa (`b5696c1`). Условия указаны в [LICENSE.WiFiCx](LICENSE.WiFiCx). Транспорт BCM4361 перенесён из исходников UEFI-8895 под GPL-2.0-only.
