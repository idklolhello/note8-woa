#!/usr/bin/env python3
"""Build, package (.inf/.sys/.cat/.cer), and test-sign Exynos8895Buttons for ARM64."""
import glob
import os
from pathlib import Path
import shutil
import struct
import subprocess

from driver_catalog import build_unsigned_cat
from build_touch_driver import pe_checksum

ROOT = Path(__file__).resolve().parents[1]
NAME = "Exynos8895Buttons"
TC = ROOT / "out/windows-toolchain"
OUT = ROOT / "out/buttons-driver"
PKG = OUT / "package"
SRC = ROOT / f"Drivers/{NAME}/{NAME}.c"
INF = ROOT / f"Drivers/{NAME}/{NAME}.inf"


def main() -> None:
    OUT.mkdir(parents=True, exist_ok=True)
    PKG.mkdir(parents=True, exist_ok=True)
    lld = Path(glob.glob(str(Path.home() / ".rustup/toolchains/*/lib/rustlib/aarch64-apple-darwin/bin/gcc-ld/lld-link"))[0])
    env = os.environ.copy()
    env["DYLD_LIBRARY_PATH"] = str(lld.parents[5] / "lib")

    obj = OUT / f"{NAME}.obj"
    raw_sys = OUT / f"{NAME}-unsigned.sys"
    signed_sys = PKG / f"{NAME}.sys"

    wdk_inc = TC / "wdk/c/Include/10.0.26100.0"
    sdk_inc = TC / "microsoft.windows.sdk.cpp/c/Include/10.0.26100.0"
    wdk_lib = TC / "wdk/c/Lib/10.0.26100.0/km/arm64"

    subprocess.run([
        "/usr/bin/clang", "-target", "aarch64-pc-windows-msvc", "-c", str(SRC), "-o", str(obj),
        "-Os", "-Wall", "-Wextra",
        "-Wno-microsoft-enum-forward-reference", "-Wno-microsoft-anon-tag", "-Wno-visibility",
        "-Wno-deprecated-declarations", "-Wno-pragma-pack", "-Wno-ignored-attributes",
        "-Wno-unknown-pragmas", "-Wno-invalid-token-paste", "-Wno-ignored-pragma-intrinsic",
        "-Wno-nonportable-include-path", "-Wno-unused-but-set-variable",
        "-fms-extensions", "-fms-compatibility",
        "-D_ARM64_", "-D_WIN64", "-DNTDDI_VERSION=0x0A00000C", "-DWINVER=0x0A00",
        "-I", str(wdk_inc / "km"),
        "-I", str(wdk_inc / "km/crt"),
        "-I", str(wdk_inc / "shared"),
        "-I", str(sdk_inc / "shared"),
        "-I", str(sdk_inc / "ucrt"),
    ], check=True)

    subprocess.run([
        str(lld), f"/out:{raw_sys}", "/driver", "/subsystem:native,10.00", "/machine:arm64",
        "/entry:DriverEntry", "/nodefaultlib", "/tsaware:no", "/opt:ref",
        str(obj),
        str(wdk_lib / "hidclass.lib"),
        str(wdk_lib / "ntoskrnl.lib"),
        str(wdk_lib / "hal.lib"),
        str(wdk_lib / "bufferoverflowfastfailk.lib"),
        str(wdk_lib / "no_cfg_support.lib"),
    ], env=env, check=True)

    data = bytearray(raw_sys.read_bytes())
    pe_off = struct.unpack_from("<I", data, 0x3C)[0]
    struct.pack_into("<I", data, pe_off + 24 + 64, pe_checksum(data))
    raw_sys.write_bytes(data)

    trust = ROOT / "out/ufs-driver"
    cert = trust / "cs-cert.pem"
    key = trust / "test-key.pem"
    tmp_sys = OUT / f"{NAME}-signed.tmp"
    tmp_sys.unlink(missing_ok=True)
    subprocess.run([
        "/opt/homebrew/bin/osslsigncode", "sign", "-certs", str(cert), "-key", str(key),
        "-h", "sha256", "-n", "Exynos 8895 Hardware Buttons", "-in", str(raw_sys), "-out", str(tmp_sys),
    ], check=True)
    subprocess.run(["/opt/homebrew/bin/osslsigncode", "verify", "-CAfile", str(cert), "-in", str(tmp_sys)], check=True)
    tmp_sys.replace(signed_sys)

    inf_out = PKG / f"{NAME}.inf"
    inf_out.write_bytes(INF.read_text().replace("\r\n", "\n").replace("\n", "\r\n").encode("ascii"))

    raw_cat = OUT / f"{NAME}-unsigned.cat"
    signed_cat = PKG / f"{NAME}.cat"
    tmp_cat = OUT / f"{NAME}-cat.tmp"
    raw_cat.write_bytes(build_unsigned_cat(inf_out, signed_sys))
    tmp_cat.unlink(missing_ok=True)
    subprocess.run([
        "/opt/homebrew/bin/osslsigncode", "sign", "-certs", str(cert), "-key", str(key),
        "-h", "sha256", "-n", "Exynos 8895 Hardware Buttons", "-in", str(raw_cat), "-out", str(tmp_cat),
    ], check=True)
    tmp_cat.replace(signed_cat)
    subprocess.run([
        "/opt/homebrew/bin/osslsigncode", "verify", "-CAfile", str(cert),
        "-catalog", str(signed_cat), "-in", str(signed_sys),
    ], check=True)

    subprocess.run(["openssl", "x509", "-in", str(cert), "-outform", "der", "-out", str(PKG / f"{NAME}-Test.cer")], check=True)
    print("Built and verified:", PKG)


if __name__ == "__main__":
    main()
