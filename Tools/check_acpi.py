#!/usr/bin/env python3
"""Test the real ACPI DXE entry point on the host and export its tables.

Requires an edk2 checkout (headers only), Clang and ACPICA iasl/acpiexec.
This does not emulate the Exynos SoC or prove Windows compatibility.
"""
import argparse
import os
from pathlib import Path
import platform
import re
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]


def run(command, log=None):
    result = subprocess.run([str(arg) for arg in command], check=True,
                            capture_output=True, text=True)
    if log:
        log.write_text(result.stdout + result.stderr)
    return result.stdout + result.stderr


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--edk2', default=os.environ.get('EDK2_DIR'), required=not os.environ.get('EDK2_DIR'))
    parser.add_argument('--output', type=Path, default=ROOT / 'out/acpi-checks')
    args = parser.parse_args()
    edk2 = Path(args.edk2).expanduser().resolve()
    for tool in ('clang', 'iasl', 'acpiexec'):
        if not shutil.which(tool):
            raise SystemExit(f'{tool} is required in PATH')
    architecture = {'arm64': 'AArch64', 'aarch64': 'AArch64', 'x86_64': 'X64', 'AMD64': 'X64'}.get(platform.machine())
    if not architecture:
        raise SystemExit('Host tests support AArch64 and X64 hosts')
    includes = [edk2 / 'MdePkg/Include', edk2 / f'MdePkg/Include/{architecture}',
                edk2 / 'MdeModulePkg/Include', edk2 / 'ArmPkg/Include', ROOT / 'Exynos8895Pkg/Include']
    if not (edk2 / 'MdePkg/Include/Uefi.h').exists():
        raise SystemExit('Not an edk2 checkout: ' + str(edk2))
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    dsc = (ROOT / 'Exynos8895Pkg/Exynos8895Pkg.dsc').read_text()
    pcds = ['PcdArmPrimaryCore', 'PcdArmArchTimerSecIntrNum', 'PcdArmArchTimerIntrNum',
            'PcdArmArchTimerVirtIntrNum', 'PcdArmArchTimerHypIntrNum']
    with tempfile.TemporaryDirectory(prefix='exynos-acpi-check-') as temporary:
        directory = Path(temporary)
        definitions = ['#include <Base.h>']
        for pcd in pcds:
            match = re.search(r'\.' + pcd + r'\|\s*(0x[0-9A-Fa-f]+|[0-9]+)\s*$', dsc, re.M)
            if not match:
                raise SystemExit('Cannot resolve DSC constant: ' + pcd)
            definitions.append(f'#define _PCD_VALUE_{pcd} {match[1]}ULL')
        autogen = directory / 'AutoGen.h'
        autogen.write_text('\n'.join(definitions) + '\n')
        binary = directory / 'acpi-host'
        include_args = [item for path in includes for item in ('-I', str(path))]
        # Sanitizers catch invalid table accesses and errors in failure cleanup.
        run(['clang', '-std=c11', '-fshort-wchar', '-DMDEPKG_NDEBUG', '-Werror',
             '-fsanitize=address,undefined', *include_args, '-include', autogen,
             ROOT / 'Tools/tests/acpi_host.c', '-o', binary])
        print(run([binary, output], output / 'host-tests.log').strip())
        # Also check the production target, independently of the host ABI.
        target_includes = [item for path in includes for item in
                           ('-I', str(path).replace(f'/Include/{architecture}', '/Include/AArch64'))]
        run(['clang', '-target', 'aarch64-none-elf', '-fshort-wchar', '-fsyntax-only',
             '-Werror', *target_includes, '-include', autogen,
             ROOT / 'Exynos8895Pkg/Drivers/AcpiPlatformDxe/AcpiPlatformDxe.c'])
    for name in ('DSDT', 'FACP', 'APIC', 'GTDT'):
        data = (output / f'{name}.dat').read_bytes()
        if data[:4].decode() != name or len(data) != int.from_bytes(data[4:8], 'little') or sum(data) % 256:
            raise SystemExit(f'{name}: invalid signature, size or checksum')
        run(['iasl', '-d', '-p', output / name, output / f'{name}.dat'], output / f'{name}-disassembly.log')
    commands = '; '.join('evaluate ' + name for name in
                         ('_SB.CPU0._HID', '_SB.CPU0._UID', '_SB.USB0._HID', '_SB.USB0._CCA', '_SB.USB0._CRS'))
    evaluation = run(['acpiexec', '-b', commands, output / 'DSDT.dat'], output / 'aml-evaluation.log')
    if evaluation.count('returned object') != 5 or 'failed with status' in evaluation:
        raise SystemExit('AML evaluation failed; see aml-evaluation.log')
    if 'ACPI0007' not in evaluation or 'PNP0D10' not in evaluation:
        raise SystemExit('Unexpected CPU or USB device identifiers')
    print('AArch64 C check, four table checksums/disassemblies, five AML evaluations: PASS')
    print(f'Diagnostics: {output}')
    print('Exported FADT contains host-process pointers; these files are diagnostic artifacts, not flash images.')


if __name__ == '__main__':
    main()
