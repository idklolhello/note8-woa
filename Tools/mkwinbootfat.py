#!/usr/bin/env python3
"""Build a FAT filesystem holding the Windows ARM64 boot manager.

The firmware carries this and serves it as a disk, the same way it carries
Ventoy on the other branch, because the machine has no storage of its own yet.

What goes in is the smallest set of files bootmgr looks for on the volume it was
loaded from: itself, the boot configuration, the resources it draws with, and
the Latin fonts. The CJK fonts are eleven megabytes and nothing here is going to
ask for them.

Usage:
  mkwinbootfat.py <windows media root, e.g. G:\\> <out.img>
"""

import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import fatfs

#
# Source path on the install medium -> where it has to sit on our volume.
#
# The boot manager finds everything relative to its own device, so the layout
# has to be the one it expects rather than anything tidier.
#
LAYOUT = [
    ("efi/boot/bootaa64.efi",                 "/EFI/BOOT/BOOTAA64.EFI"),
    ("efi/microsoft/boot/bcd",                "/EFI/Microsoft/Boot/BCD"),
    ("efi/microsoft/boot/resources/bootres.dll",
     "/EFI/Microsoft/Boot/resources/bootres.dll"),
]

# Fonts it may open while drawing. Latin only; the CJK ones are 11 MB together.
FONTS = (
    "wgl4_boot.ttf", "segoe_slboot.ttf", "segoen_slboot.ttf",
    "segmono_boot.ttf", "malgun_boot.ttf",
)

# Code integrity policies. Small, and bootmgr complains about their absence on
# some builds, so they cost nothing to carry.
POLICY_DIR = "efi/microsoft/boot/cipolicies/active"


def collect(root, bcd=None):
    files = []

    for src, dst in LAYOUT:
        if dst.endswith("/BCD") and bcd:
            files.append((dst, open(bcd, "rb").read()))
            continue
        path = os.path.join(root, src.replace("/", os.sep))
        if not os.path.isfile(path):
            raise SystemExit("missing on the medium: %s" % path)
        files.append((dst, open(path, "rb").read()))

    for name in FONTS:
        path = os.path.join(root, "efi", "microsoft", "boot", "fonts", name)
        if os.path.isfile(path):
            files.append(("/EFI/Microsoft/Boot/fonts/" + name,
                          open(path, "rb").read()))

    policies = os.path.join(root, POLICY_DIR.replace("/", os.sep))
    if os.path.isdir(policies):
        for name in sorted(os.listdir(policies)):
            files.append(("/EFI/Microsoft/Boot/cipolicies/active/" + name,
                          open(os.path.join(policies, name), "rb").read()))

    return files


def main():
    if len(sys.argv) not in (3, 4):
        raise SystemExit(__doc__)

    root, dst = sys.argv[1], sys.argv[2]
    bcd = sys.argv[3] if len(sys.argv) > 3 else None
    files = collect(root, bcd)
    if bcd:
        print("  boot configuration: %s" % bcd)

    image = fatfs.FatWriter(files).build(b"WINBOOT    ")
    open(dst, "wb").write(image)

    print("  %d files, %.2f MB of boot manager" %
          (len(files), sum(len(d) for _, d in files) / 1048576.0))
    print("  %s: %.2f MB" % (os.path.basename(dst), len(image) / 1048576.0))


if __name__ == "__main__":
    main()
