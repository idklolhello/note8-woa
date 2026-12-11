#!/usr/bin/env python3
"""Extract the device tree area from a Samsung boot image.

Exynos boot images carry a device tree area after the ramdisk, sized by the
word at header offset 40 (where AOSP puts header_version). sboot needs it, so
our own images have to carry one too - the simplest source is a stock or
recovery image for the same device.

The whole area is copied verbatim, not just the flattened tree inside it, so
whatever framing sboot expects around it survives.
"""

import struct
import sys
from pathlib import Path


def main():
    if len(sys.argv) != 3:
        print(f"usage: {sys.argv[0]} <donor boot.img> <output.dt>", file=sys.stderr)
        return 1

    src = Path(sys.argv[1])
    dst = Path(sys.argv[2])
    data = src.read_bytes()

    if data[:8] != b"ANDROID!":
        print(f"{src}: not an Android boot image", file=sys.stderr)
        return 1

    (kernel_size, _, ramdisk_size, _, second_size, _,
     _, page_size, dt_size, _) = struct.unpack_from("<10I", data, 8)

    if dt_size == 0:
        print(f"{src}: no device tree area (dt_size is 0)", file=sys.stderr)
        return 1

    def npages(n):
        return (n + page_size - 1) // page_size

    offset = page_size
    offset += npages(kernel_size) * page_size
    offset += npages(ramdisk_size) * page_size
    offset += npages(second_size) * page_size

    if offset + dt_size > len(data):
        print(
            f"{src}: device tree area runs past the end of the file "
            f"(offset {offset:#x}, size {dt_size:#x}, file {len(data):#x})",
            file=sys.stderr,
        )
        return 1

    blob = data[offset:offset + dt_size]
    dst.parent.mkdir(parents=True, exist_ok=True)
    dst.write_bytes(blob)

    fdt = blob.find(b"\xd0\x0d\xfe\xed")
    where = f", flattened tree at +{fdt:#x}" if fdt >= 0 else ", no FDT magic found"
    print(f"wrote {dst} ({dt_size} bytes from offset {offset:#x}{where})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
