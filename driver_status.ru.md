# Статус драйверов Exynos 8895 для Windows 11 ARM64

[English](driver_status.md) · **Русский**

Таблица описывает проверенные функции на Galaxy S8 (`dreamlte`) с Windows 11 Pro ARM64 22621.1265. Статус запуска устройства и устойчивость под нагрузкой проверяются отдельно.

---

## Проверенные драйверы

| Устройство (ACPI ID) | Драйвер / INF | Версия | Класс | Что работает |
|---|---|---|---|---|
| **UFS-накопитель** (`ACPI\EXYN8895\0`) | `Drivers/Exynos8895Ufs` (`Exynos8895Ufs.inf`) | `0.1.0.0` | `SCSIAdapter` | Загрузка и работа встроенного UFS на эталонной расширенной GPT. |
| **USB-контроллер** (`ACPI\PNP0D10\0`) | Штатный xHCI Windows + `USB\ROOT_HUB30` | Inbox Windows | `USB` | Работает в режиме USB Host. |
| **Тачскрин `sec_ts` (Samsung Y761)** (`ACPI\EXYN8896\0`) | `Drivers/Exynos8895Touch` (`Exynos8895Touch.inf`) | `10.0.22621.1194` | `HIDClass` | Мультитач до 10 одновременных касаний (`HSI2C_23` + `GPA1[0]`), суженные BAR-окна `GPA1` без конфликта с `BTN0`. |
| **Wi-Fi `BCM4361`** (`ACPI\EXYN8897\0`) | `Drivers/Exynos8895Wifi` (`Exynos8895Wifi.inf`) | `0.1.0.0` | `Net` | WiFiCx / NetAdapterCx драйвер PCIe `BCM4361`, сканирование 2.4/5 ГГц и подключение по WPA2. |
| **GPU `Mali-G71 MP20` + Дисплей** (`ACPI\EXYN8898\0`) | `Drivers/Exynos8895MaliWddm` (`Exynos8895MaliWddm.inf`) | `1.0.0.4` | `Display` | **Нестабильно.** WDDM и Mesa Panfrost выводят изображение на панель `1440x2960`, аппаратный D3D11 работает. Возможны чёрные экраны и BSOD. Перед тестом выключите эффекты прозрачности. |
| **Аппаратные кнопки** (`ACPI\EXYN889A\0`) | `Drivers/Exynos8895Buttons` (`Exynos8895Buttons.inf`) | `1.0.0.1` | `HIDClass` | HID-кнопки `Volume+`, `Volume-`, `Power` (перевод в сон) и `Bixby` (`Left GUI`) через GPIO `GPA0`/`GPA2`. |
| **Батарея + RGB LED** (`ACPI\EXYN88B0\0`) | `Drivers/Exynos8895Battery` (`Exynos8895Battery.inf`) | `1.0.0.10` | `Battery` | Fuel gauge `MAX77865`, RGB-переливание индикатора уведомлений (`MAX77865 @ 0x66`) и гашение индикатора при выключении экрана (`GUID_CONSOLE_DISPLAY_STATE`). |

## Подсистемы с особым статусом

- **Modern Standby (`S0 Low Power Idle`):** включён через флаг `LOW_POWER_S0_IDLE_CAPABLE` в `FADT` (`Exynos8895Pkg/Drivers/AcpiPlatformDxe/AcpiPlatformDxe.c`), `powercfg /a` сообщает `Standby (S0 Low Power Idle) Network Connected`.

## Общие требования для всех драйверов

- **Подпись:** локальные пакеты имеют тестовую подпись. Wi-Fi проверяется с `test-cert.pem`, остальные с `cs-cert.pem`. Для установки нужны доверие к соответствующему публичному сертификату и режим тестовой подписи Windows.
- **Mali:** подтверждены вывод изображения и аппаратный D3D11. Постоянные 60 FPS и устранение всех сбоев рабочего стола не заявлены.
- **Modern Standby:** измерения расхода батареи и надёжность пробуждения остаются непроверенными.
- **Сборка UEFI (`out/win11-features/boot-win11.img`):** флаги `-D RTC_BOOT_TRACE=1 -D LOADER_EXEC_TRACE=1 -D LOADER_COUNTER_WORKAROUND=1 -D GPU_ENABLE=1 -D GPU_546MHZ=1`, актуальная проверка DSDT через `python3 Tools/build_acpi.py --check-source`.
