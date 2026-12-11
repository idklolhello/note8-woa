#!/usr/bin/env python3
"""Pack a UEFI firmware image into an Android boot image for dreamlte.

Samsung's sboot ignores the load addresses written in the boot header and puts
the kernel at its own fixed spot, so the addresses below are cosmetic: they are
copied from the stock dreamlte images purely so the header looks ordinary. What
actually decides where we end up is the text_offset in the arm64 image header
that Exynos8895Pkg.fdf builds into the firmware image itself.

Writes a boot image header version 0, in the Samsung/Exynos flavour: the word
at offset 40 - "header_version" in the AOSP layout - is a dt_size here, and a
device tree area follows the ramdisk. sboot needs it. Built without one, the
log says "Skip updating device tree" and the handover never lands in the
payload; with the area present it says "Updating device tree @0x8a000000: done"
the way it does for a stock image.
"""

import argparse
import struct
import sys
from pathlib import Path

BOOT_MAGIC = b"ANDROID!"
BOOT_NAME_SIZE = 16
BOOT_ARGS_SIZE = 512
BOOT_EXTRA_ARGS_SIZE = 1024


def pad_to(data: bytes, page_size: int) -> bytes:
    """Pad a blob out to a whole number of pages."""
    remainder = len(data) % page_size
    if remainder == 0:
        return data
    return data + b"\x00" * (page_size - remainder)


def build(args) -> bytes:
    kernel = Path(args.kernel).read_bytes()
    ramdisk = Path(args.ramdisk).read_bytes() if args.ramdisk else b""
    second = Path(args.second).read_bytes() if args.second else b""
    dt = Path(args.dt).read_bytes() if args.dt else b""

    if not dt:
        print(
            "warning: no device tree area (--dt). sboot skips its device tree "
            "setup without one and the payload never gets control.",
            file=sys.stderr,
        )

    if kernel[56:60] != b"ARMd":
        print(
            f"warning: {args.kernel} has no arm64 image magic at offset 56 - "
            "sboot will most likely reject it",
            file=sys.stderr,
        )

    cmdline = args.cmdline.encode()
    if len(cmdline) > BOOT_ARGS_SIZE + BOOT_EXTRA_ARGS_SIZE - 1:
        raise SystemExit("cmdline too long")

    header = bytearray(args.pagesize)
    header[0:8] = BOOT_MAGIC
    struct.pack_into(
        "<10I",
        header,
        8,
        len(kernel),
        args.base + args.kernel_offset,
        len(ramdisk),
        args.base + args.ramdisk_offset,
        len(second),
        args.base + args.second_offset,
        args.base + args.tags_offset,
        args.pagesize,
        len(dt),  # dt_size in the Samsung layout, not header_version
        args.os_version,
    )
    header[48 : 48 + BOOT_NAME_SIZE] = args.board.encode().ljust(BOOT_NAME_SIZE, b"\x00")[
        :BOOT_NAME_SIZE
    ]
    header[64 : 64 + BOOT_ARGS_SIZE] = cmdline[:BOOT_ARGS_SIZE].ljust(BOOT_ARGS_SIZE, b"\x00")
    # id[8] at offset 576 stays zero: sboot does not check it on an unlocked device.
    extra = cmdline[BOOT_ARGS_SIZE:]
    header[608 : 608 + BOOT_EXTRA_ARGS_SIZE] = extra.ljust(BOOT_EXTRA_ARGS_SIZE, b"\x00")

    image = bytes(header)
    image += pad_to(kernel, args.pagesize)
    if ramdisk:
        image += pad_to(ramdisk, args.pagesize)
    if second:
        image += pad_to(second, args.pagesize)
    if dt:
        image += pad_to(dt, args.pagesize)

    return image


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--kernel", required=True, help="UEFI .fd to pack as the kernel")
    p.add_argument("--ramdisk", help="optional ramdisk")
    p.add_argument("--second", help="optional second stage")
    p.add_argument("--dt", help="device tree area appended after the ramdisk (required by sboot)")
    p.add_argument("-o", "--output", required=True)
    p.add_argument("--cmdline", default="buildvariant=eng")
    p.add_argument("--board", default="")
    p.add_argument("--pagesize", type=int, default=2048)
    p.add_argument("--os-version", type=int, default=0)
    # Cosmetic, matching the stock dreamlte header.
    p.add_argument("--base", type=lambda x: int(x, 0), default=0x10000000)
    p.add_argument("--kernel-offset", type=lambda x: int(x, 0), default=0x00008000)
    p.add_argument("--ramdisk-offset", type=lambda x: int(x, 0), default=0x01000000)
    p.add_argument("--second-offset", type=lambda x: int(x, 0), default=0x00F00000)
    p.add_argument("--tags-offset", type=lambda x: int(x, 0), default=0x00000100)
    args = p.parse_args()

    image = build(args)
    Path(args.output).write_bytes(image)
    print(f"wrote {args.output} ({len(image)} bytes)")


if __name__ == "__main__":
    main()
