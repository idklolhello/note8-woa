#!/usr/bin/env python3
"""Repack an existing loader FAT16 as a GPT disk with a FAT32 ESP.

Requires mtools (mformat/mcopy). This is a 64-MiB loader diagnostic ESP,
not a Windows installation layout or Microsoft's deployment-sized ESP.
"""
import argparse
from pathlib import Path
import shutil
import struct
import subprocess
import tempfile
import uuid
import zlib
from fatfs import FatReader

SECTOR = 512
START = 2048
ESP_SECTORS = 131072
DISK_SECTORS = 135168


def header(current, alternate, table_lba, table_crc):
    data = bytearray(SECTOR)
    struct.pack_into('<8sIIIIQQQQ16sQIII', data, 0,
                     b'EFI PART', 0x10000, 92, 0, 0, current, alternate,
                     34, DISK_SECTORS - 34,
                     uuid.UUID('63389c20-33ca-49f2-99f5-2e5a28895cc0').bytes_le,
                     table_lba, 128, 128, table_crc)
    struct.pack_into('<I', data, 16, zlib.crc32(data[:92]))
    return data


def build(source, output, media_root=None, esp_mib=64):
    global ESP_SECTORS, DISK_SECTORS
    ESP_SECTORS = esp_mib * 2048
    DISK_SECTORS = START + ESP_SECTORS + 2048
    for tool in ('mformat', 'mcopy'):
        if not shutil.which(tool):
            raise SystemExit(f'{tool} missing; install mtools')
    files = ({'/' + p.relative_to(media_root).as_posix(): p.read_bytes()
              for p in media_root.rglob('*') if p.is_file()} if media_root
             else dict(FatReader(source.read_bytes()).walk()))
    loader_key = next(p for p in files if p.lower() == '/efi/boot/bootaa64.efi')
    loader = files[loader_key]
    pe = struct.unpack_from('<I', loader, 0x3c)[0]
    if loader[pe:pe + 4] != b'PE\0\0' or struct.unpack_from('<H', loader, pe + 4)[0] != 0xaa64:
        raise SystemExit('Expected an ARM64 PE loader')
    files['/EFI/Microsoft/Boot/bootmgfw.efi'] = loader
    with tempfile.TemporaryDirectory(prefix='winboot-gpt-') as work:
        work = Path(work)
        tree = work / 'tree'
        for name, data in files.items():
            parts = Path(name.lstrip('/')).parts
            if '..' in parts:
                raise SystemExit('Invalid input path')
            target = tree.joinpath(*parts)
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(data)
        fat = work / 'esp.img'
        with fat.open('wb') as f:
            f.truncate(ESP_SECTORS * SECTOR)
        subprocess.run(['mformat', '-i', str(fat), '-F', '-c', '1', '-v', 'WINBOOT', '::'], check=True)
        subprocess.run(['mcopy', '-i', str(fat), '-s',
                        *[str(p) for p in sorted(tree.iterdir())], '::/'], check=True)
        volume = bytearray(fat.read_bytes())
        struct.pack_into('<I', volume, 28, START)  # BPB hidden sectors
        backup = struct.unpack_from('<H', volume, 50)[0]
        struct.pack_into('<I', volume, backup * SECTOR + 28, START)
        image = bytearray(DISK_SECTORS * SECTOR)
        image[START * SECTOR:(START + ESP_SECTORS) * SECTOR] = volume
    # Protective MBR, one ESP, primary and backup GPT headers/tables.
    struct.pack_into('<B3sB3sII', image, 446, 0, b'\x00\x02\x00', 0xee,
                     b'\xff\xff\xff', 1, DISK_SECTORS - 1)
    image[510:512] = b'\x55\xaa'
    table = bytearray(128 * 128)
    struct.pack_into('<16s16sQQQ72s', table, 0,
                     uuid.UUID('c12a7328-f81f-11d2-ba4b-00a0c93ec93b').bytes_le,
                     uuid.UUID('5fcf7610-998b-4ce5-ac30-b846c52fafc2').bytes_le,
                     START, START + ESP_SECTORS - 1, 0,
                     'Windows EFI'.encode('utf-16le').ljust(72, b'\0'))
    table_crc = zlib.crc32(table)
    image[2 * SECTOR:34 * SECTOR] = table
    image[(DISK_SECTORS - 33) * SECTOR:(DISK_SECTORS - 1) * SECTOR] = table
    image[SECTOR:2 * SECTOR] = header(1, DISK_SECTORS - 1, 2, table_crc)
    image[-SECTOR:] = header(DISK_SECTORS - 1, 1, DISK_SECTORS - 33, table_crc)
    output.write_bytes(image)
    # Independent mtools readback from the GPT partition offset.
    with tempfile.TemporaryDirectory(prefix='winboot-check-') as work:
        for index, (name, expected) in enumerate(files.items()):
            target = Path(work) / str(index)
            subprocess.run(['mcopy', '-i', f'{output}@@{START * SECTOR}',
                            '::' + name, str(target)], check=True)
            if target.read_bytes() != expected:
                raise SystemExit('Readback mismatch: ' + name)
    print(f'GPT/FAT32 image: {output}, {len(image)} bytes; {len(files)} files verified')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--media-root', type=Path)
    parser.add_argument('--esp-mib', type=int, default=64)
    args = parser.parse_args()
    build(args.source, args.output, args.media_root, args.esp_mib)
