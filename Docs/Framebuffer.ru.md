# Кадровый буфер S-Boot

[English](Framebuffer.md) · **Русский**

[SimpleFbDxe](../Exynos8895Pkg/Drivers/SimpleFbDxe/SimpleFbDxe.c) предоставляет GOP поверх кадрового буфера, оставленного Samsung S-Boot. Драйвер пишет в активный буфер и запускает обновление DECON для панели в командном режиме. За ускорение графики в Windows отвечает отдельный драйвер Mali.

## Адрес и геометрия

На эталонной прошивке G950FXXUCDVG6 в `/proc/cmdline` указан `s3cfb.bootloaderfb=0xcc000000`. Проект задаёт этот адрес в `PcdFrameBufferBase`. Геометрия панели **1440 × 2960**, шаг строки **5760 байт** при **32 битах на пиксель**. После смены версии прошивки Samsung проверьте адрес и геометрию заново.

При `PcdFrameBufferBase = 0` драйвер читает конфигурацию из регистров. По умолчанию используется канал IDMA G0 по адресу `0x12851000`. DECON_F по адресу `0x12860000` находится в отдельном блоке регистров.

| Регистр IDMA | Смещение | Что читается |
| --- | --- | --- |
| `IDMA_IN_BASE_ADDR_Y` | `0x40` | Адрес буфера |
| `IDMA_SRC_SIZE` | `0x10` | Шаг строки источника в пикселях |
| `IDMA_IMG_SIZE` | `0x18` | Ширина и высота изображения |
| `IDMA_IN_CON` | `0x08` | Формат пикселя, биты [15:11] |

При включённом IOMMU дисплея адрес IDMA может быть IOVA. Драйвер проверяет, что весь буфер помещается в допустимый банк DRAM. Если красный и синий поменялись местами, сверьте `TranslatePixelFormat()` с исходным регистром. В little-endian слово ARGB8888 `0xAARRGGBB` хранится как B, G, R, A и соответствует GOP `PixelBlueGreenRedReserved8BitPerColor`.

## Проверки без записи из TWRP

```sh
adb shell 'cat /proc/cmdline; cat /sys/class/graphics/fb0/virtual_size /sys/class/graphics/fb0/stride'
adb shell "dmesg | grep -i -E 'bootloader|fb start addr|decon'"
```

Ядро recovery может выделять свой кадровый буфер. Геометрию можно сверить по журналу ядра, а адрес буфера прошивки берётся из аргумента, переданного S-Boot.
