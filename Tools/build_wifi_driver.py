#!/usr/bin/env python3
"""Build the ARM64 WiFiCx test driver for Windows 11 build 22621."""

import argparse
import base64
import hashlib
from pathlib import Path
import re
import shutil
import struct
import subprocess
import tempfile

from build_touch_driver import pe_checksum
ROOT = Path(__file__).resolve().parents[1]
TOOLCHAIN = ROOT / "out/windows-toolchain"


def sign_catalog(log, package):
    record = re.search(rb"(?m)^WIFI_CATALOG_BASE64=([A-Za-z0-9+/=]+)\r?$", log.read_bytes())
    if record is None:
        raise RuntimeError("WinPE log has no complete MakeCat result")
    signer = shutil.which("osslsigncode") or "/opt/homebrew/bin/osslsigncode"
    cert = ROOT / "out/ufs-driver/test-cert.pem"
    key = ROOT / "out/ufs-driver/test-key.pem"
    with tempfile.TemporaryDirectory(prefix="wifi-catalog-", dir=package.parent) as directory:
        raw = Path(directory) / "unsigned.cat"
        signed = Path(directory) / "signed.cat"
        catalog = base64.b64decode(record[1], validate=True)
        inf_digest = hashlib.sha256((package / "Exynos8895Wifi.inf").read_bytes()).digest()
        # The INF member uses a flat SHA-256 hash in a DER OCTET STRING.
        if bytes((0x04, len(inf_digest))) + inf_digest not in catalog:
            raise RuntimeError("the catalog does not contain the current INF digest")
        raw.write_bytes(catalog)
        subprocess.run([
            signer, "sign", "-certs", str(cert), "-key", str(key), "-h", "sha256",
            "-n", "Exynos 8895 WiFiCx development driver", "-in", str(raw), "-out", str(signed),
        ], check=True)
        subprocess.run([
            signer, "verify", "-CAfile", str(cert), "-catalog", str(signed),
            "-in", str(package / "Exynos8895Wifi.sys"),
        ], check=True)
        subprocess.run([
            "openssl", "x509", "-in", str(cert), "-outform", "DER",
            "-out", str(package / "Exynos8895Wifi-Test.cer"),
        ], check=True)
        signed.replace(package / "Exynos8895Wifi.cat")
    print(package)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    inputs = parser.add_mutually_exclusive_group(required=True)
    inputs.add_argument("firmware_dir", type=Path, nargs="?", help="local s8_wlan_fw.h directory")
    inputs.add_argument("--catalog-log", type=Path, help="sign the catalog from a MakeCat WinPE log")
    args = parser.parse_args()
    out = ROOT / "out/wifi-driver"
    package = out / "package"
    if args.catalog_log is not None:
        sign_catalog(args.catalog_log, package)
        return
    if not (args.firmware_dir / "s8_wlan_fw.h").is_file():
        parser.error("the local s8_wlan_fw.h is required")

    out.mkdir(parents=True, exist_ok=True)
    wdk = TOOLCHAIN / "wdk/c"
    sdk = TOOLCHAIN / "microsoft.windows.sdk.cpp/c"
    km_headers = wdk / "Include/10.0.26100.0/km"
    sdk_shared = sdk / "Include/10.0.26100.0/shared"
    wdf_headers = out / "include/wdf-1.33"
    # Clang requires the fixed underlying type on both WDK enum declarations.
    shutil.copytree(wdk / "Include/wdf/kmdf/1.33", wdf_headers, dirs_exist_ok=True)
    request = wdf_headers / "wdfrequest.h"
    declaration = "typedef enum _WDF_REQUEST_TYPE {"
    contents = request.read_text()
    if contents.count(declaration) != 1:
        raise RuntimeError("unexpected WDF_REQUEST_TYPE declaration")
    request.write_text(contents.replace(declaration, """#ifdef __cplusplus
typedef enum _WDF_REQUEST_TYPE : int {
#else
typedef enum _WDF_REQUEST_TYPE {
#endif"""))
    includes = [
        km_headers, km_headers / "crt", km_headers.parent / "shared",
        sdk_shared, sdk_shared / "netcx/shared/1.0",
        sdk_shared.parent / "ucrt", wdf_headers,
        km_headers / "netcx/kmdf/adapter/2.2", km_headers / "wificx/1.0",
        km_headers / "wlan/2.0",
    ]
    source = ROOT / "Drivers/Exynos8895Wifi"
    transport = source / "Transport.c"
    objects = []
    for file in (*sorted(source.glob("Cx*.cpp")), transport):
        obj = out / file.with_suffix(".obj").name
        flags = ["-DWLAN_SCAN_TEST", "-Wno-unused-function"] if file == transport else []
        language = ["-std=c11"] if file == transport else [
            "-std=c++17", "-fno-exceptions", "-fno-rtti", "-fcheck-new", "-Wno-duplicate-decl-specifier",
        ]
        subprocess.run([
            "clang", "--target=aarch64-pc-windows-msvc", *language, "-ffreestanding",
            "-fms-extensions", "-fms-compatibility", "-D_ARM64_", "-D_WIN64",
            "-DNTDDI_VERSION=0x0A00000C", "-DWINVER=0x0A00", "-DWLAN_NATIVE",
            "-DKMDF_VERSION_MAJOR=1", "-DKMDF_VERSION_MINOR=33",
            "-DKMDF_MINIMUM_VERSION_REQUIRED=33",
            "-O2", "-Wall", "-Wextra", "-Werror", *flags,
            *(flag for directory in includes for flag in ("-isystem", str(directory))),
            "-I", str(args.firmware_dir), "-c", str(file), "-o", str(obj),
        ], check=True)
        objects.append(obj)

    km = wdk / "Lib/10.0.26100.0/km/ARM64"
    kmdf = wdk / "Lib/wdf/kmdf/ARM64/1.33"
    raw = out / "Exynos8895Wifi-unsigned.sys"
    subprocess.run([
        "lld-link", "/driver", "/subsystem:native,10.00", "/machine:arm64", "/entry:FxDriverEntry",
        "/nodefaultlib", "/tsaware:no", "/opt:ref", "/timestamp:0",
        f"/out:{raw}", *map(str, objects),
        *(str(kmdf / lib) for lib in ("wdfdriverentry.lib", "wdfldr.lib")),
        *(str(km / lib) for lib in (
            "ntoskrnl.lib", "hal.lib", "cng.lib", "bufferoverflowfastfailk.lib", "libcntpr.lib",
            "netcx/kmdf/adapter/2.2/netadaptercxstub.lib", "wificx/1.0/wificxstub.lib",
            "wlan/2.0/WificxTLVGenParse.lib", "ntstrsafe.lib", "ksecdd.lib",
        )),
    ], check=True)
    image = bytearray(raw.read_bytes())
    pe = struct.unpack_from("<I", image, 0x3C)[0]
    if (image[pe:pe + 4] != b"PE\0\0"
            or struct.unpack_from("<H", image, pe + 4)[0] != 0xAA64
            or struct.unpack_from("<H", image, pe + 24 + 68)[0] != 1
            or not all(struct.unpack_from("<II", image, pe + 24 + 112 + 5 * 8))):
        raise RuntimeError("expected a relocatable ARM64 kernel driver")
    struct.pack_into("<I", image, pe + 24 + 64, pe_checksum(image))
    raw.write_bytes(image)

    signer = shutil.which("osslsigncode") or "/opt/homebrew/bin/osslsigncode"
    cert = ROOT / "out/ufs-driver/test-cert.pem"
    key = ROOT / "out/ufs-driver/test-key.pem"
    candidate = out / "Exynos8895Wifi-signed.tmp"
    candidate.unlink(missing_ok=True)
    subprocess.run([
        signer, "sign", "-certs", str(cert), "-key", str(key), "-h", "sha256",
        "-n", "Exynos 8895 WiFiCx development driver", "-in", str(raw), "-out", str(candidate),
    ], check=True)
    subprocess.run([signer, "verify", "-CAfile", str(cert), "-in", str(candidate)], check=True)
    package.mkdir(exist_ok=True)
    (package / "Exynos8895Wifi.cat").unlink(missing_ok=True)
    candidate.replace(package / "Exynos8895Wifi.sys")
    inf = (source / "Exynos8895Wifi.inf").read_text()
    (package / "Exynos8895Wifi.inf").write_bytes(inf.replace("\n", "\r\n").encode("ascii"))
    shutil.copyfile(source / "LICENSE.WiFiCx", package / "LICENSE.WiFiCx")
    print(package)


if __name__ == "__main__":
    main()
