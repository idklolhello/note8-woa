# Сборка Sexynos-WOA

[English](BUILD.md) · [Русский](BUILD.ru.md)

## Сборка UEFI

Нужны EDK II, AArch64 GCC, ACPICA (`iasl`), Python 3 и mtools. Для проверочной сборки использован EDK II `b03a21a63e3bd001f52c527e5a57feddb53a690b`. Укажите путь к подготовленному дереву EDK II через `EDK2_DIR` и установленный префикс компилятора через `GCC_AARCH64_PREFIX` (`aarch64-elf-` на проверенном Mac).

Для встроенного загрузчика подготовьте sparse-образ GPT из своих файлов Windows ARM64. Передайте собственный BCD третьим аргументом `mkwinbootfat.py`, если образ должен указывать на конкретную установленную Windows.

```sh
mkdir -p out/win11-features Exynos8895Pkg/WinBoot
python3 Tools/mkwinbootfat.py /путь/к/смонтированному/образу/Windows out/WinBoot.img
python3 Tools/mkwinbootgpt.py out/WinBoot.img out/WinBootGpt.img
python3 Tools/sparse_disk.py out/WinBootGpt.img Exynos8895Pkg/WinBoot/WinBootGpt.sparse
```

Если входной файл уже подготовлен, выполните из корня проекта:

```sh
python3 Tools/build_acpi.py --check-source
bash build.sh -D GPU_ENABLE=1 -D GPU_546MHZ=1 -D RTC_BOOT_TRACE=1 \
  -D LOADER_EXEC_TRACE=1 -D LOADER_COUNTER_WORKAROUND=1
python3 Tools/mkbootimg.py \
  --kernel /путь/к/edk2/Build/Exynos8895Pkg/DEBUG_GCC/FV/EXYNOS8895_UEFI.fd \
  --dt reference/dreamlte.dt --output out/win11-features/boot-win11.img
```

## Драйверы

Исходники находятся в `Drivers/`, скрипты сборки в `Tools/build_*_driver.py`. Для пересборки нужны Windows SDK/WDK 10.0.26100.0 в `out/windows-toolchain/`, Clang, LLD и собственный тестовый сертификат с закрытым ключом. Скрипты ожидают `out/ufs-driver/test-key.pem` и соответствующий сертификат под именем `cs-cert.pem` или `test-cert.pem`, в зависимости от драйвера.

- UFS для расширенной GPT собирается через `python3 Tools/build_ufs_driver.py --expanded-layout --boot-install`. После пересборки нужно подписать SYS и создать новый подписанный каталог.
- Wi-Fi требует локальные данные BCM4361 в `s8_wlan_fw.h`. См. [сборку Wi-Fi](../Drivers/Exynos8895Wifi/README.md).
- Mali требует четыре DLL Panfrost UMD из рабочего пакета. Сборщик принимает их через `--umd-dir` или читает из каталога пакета.

В локальном `out/` сохранены собранный BOOT и подписанные пакеты UFS, Touch, Wi-Fi, Mali, Buttons и Battery. Этот каталог, входные образы Windows и ключи подписи исключены из Git. Пакеты используют тестовую подпись. USB использует драйвер из Windows.

Исходная база импорта — UEFI-8895, коммит `805009c` и актуальные рабочие изменения на момент переноса. Лицензии компонентов сохранены рядом с их исходниками.

## BOOT с загрузкой с ESP для релиза

К команде сборки UEFI выше добавьте `-D EMBED_WINDOWS_BOOT=0` и пропустите три команды подготовки встроенного диска. Упакуйте результат через `mkbootimg.py` под отдельным именем, например `boot-win11-dreamlte.img`. На телефоне должен быть уже подготовленный ESP с `EFI/Microsoft/Boot/bootmgfw.efi` и его BCD. В образ входят UEFI проекта, меню и вход в recovery.

Обычная локальная сборка встраивает файлы Microsoft из предоставленного образа. Для её распространения нужны права на эти файлы. Проверьте сборку с загрузкой с ESP на телефоне перед публикацией проверенного релиза.
