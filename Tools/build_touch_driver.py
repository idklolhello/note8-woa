#!/usr/bin/env python3
"""Build, PE-validate, and test-sign Exynos8895Touch.sys for Windows 11 ARM64."""
import glob
import os
from pathlib import Path
import shutil
import struct
import subprocess

ROOT = Path(__file__).resolve().parents[1]
TC = ROOT / "out/windows-toolchain"
OUT = ROOT / "out/touch-driver"
SRC = ROOT / "Drivers/Exynos8895Touch/Exynos8895Touch.c"
INF = ROOT / "Drivers/Exynos8895Touch/Exynos8895Touch.inf"


def pe_checksum(data: bytearray) -> int:
    pe_off = struct.unpack_from("<I", data, 0x3C)[0]
    csum_off = pe_off + 24 + 64
    data[csum_off:csum_off + 4] = b"\x00\x00\x00\x00"
    total = 0
    for i in range(0, len(data), 2):
        word = struct.unpack_from("<H", data, i)[0] if i + 2 <= len(data) else data[i]
        total += word
        total = (total & 0xFFFF) + (total >> 16)
    total = (total & 0xFFFF) + (total >> 16)
    return (total + len(data)) & 0xFFFFFFFF


def main() -> None:
    OUT.mkdir(parents=True, exist_ok=True)
    lld = Path(glob.glob(str(Path.home() / ".rustup/toolchains/*/lib/rustlib/aarch64-apple-darwin/bin/gcc-ld/lld-link"))[0])
    env = os.environ.copy()
    env["DYLD_LIBRARY_PATH"] = str(lld.parents[5] / "lib")

    obj = OUT / "Exynos8895Touch.obj"
    raw_sys = OUT / "Exynos8895Touch-unsigned.sys"
    signed_sys = OUT / "Exynos8895Touch.sys"

    wdk_inc = TC / "wdk/c/Include/10.0.26100.0"
    sdk_inc = TC / "microsoft.windows.sdk.cpp/c/Include/10.0.26100.0"
    wdk_lib = TC / "wdk/c/Lib/10.0.26100.0/km/arm64"

    compile_cmd = [
        "/usr/bin/clang",
        "-target", "aarch64-pc-windows-msvc",
        "-c", str(SRC),
        "-o", str(obj),
        "-Os", "-Wall", "-Wextra",
        "-Wno-microsoft-enum-forward-reference",
        "-Wno-microsoft-anon-tag",
        "-Wno-visibility",
        "-Wno-deprecated-declarations",
        "-Wno-pragma-pack",
        "-Wno-ignored-attributes",
        "-Wno-unknown-pragmas",
        "-Wno-invalid-token-paste",
        "-Wno-ignored-pragma-intrinsic",
        "-Wno-nonportable-include-path",
        "-Wno-unused-but-set-variable",
        "-fms-extensions", "-fms-compatibility",
        "-D_ARM64_", "-D_WIN64", "-DNTDDI_VERSION=0x0A00000C", "-DWINVER=0x0A00",
        "-I", str(wdk_inc / "km"),
        "-I", str(wdk_inc / "km/crt"),
        "-I", str(wdk_inc / "shared"),
        "-I", str(sdk_inc / "shared"),
        "-I", str(sdk_inc / "ucrt"),
    ]
    print("Compiling:", " ".join(compile_cmd[:6]))
    subprocess.run(compile_cmd, check=True)

    link_cmd = [
        str(lld),
        f"/out:{raw_sys}",
        "/driver",
        "/subsystem:native,10.00",
        "/machine:arm64",
        "/entry:DriverEntry",
        "/nodefaultlib",
        "/tsaware:no",
        "/opt:ref",
        str(obj),
        str(wdk_lib / "hidclass.lib"),
        str(wdk_lib / "ntoskrnl.lib"),
        str(wdk_lib / "hal.lib"),
        str(wdk_lib / "bufferoverflowfastfailk.lib"),
        str(wdk_lib / "no_cfg_support.lib"),
    ]
    print("Linking:", raw_sys.name)
    subprocess.run(link_cmd, env=env, check=True)

    data = bytearray(raw_sys.read_bytes())
    pe_off = struct.unpack_from("<I", data, 0x3C)[0]
    csum_off = pe_off + 24 + 64
    struct.pack_into("<I", data, csum_off, pe_checksum(data))
    raw_sys.write_bytes(data)

    if signed_sys.exists():
        signed_sys.unlink()
    subprocess.run([
        "/opt/homebrew/bin/osslsigncode", "sign",
        "-certs", str(ROOT / "out/ufs-driver/cs-cert.pem"),
        "-key", str(ROOT / "out/ufs-driver/test-key.pem"),
        "-h", "sha256",
        "-n", "Exynos 8895 Touchscreen HID Minidriver",
        "-in", str(raw_sys),
        "-out", str(signed_sys),
    ], check=True)

    subprocess.run([
        "/opt/homebrew/bin/osslsigncode", "verify",
        "-CAfile", str(ROOT / "out/ufs-driver/cs-cert.pem"),
        "-in", str(signed_sys),
    ], check=True)

    inf_out = OUT / "Exynos8895Touch.inf"
    inf_out.write_bytes(INF.read_text().replace("\r\n", "\n").replace("\n", "\r\n").encode("ascii"))

    from driver_catalog import build_unsigned_cat
    raw_cat = OUT / "Exynos8895Touch-unsigned.cat"
    signed_cat = OUT / "Exynos8895Touch.cat"
    tmp_cat = OUT / "Exynos8895Touch-cat.tmp"
    raw_cat.write_bytes(build_unsigned_cat(inf_out, signed_sys))
    tmp_cat.unlink(missing_ok=True)
    subprocess.run([
        "/opt/homebrew/bin/osslsigncode", "sign",
        "-certs", str(ROOT / "out/ufs-driver/cs-cert.pem"),
        "-key", str(ROOT / "out/ufs-driver/test-key.pem"),
        "-h", "sha256",
        "-n", "Exynos 8895 Touchscreen HID Minidriver",
        "-in", str(raw_cat),
        "-out", str(tmp_cat),
    ], check=True)
    tmp_cat.replace(signed_cat)
    subprocess.run([
        "/opt/homebrew/bin/osslsigncode", "verify",
        "-CAfile", str(ROOT / "out/ufs-driver/cs-cert.pem"),
        "-catalog", str(signed_cat),
        "-in", str(signed_sys),
    ], check=True)

    b = signed_sys.read_bytes()
    pe_off = struct.unpack_from("<I", b, 0x3C)[0]
    mach, = struct.unpack_from("<H", b, pe_off + 4)
    subsys, dllchars = struct.unpack_from("<HH", b, pe_off + 24 + 68)
    print(f"BUILT & SIGNED: {signed_sys} ({len(b)} bytes) Machine=0x{mach:04x} Subsys={subsys} DllChars=0x{dllchars:04x}")


if __name__ == "__main__":
    main()
