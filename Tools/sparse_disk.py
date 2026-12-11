#!/usr/bin/env python3
"""Pack nonzero 512-byte extents; the firmware supplies omitted zero sectors."""
import argparse
from pathlib import Path
import struct

MAGIC = b'UEFISPRS'
HEADER = struct.Struct('<8sIIQII')
ENTRY = struct.Struct('<QQQ')
BLOCK = 512


def pack(data):
    if not data or len(data) % BLOCK:
        raise ValueError('Input must be a nonempty whole-sector disk')
    extents = []
    start = None
    for offset in range(0, len(data) + BLOCK, BLOCK):
        nonzero = offset < len(data) and data[offset:offset + BLOCK] != bytes(BLOCK)
        if nonzero and start is None:
            start = offset
        elif not nonzero and start is not None:
            extents.append((start, data[start:offset]))
            start = None
    cursor = HEADER.size + len(extents) * ENTRY.size
    table = bytearray()
    payload = bytearray()
    for offset, content in extents:
        table.extend(ENTRY.pack(offset, len(content), cursor))
        payload.extend(content)
        cursor += len(content)
    return HEADER.pack(MAGIC, 1, BLOCK, len(data), len(extents), 0) + table + payload


def unpack(data):
    magic, version, block, logical, count, reserved = HEADER.unpack_from(data)
    if (magic, version, block, reserved) != (MAGIC, 1, BLOCK, 0):
        raise ValueError('Invalid sparse header')
    image = bytearray(logical)
    last = 0
    for index in range(count):
        offset, size, source = ENTRY.unpack_from(data, HEADER.size + index * ENTRY.size)
        if offset < last or offset + size > logical or source + size > len(data):
            raise ValueError('Invalid sparse extent')
        image[offset:offset + size] = data[source:source + size]
        last = offset + size
    return bytes(image)


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('source', type=Path)
    p.add_argument('output', type=Path)
    a = p.parse_args()
    original = a.source.read_bytes()
    sparse = pack(original)
    assert unpack(sparse) == original
    a.output.write_bytes(sparse)
    print(f'Sparse disk {len(original)} -> {len(sparse)} bytes; byte-for-byte expansion verified')
