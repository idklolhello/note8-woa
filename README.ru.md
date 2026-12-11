# Sexynos-WOA — Galaxy Note8 (greatlte)

Windows 11 ARM64 на Samsung Galaxy Note8 (SM-N950F, Exynos 8895).
Это дерево — **порт greatlte** проекта [Sexynos-WOA](https://github.com/Lumid-Off/Sexynos-WOA)
(оригинал рассчитан на Galaxy S8 / `dreamlte`), автор порта —
[idklolhello](https://github.com/idklolhello).

[English](README.md) | **Русский**

> Состояние: рабочее приватное дерево. Note8 грузит Windows 11 ARM64 со своей памяти.
> Тач, S Pen, кнопки, батарея, Wi-Fi и Mali-G71 работают на драйверах из этого дерева.
> Точное состояние — в [Docs/GREATLTE.ru.md](Docs/GREATLTE.ru.md).

## Что внутри

| Путь | Содержимое |
| --- | --- |
| `Exynos8895Pkg/` | Пакет EDK II: PEI/DXE, UFS, дисплей, ACPI (DSDT), загрузочное меню |
| `Drivers/` | Драйверы Windows ARM64: UFS, тач, S Pen, кнопки, батарея, Wi-Fi, Mali WDDM |
| `Tools/` | Сборка, инструменты образов, генератор ACPI, сборка драйверов |
| `Docs/` | Гайды по сборке и установке, заметки по фреймбуферу и USB, лог порта greatlte |
| `Install/` | Скрипты для ПК: бэкап, прошивка UEFI, установка драйверов |
| `reference/` | Device tree, извлечённые из `BOOT` самого телефона |

## Проверенная конфигурация

| Компонент | Значение |
| --- | --- |
| Устройство | Galaxy Note8 SM-N950F (`greatlte`), Exynos 8895 |
| Загрузчик | `N950FXXUGDZEA`, разлочен |
| Recovery | TWRP 3.2.3 (`omni_greatlte`) |
| Windows | Windows 11 Pro ARM64 22H2, сборка 22621 |
| Память | Внутренний UFS LUN 0, логический сектор 4096 байт, 15 616 000 секторов |
| Прошивка | Sexynos-WOA EDK II UEFI в разделе `BOOT` |

## Состояние железа (greatlte)

| Что | Статус | Примечание |
| --- | --- | --- |
| UEFI, загрузка с UFS, меню | Работает | Windows / настройки UEFI / TWRP |
| Экран и тач | Работает | 1440x2960, до 10 касаний |
| S Pen (Wacom W9018) | Работает | HID-дигитайзер на опросе, давление и наклон |
| Кнопки | Работают | Громкость, Power, Bixby |
| Батарея и зарядка | Работают | Топливомер, состояние заряда |
| Wi-Fi (BCM4361) | Работает | 2.4/5 ГГц, WPA2 |
| Mali-G71 / D3D11 | Работает, нестабильно | Композиция рабочего стола может уронить GPU |
| USB host (OTG) | **Не работает** | Для S2MM005 нет драйвера переключения ролей |
| Звук, Bluetooth | **Не работают** | Устройств в DSDT пока нет |

## Сборка

Сборка нативная под Windows (MSYS2 + ARM GNU toolchain + EDK II) либо в WSL.
См. [Docs/BUILD.ru.md](Docs/BUILD.ru.md) и [Docs/BUILD.md](Docs/BUILD.md).

Быстрая проверка дерева:

```sh
EDK2_DIR=/c/edk2 PACKAGES_PATH_OVERRIDE="@workspace" ./build.sh -D PLATFORM_GREATLTE=1
```

`PLATFORM_GREATLTE=1` включает плату Note8. По умолчанию `0` — остаётся `dreamlte`.

## Установка

Начни с [Docs/INSTALL.ru.md](Docs/INSTALL.ru.md), затем прочитай
[Docs/GREATLTE.ru.md](Docs/GREATLTE.ru.md) — там отличия Note8: разметка GPT,
FAT-раздел `WIN_DATA` с WinPE и офлайн-проходы WinPE для драйверов.

Установщик одной командой описан в [Install/README.md](Install/README.md):

```powershell
.\Install\install-windows.ps1 -Iso D:\win11arm64.iso -Yes
```

Он делает бэкап телефона, при желании пересобирает GPT (стирает Android),
собирает WinPE с UFS-драйвером из твоего ISO, кладёт медиа на `WIN_DATA`,
прошивает UEFI в `BOOT` и перезагружает в автоматическую установку.

В `Install/` есть и отдельные скрипты. Они пишут на телефон только после явного
`-Yes` / подтверждения и всегда сначала проверяют кодовое имя устройства
и раздел.

В `prebuilt/` лежат образ UEFI, BCD для WinPE и пакеты драйверов, подписанные
тестовым сертификатом проекта, — установщик работает без сборки EDK2 и WDK.
Там только публичные результаты сборки, приватного ключа нет.

## Чего в репозитории нет

Специально исключено — авторские права или секреты:

- образы Windows (`install.esd`, `install.wim`, `boot.wim`) и WinPE;
- библиотеки Mali UMD из прошивки Samsung;
- дерево Windows SDK/WDK из NuGet;
- **приватный ключ** тестовой подписи драйверов (`*.pfx`, `*.p12`);
- прошивки Samsung/Broadcom из телефона (`/vendor/firmware`, прошивка S Pen);
- полные бэкапы разделов.

`reference/greatlte.dt` и `reference/dreamlte.dt` — скомпилированные device tree
из прошивки телефона. Они оставлены, потому что каждый регистр в этом порте
взят именно оттуда.

## Благодарности

Основа — [Sexynos-WOA](https://github.com/Lumid-Off/Sexynos-WOA) (Lumid).
Device tree и факты о железе — из открытых исходников ядра Samsung и прошивки
телефона. Windows и Windows SDK/WDK — собственность Microsoft.

## Лицензия

MIT на работу по порту greatlte — см. [LICENSE](LICENSE). Файлы из EDK2
сохраняют свои заголовки `BSD-2-Clause-Patent`; сторонняя прошивка и образы
Windows не распространяются. Подробности — в [NOTICE](NOTICE).

Если делаешь сборку на этом порте, оставляй копирайт: установленная Windows
показывает `idklolhello` как OEM (`Параметры → Система → О системе`) — это и
есть требуемая атрибуция.
