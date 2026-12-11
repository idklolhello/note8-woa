#!/usr/bin/env python3
"""FAT16 read and write, enough to lift files out of one image and into another.

Written from the specification because nothing on this machine can do the job:
mounting needs root, and there is no mtools, no 7-Zip and no fsck.fat. Long file
names are included - most of GRUB's module names and half of Windows' boot files
do not fit 8.3.

Shared by Tools/mkventoyfat.py and Tools/mkwinbootfat.py.
"""

import lzma
import os
import struct
import sys

# ---------------------------------------------------------------- reading


class FatReader:
    """Just enough FAT12/16 to walk a directory tree and pull files out."""

    def __init__(self, data):
        self.d = data
        self.bps = struct.unpack_from("<H", data, 0x0B)[0]
        self.spc = data[0x0D]
        self.res = struct.unpack_from("<H", data, 0x0E)[0]
        self.nfat = data[0x10]
        self.rootent = struct.unpack_from("<H", data, 0x11)[0]
        self.fatsz = struct.unpack_from("<H", data, 0x16)[0]
        self.fat_off = self.res * self.bps
        self.root_off = (self.res + self.nfat * self.fatsz) * self.bps
        self.data_off = self.root_off + self.rootent * 32

    def _next(self, cluster):
        return struct.unpack_from("<H", self.d, self.fat_off + cluster * 2)[0]

    def _chain(self, start):
        out, c = [], start
        while 2 <= c < 0xFFF8:
            out.append(c)
            c = self._next(c)
        return out

    def _cluster(self, c):
        off = self.data_off + (c - 2) * self.spc * self.bps
        return self.d[off:off + self.spc * self.bps]

    def read_file(self, start, size):
        return b"".join(self._cluster(c) for c in self._chain(start))[:size]

    def read_dir(self, start=None):
        if start is None:
            raw = self.d[self.root_off:self.root_off + self.rootent * 32]
        else:
            raw = b"".join(self._cluster(c) for c in self._chain(start))

        out, lfn = [], []
        for i in range(0, len(raw), 32):
            e = raw[i:i + 32]
            if not e or e[0] == 0:
                break
            if e[0] == 0xE5:
                lfn = []
                continue
            if e[11] == 0x0F:
                part = (e[1:11] + e[14:26] + e[28:32]).decode("utf-16-le", "ignore")
                lfn.insert(0, part.split("\x00")[0])
                continue
            if e[11] & 0x08:
                # The volume label, which lives in the root directory as an
                # entry of its own rather than in the boot sector. Not a file:
                # copying it as one is how the label went missing, and Ventoy
                # refuses a VTOYEFI partition whose label does not say VTOYEFI.
                lfn = []
                continue
            if lfn:
                name = "".join(lfn)
            else:
                base = e[0:8].decode("ascii", "ignore").strip()
                ext = e[8:11].decode("ascii", "ignore").strip()
                name = base + ("." + ext if ext else "")
            lfn = []
            if name in (".", ".."):
                continue
            out.append((name, e[11], struct.unpack_from("<H", e, 26)[0],
                        struct.unpack_from("<I", e, 28)[0]))
        return out

    def walk(self, start=None, prefix=""):
        for name, attr, clus, size in self.read_dir(start):
            path = prefix + "/" + name
            if attr & 0x10:
                yield from self.walk(clus, path)
            else:
                yield path, self.read_file(clus, size) if size else b""


# ---------------------------------------------------------------- writing

BPS = 512
SPC = 2          # 1 KB clusters: small enough not to waste much on GRUB's
                 # hundreds of tiny modules, large enough to stay out of FAT12.
ROOT_ENTRIES = 512


def short_name(name, taken):
    """An 8.3 alias for a long name, unique within its directory."""
    base, _, ext = name.rpartition(".")
    if not base:
        base, ext = name, ""
    clean = "".join(c if c.isalnum() or c in "_-" else "_" for c in base).upper()
    ext = "".join(c if c.isalnum() else "_" for c in ext).upper()[:3]

    for n in range(1, 1000):
        tail = "~%d" % n
        stem = (clean[:8 - len(tail)] + tail) if (len(clean) > 8 or n > 1) else clean
        candidate = stem.ljust(8)[:8] + ext.ljust(3)[:3]
        if candidate not in taken:
            taken.add(candidate)
            return candidate.encode("ascii")
    raise RuntimeError("cannot make a short name for " + name)


def lfn_checksum(short):
    total = 0
    for b in short:
        total = (((total & 1) << 7) + (total >> 1) + b) & 0xFF
    return total


def dir_entries(name, attr, cluster, size, taken):
    """The long-name entries plus the real one, in on-disk order."""
    short = short_name(name, taken)
    out = b""

    needs_lfn = name.upper().encode("ascii", "ignore") != short.rstrip() or True
    if needs_lfn:
        chksum = lfn_checksum(short)
        chars = name.encode("utf-16-le") + b"\x00\x00"
        chars += b"\xff" * ((26 - len(chars) % 26) % 26)
        parts = [chars[i:i + 26] for i in range(0, len(chars), 26)]
        for index in range(len(parts), 0, -1):
            p = parts[index - 1]
            seq = index | (0x40 if index == len(parts) else 0)
            out += (bytes([seq]) + p[0:10] + b"\x0f\x00" + bytes([chksum]) +
                    p[10:22] + b"\x00\x00" + p[22:26])

    out += (short + bytes([attr]) + b"\x00" * 8 + b"\x00\x00" +
            b"\x00" * 4 + struct.pack("<HI", cluster, size))
    return out


