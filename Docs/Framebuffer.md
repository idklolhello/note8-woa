# The S-Boot framebuffer

**English** · [Русский](Framebuffer.ru.md)

[SimpleFbDxe](../Exynos8895Pkg/Drivers/SimpleFbDxe/SimpleFbDxe.c) exposes GOP over the scanout surface left by Samsung S-Boot. The driver writes pixels to the live buffer and triggers a DECON update for the command-mode panel. Windows graphics acceleration is handled separately by the Mali driver.

## Framebuffer address and geometry

The reference firmware G950FXXUCDVG6 reports `s3cfb.bootloaderfb=0xcc000000` in `/proc/cmdline`. The project sets `PcdFrameBufferBase` to that address. The measured panel is **1440 × 2960**, with a **5760-byte stride** at **32 bpp**. Check the address and geometry again when changing the Samsung firmware revision.

Setting `PcdFrameBufferBase` to zero enables register-based discovery. The default channel is IDMA G0 at `0x12851000`. DECON_F at `0x12860000` is a separate register block.

| IDMA register | Offset | Value read |
| --- | --- | --- |
| `IDMA_IN_BASE_ADDR_Y` | `0x40` | Buffer address |
| `IDMA_SRC_SIZE` | `0x10` | Source pitch in pixels |
| `IDMA_IMG_SIZE` | `0x18` | Image width and height |
| `IDMA_IN_CON` | `0x08` | Pixel format bits [15:11] |

If the display IOMMU is enabled, the address in IDMA can be an IOVA. The driver checks that the complete buffer fits a valid DRAM bank. If red and blue appear swapped, check `TranslatePixelFormat()` against the source register. The little-endian ARGB8888 word `0xAARRGGBB` is stored as B, G, R, A bytes and maps to GOP `PixelBlueGreenRedReserved8BitPerColor`.

## Read-only checks in TWRP

```sh
adb shell 'cat /proc/cmdline; cat /sys/class/graphics/fb0/virtual_size /sys/class/graphics/fb0/stride'
adb shell "dmesg | grep -i -E 'bootloader|fb start addr|decon'"
```

The recovery kernel may allocate its own framebuffer. Use kernel logs to cross-check panel geometry and the S-Boot handoff argument to identify the firmware-buffer address.
