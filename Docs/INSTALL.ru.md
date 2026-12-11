# Установка Windows на Galaxy S8

[English](INSTALL.md) · **Русский** · [README](../README.ru.md)

Нужен разблокированный **Galaxy S8 на Exynos (`dreamlte`)**, рабочий TWRP и ADB, собственный образ Windows 11 Pro **ARM64 22H2 (22621.1265)** и ARM64 WinPE, который загружается на S8 и видит его UFS с подходящим драйвером. Подготовьте [образ BOOT и подписанные пакеты](BUILD.ru.md). В чистом клоне нет установочного образа Windows, готового WinPE и закрытых ключей.

В архиве расширенного ESP находится ARM64 `bootmgfw.efi` **10.0.22621.5337**. У подготовленного пропатченного `winload.efi` PE-ресурс версии показывает **10.0.22621.1194**. Встроенный в UEFI резервный `BOOTAA64.EFI` имеет версию **10.0.22621.1**. Это версии файлов из эталонных артефактов. Версия установленной ОС — **22621.1265**. Обход таймера зависит от конкретного бинарника загрузчика. Другие сборки ОС и сочетания загрузчиков не проверены.

## 1. Recovery и разметка

Сохраните на хост пользовательские файлы, BOOT и обе копии GPT. Расширенная схема занимает разделы Android SYSTEM, PRODUCT, VENDOR и USERDATA. Проверьте, что TWRP загружается из RECOVERY.

```sh
adb devices -l
adb shell 'getprop ro.product.device; getprop ro.bootloader; cat /proc/partitions'
adb shell 'readlink -f /dev/block/by-name/BOOT; readlink -f /dev/block/by-name/RECOVERY'
adb shell 'blockdev --getss /dev/block/sda; blockdev --getsize64 /dev/block/sda'
```

Эталонный UFS LUN имеет **15 616 000 логических секторов по 4096 байт**. Проверьте устройство, размер, обе GPT и экстенты в редакторе разделов recovery. При другой геометрии сначала адаптируйте разметку и диапазоны записи драйвера UFS.

| Имя GPT | Первый LBA | Последний LBA | ФС | Эталонный узел |
| --- | ---: | ---: | --- | --- |
| `WIN_DATA` | 55168 | 3895167 | NTFS | `sda17` |
| `ESP` | 4149888 | 4215423 | FAT16 | `sda26` |
| `WIN` | 4215424 | 15615994 | NTFS | `sda27` |

На заводской разметке замените экстенты SYSTEM, PRODUCT и VENDOR на один Microsoft Basic Data `WIN_DATA`. На месте USERDATA создайте EFI System Partition `ESP` и Microsoft Basic Data `WIN`. Сохраните остальные записи GPT, их GUID и LBA, особенно BOOT и RECOVERY. Для эталонной схемы записи GPT идут подряд. После изменения загрузите TWRP и проверьте обе таблицы, экстенты и соответствие `/dev/block/by-name/ESP` и `/dev/block/by-name/WIN`. Номера `sda` из таблицы приведены для справки. Существующую рабочую установку оставьте на её разделах. Для чистой установки форматируйте только проверенные тома Windows из таблицы.

## 2. Windows и загрузочные драйверы

Загрузите ARM64 WinPE с подходящим UFS-драйвером и проверьте диск, метки и размер томов перед назначением букв. В примере `W:` — WIN телефона, `S:` — его ESP, `M:` — носитель обслуживания. По результату `dism /Get-WimInfo /WimFile:M:\sources\install.wim` подставьте индекс Pro ARM64 вместо `N`. Используйте путь к своему WIM или ESD. В примере пакеты UFS и Touch уже лежат на носителе.

```bat
dism /Apply-Image /ImageFile:M:\sources\install.wim /Index:N /ApplyDir:W:\
dism /Image:W:\ /Add-Driver /Driver:M:\drivers\UFS\Exynos8895Ufs.inf
dism /Image:W:\ /Add-Driver /Driver:M:\drivers\Touch\Exynos8895Touch.inf
dism /Image:W:\ /Get-Drivers /Format:Table
```

До перезагрузки проверьте куст SYSTEM целевой Windows. В выбранном ControlSet у `Services\Exynos8895Ufs` должны быть `Start = 0`, корректный путь к SYS и загрузочная привязка `ACPI\EXYN8895`. Для основной Windows нужен подписанный пакет из сборки `--expanded-layout --boot-install`. Пакет UFS для WinPE с запуском по требованию не подходит для загрузки Windows с UFS. Ошибка привязки может привести к `INACCESSIBLE_BOOT_DEVICE`. [Обслуживание драйверов DISM](https://learn.microsoft.com/en-us/windows-hardware/manufacture/desktop/dism-driver-servicing-command-line-options-s14?view=windows-11)

## 3. ESP, BCD и прошивка

```bat
bcdboot W:\Windows /s S: /f UEFI
bcdedit /store S:\EFI\Microsoft\Boot\BCD /enum all
bcdedit /store S:\EFI\Microsoft\Boot\BCD /set {default} testsigning on
```

Запись Windows в BCD должна указывать на WIN телефона и ARM64-загрузчик. BCDBoot берёт файлы из развёрнутой ОС. Если версии отличаются, до прошивки проверьте совместимость ваших загрузчиков с обходом таймера. Имя файла и PE-версия сами по себе совместимость не подтверждают. Эталонный пропатченный файл является локальной зависимостью, в чистом клоне его нет. Проверьте фактические `bootmgfw.efi`, `winload.efi` и резервный `EFI\BOOT\BOOTAA64.EFI`, если он задействован. [BCDBoot](https://learn.microsoft.com/en-us/windows-hardware/manufacture/desktop/bcdboot-command-line-options-techref-di?view=windows-11) · [Тестовая подпись](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/the-testsigning-boot-configuration-option)

Завершите обслуживание и вернитесь в TWRP. Проверьте Android-заголовок и дерево устройства, путь к BOOT по имени и SHA-256 подготовленного образа после передачи. В TWRP выберите **Install Image → Boot** и запишите Android boot image с Sexynos-WOA только в BOOT. Считайте из раздела ровно размер образа и сравните SHA-256. Запустите телефон обычным способом и выберите Windows.

## 4. Первый запуск

1. Пройдите OOBE и подтвердите сборку **22621.1265** командой `winver`. Если тачскрин ещё не подключился, используйте USB-клавиатуру.
2. Добавьте соответствующие публичные тестовые сертификаты в хранилища локальной машины **Trusted Root Certification Authorities** и **Trusted Publishers**. Устанавливайте Wi-Fi, батарею и кнопки по одному из окна администратора через `pnputil /add-driver "X:\путь\driver.inf" /install`. При необходимости так же установите тачскрин.
3. Перед установкой Mali откройте **Параметры → Специальные возможности → Визуальные эффекты → Эффекты прозрачности** и отключите их. Это убирает один из сценариев сбоя GPU. При чёрном экране или BSOD отключите Mali в безопасном режиме либо удалите только его пакет из офлайн-образа. [Справка Microsoft](https://support.microsoft.com/en-us/accessibility/windows/magnifier/appendix-d-set-up-your-device-for-screen-comfort)
4. Проверьте устройства в диспетчере. Проверьте USB, тачскрин, поиск Wi-Fi и подключение по WPA2, реакцию батареи на зарядку, штатную перезагрузку и пункт `Reboot to TWRP`. Проверяйте Mali отдельно с выключенной прозрачностью.

Если ADB пропал после перезагрузки, уточните, что на экране. Само отключение ADB подтверждает выход из recovery.