class FatWriter:
    def __init__(self, files):
        """files: list of (path, data), paths starting with '/'."""
        self.tree = {}
        for path, data in files:
            node = self.tree
            parts = path.strip("/").split("/")
            for part in parts[:-1]:
                node = node.setdefault(part, {})
            node[parts[-1]] = data

        self.clusters = []          # index 0 -> cluster 2
        self.chain = {}             # first cluster -> list of clusters

    def _alloc(self, data):
        """Put a blob in fresh clusters and return the first one."""
        size = SPC * BPS
        blocks = [data[i:i + size].ljust(size, b"\x00")
                  for i in range(0, max(len(data), 1), size)]
        first = 2 + len(self.clusters)
        self.clusters.extend(blocks)
        self.chain[first] = list(range(first, first + len(blocks)))
        return first

    def _build_dir(self, node, self_clus, parent_clus):
        """Lay a directory out, depth first, and return its own first cluster."""
        # Reserve the directory's clusters before its children so that '.' can
        # point at a cluster that exists.
        entries = b""
        taken = set()

        if self_clus is not None:
            entries += (b".          " + bytes([0x10]) + b"\x00" * 8 +
                        b"\x00" * 6 + struct.pack("<HI", self_clus, 0))
            entries += (b"..         " + bytes([0x10]) + b"\x00" * 8 +
                        b"\x00" * 6 + struct.pack("<HI", parent_clus, 0))

        for name in sorted(node):
            child = node[name]
            if isinstance(child, dict):
                sub = self._alloc_dir(child, self_clus if self_clus else 0)
                entries += dir_entries(name, 0x10, sub, 0, taken)
            else:
                clus = self._alloc(child) if child else 0
                entries += dir_entries(name, 0x20, clus, len(child), taken)
        return entries

    def _alloc_dir(self, node, parent_clus):
        # A directory's own cluster has to be known before its entries are
        # built, so take one, fill it in afterwards, and grow if it overflows.
        first = 2 + len(self.clusters)
        self.clusters.append(b"\x00" * (SPC * BPS))
        self.chain[first] = [first]

        body = self._build_dir(node, first, parent_clus)

        size = SPC * BPS
        blocks = [body[i:i + size].ljust(size, b"\x00")
                  for i in range(0, max(len(body), 1), size)]
        self.clusters[first - 2] = blocks[0]
        for extra in blocks[1:]:
            nxt = 2 + len(self.clusters)
            self.clusters.append(extra)
            self.chain[first].append(nxt)
        return first

    def build(self, label=b"VTOYEFI    ", sectors=None, spc=None):
        global SPC
        if spc is not None:
            SPC = spc

        # The label as a root directory entry, which is where every reader
        # looks for it; the copy in the boot sector below is informational.
        root = label + bytes([0x08]) + b"\x00" * 20
        root += self._build_dir(self.tree, None, 0)
        if len(root) > ROOT_ENTRIES * 32:
            raise RuntimeError("root directory does not fit")

        count = len(self.clusters)
        root_sectors = ROOT_ENTRIES * 32 // BPS

        if sectors is not None:
            # A fixed volume size, because Ventoy insists its VTOYEFI partition
            # is exactly 65536 sectors and checks that before it will run. Solve
            # for the FAT size that leaves the most data behind it.
            fatsz = 1
            while True:
                clusters = (sectors - 1 - 2 * fatsz - root_sectors) // SPC
                need = ((clusters + 2) * 2 + BPS - 1) // BPS
                if need <= fatsz:
                    break
                fatsz = need
            total = clusters
            if total < count:
                raise RuntimeError("%d clusters of data will not fit in %d"
                                   % (count, total))
        else:
            # FAT16 starts at 4085 clusters; pad rather than fall back to FAT12.
            total = max(count + 2, 4200)
            fatsz = ((total * 2) + BPS - 1) // BPS

        fat = bytearray(fatsz * BPS)
        struct.pack_into("<HH", fat, 0, 0xFFF8, 0xFFFF)
        for first, chain in self.chain.items():
            for i, c in enumerate(chain):
                nxt = chain[i + 1] if i + 1 < len(chain) else 0xFFFF
                struct.pack_into("<H", fat, c * 2, nxt)

        if sectors is None:
            sectors = 1 + 2 * fatsz + root_sectors + total * SPC

        boot = bytearray(BPS)
        boot[0:3] = b"\xeb\x3c\x90"
        boot[3:11] = b"mkfs.fat"
        struct.pack_into("<H", boot, 0x0B, BPS)
        boot[0x0D] = SPC
        struct.pack_into("<H", boot, 0x0E, 1)
        boot[0x10] = 2
        struct.pack_into("<H", boot, 0x11, ROOT_ENTRIES)
        struct.pack_into("<H", boot, 0x13, sectors if sectors < 0x10000 else 0)
        boot[0x15] = 0xF8
        struct.pack_into("<H", boot, 0x16, fatsz)
        struct.pack_into("<H", boot, 0x18, 63)
        struct.pack_into("<H", boot, 0x1A, 255)
        if sectors >= 0x10000:
            struct.pack_into("<I", boot, 0x20, sectors)
        boot[0x24] = 0x80
        boot[0x26] = 0x29
        struct.pack_into("<I", boot, 0x27, 0x19983510)
        boot[0x2B:0x36] = label
        boot[0x36:0x3E] = b"FAT16   "
        boot[0x1FE:0x200] = b"\x55\xaa"

        out = bytes(boot) + bytes(fat) * 2
        out += root.ljust(ROOT_ENTRIES * 32, b"\x00")
        out += b"".join(self.clusters)
        out += b"\x00" * (sectors * BPS - len(out))
        return out
