[English](README.md) | **Русский**

# Помощники установки

Скрипты на ПК для порта greatlte (Galaxy Note8). Работают с телефоном
через `adb`, пока он в **TWRP**. Каждый скрипт проверяет
`ro.product.device == greatlte` и ищет разделы по имени. Без `-Yes`
только проверяют и печатают план (dry run).

| Скрипт | Что делает |
| --- | --- |
| `install-windows.ps1` | Полная установка с нуля: бэкап, пересборка GPT, WinPE из ISO, медиа на `WIN_DATA`, UEFI в `BOOT`, перезагрузка в WinPE. |
| `flash-boot.ps1` | Только прошивка `boot-greatlte.img` в `BOOT` (бэкап `BOOT`/`EFS`/`RECOVERY`, проверка чтением). `-Restore -Yes` возвращает бэкап. |
| `install-drivers.ps1` | Установка пакета драйверов в офлайн-образ Windows через проход WinPE. |
| `winpe/install-windows.cmd` | Сторона WinPE полной установки: формат, `dism /Apply-Image`, `bcdboot`, драйверы, сертификат, перезагрузка. |
| `winpe/install-drivers.cmd` | Сторона WinPE прохода драйверов: `dism /Add-Driver`, переустановка Wi-Fi, восстановление BCD, перезагрузка. |

## Что в `../prebuilt`

Репозиторий содержит результаты сборки, чтобы не собирать EDK2 и WDK:

```
prebuilt/boot-greatlte.img      образ UEFI для BOOT (exynos8895 greatlte)
prebuilt/bcd/BCD.winpe          BCD, который грузит WinPE из \sources\boot.wim
prebuilt/note8-woa-code.cer     открытый тестовый сертификат (без ключа)
prebuilt/drivers/ufs/           UFS-драйвер (boot-start) + копия сертификата
prebuilt/drivers/touch|pen|buttons|battery|wifi/
```

Всё подписано `note8-woa-code.cer`. Приватного ключа в репозитории нет.

Драйвер Mali не поставляется: его библиотеки берутся из прошивки Samsung.
Собери сам через `Tools/`, если нужен.

## Полная установка с нуля

Нужен ПК на Windows, `adb`, PowerShell от администратора и ISO Windows 11
**ARM64** (x64 не загрузится на этом телефоне).

```powershell
.\Install\install-windows.ps1 -Iso D:\win11arm64.iso            # dry run
.\Install\install-windows.ps1 -Iso D:\win11arm64.iso -Yes       # установка
```

Android остаётся. Чтобы стереть Android и пересобрать GPT (как на эталонном
телефоне):

```powershell
.\Install\install-windows.ps1 -Iso D:\win11arm64.iso `
    -CreatePartitions -ConfirmErase "ERASE NOTE8" -Yes
```

Что делает скрипт по порядку:

1. проверяет `greatlte`, сектор 4096 байт, наличие `sgdisk`, `mkfs.fat`,
   `awk`, `dd` в TWRP;
2. бэкапит `EFS`, `BOOT`, `RECOVERY` и GPT в `Install\backup`;
3. при `-CreatePartitions`: удаляет `SYSTEM`…`USERDATA` и создаёт
   `WIN_DATA` (FAT32), `ESP` и `WIN` как на эталонном телефоне;
4. монтирует ISO, выбирает индекс **arm64 Pro**, экспортирует в
   `install.esd` (должен быть меньше 4 ГиБ для FAT32);
5. копирует `boot.wim`, внедряет UFS-драйвер, тестовый сертификат и
   `startnet.cmd`, который запускает `install.cmd`;
6. копирует медиа + драйверы + `install.cmd` на `WIN_DATA`;
7. прошивает `prebuilt\boot-greatlte.img` в `BOOT` и проверяет запись;
8. перезагружается. WinPE форматирует `WIN` в NTFS, применяет образ,
   запускает `bcdboot` на `WIN_DATA`, ставит все пакеты, импортирует
   сертификат, включает `testsigning`/`nointegritychecks`, отключает
   сетевую страницу OOBE, ставит `OverlayTestMode=5` для Mali,
   затем перезагружается в Windows.

Первая загрузка продолжается в OOBE; тач и S Pen там работают.

## Проход только драйверов

```powershell
.\Install\install-drivers.ps1            # dry run
.\Install\install-drivers.ps1 -Yes       # установка + перезагрузка в WinPE
```

Монтирует `WIN_DATA`, сохраняет рабочий BCD в `bak-pen`, кладёт пакет в
`drivers\`, пишет `install.cmd` (CRLF) и `part.txt`, подменяет BCD на
`prebuilt\bcd\BCD.winpe` и перезагружается. WinPE сначала восстанавливает
BCD Windows, ставит пакеты в офлайн-образ на `Y:`, удаляет устаревший ключ
`Enum\ACPI\EXYN8897` (Wi-Fi) и перезагружается.

## Зачем WinPE

USB в Windows на этом порте не работает (нет драйвера S2MM005), поэтому
пути `adb`/`pnputil` в запущенную систему нет. Раздел FAT `WIN_DATA`
одновременно служит носителем WinPE.

Правила, на которых теряли время:

- `.cmd` файлы должны быть в CRLF, иначе ломаются `goto` и метки;
- офлайн-кусты читаются как `ControlSet001`, не `CurrentControlSet`;
- в WinPE `ESP` = `A:`, `WIN` = `Y:`, `WIN_DATA` = `W:` **только на
  эталонной разметке** — скрипты назначают `Y:` сами, не доверяя буквам;
- никогда не использовать `diskpart remove letter=`;
- бэкап и проверка чтением — до любой записи.

## Восстановление

Бэкапы `BOOT`, `EFS`, `RECOVERY` и GPT лежат в `Install\backup`
(игнорируется git). `.\Install\flash-boot.ps1 -Restore -Yes` пишет `BOOT`
обратно. Полное восстановление Android требует стоковую прошивку в Odin —
этот репозиторий её не содержит и не может.

[English version](README.md)
