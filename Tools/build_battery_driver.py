#!/usr/bin/env python3
"""Build and test-sign the Galaxy S8 ARM64 battery miniclass on macOS."""
import os
from pathlib import Path
import shutil
import struct
import subprocess

from build_touch_driver import pe_checksum
from driver_catalog import build_unsigned_cat

ROOT = Path(__file__).resolve().parents[1]
NAME = "Exynos8895Battery"
WDK_VERSION = "10.0.26100.0"
KMDF_VERSION = "1.33"


def main():
    source = ROOT / "Drivers" / NAME
    output = ROOT / "out/battery"
    package = output / "package"
    package.mkdir(parents=True, exist_ok=True)
    toolchain = ROOT / "out/windows-toolchain"
    wdk = toolchain / "wdk/c"
    sdk = toolchain / "microsoft.windows.sdk.cpp/c"
    linker = shutil.which("lld-link") or next(
        iter(sorted(Path.home().glob(".rustup/toolchains/*/lib/rustlib/aarch64-apple-darwin/bin/gcc-ld/lld-link")))
    )
    env = os.environ.copy()
    if "/lib/rustlib/" in str(linker):
        env["DYLD_LIBRARY_PATH"] = str(Path(str(linker).split("/lib/rustlib/")[0]) / "lib")

    includes = [
        wdk / f"Include/{WDK_VERSION}/km",
        wdk / f"Include/{WDK_VERSION}/km/crt",
        wdk / f"Include/wdf/kmdf/{KMDF_VERSION}",
        sdk / f"Include/{WDK_VERSION}/shared",
        sdk / f"Include/{WDK_VERSION}/ucrt",
    ]
    objects = []
    for unit in ("Driver", "Hsi2c", "Max77865", "Miniclass"):
        obj = output / f"{unit}.obj"
        subprocess.run([
            "clang", "--target=aarch64-pc-windows-msvc", "-std=c11", "-O2",
            "-ffreestanding", "-fms-extensions", "-fms-compatibility", "-fno-stack-protector",
            "-mno-stack-arg-probe", "-D_ARM64_", "-D_ARM64", "-D_KERNEL_MODE", "-D_WIN64",
            "-DNTDDI_VERSION=0x0A00000C", "-Wno-ignored-attributes",
            "-DKMDF_VERSION_MAJOR=1", "-DKMDF_VERSION_MINOR=33",
            "-DKMDF_MINIMUM_VERSION_REQUIRED=33",
            "-Wno-invalid-token-paste", "-Wno-nonportable-include-path",
            *[part for include in includes for part in ("-isystem", str(include))],
            "-c", str(source / f"{unit}.c"), "-o", str(obj),
        ], check=True)
        objects.append(str(obj))

    km = wdk / f"Lib/{WDK_VERSION}/km/ARM64"
    wdf = wdk / f"Lib/wdf/kmdf/ARM64/{KMDF_VERSION}"
    raw = output / f"{NAME}-unsigned.sys"
    subprocess.run([
        str(linker), "/driver", "/tsaware:no", "/subsystem:native,10.00",
        "/machine:arm64", "/entry:FxDriverEntry", "/nodefaultlib", f"/out:{raw}",
        *objects, *[str(wdf / lib) for lib in ("wdfdriverentry.lib", "wdfldr.lib")],
        *[str(km / lib) for lib in (
            "ntoskrnl.lib", "hal.lib", "battc.lib", "wmilib.lib", "ntstrsafe.lib",
            "bufferoverflowfastfailk.lib", "libcntpr.lib",
        )],
    ], env=env, check=True)
    image = bytearray(raw.read_bytes())
    pe_offset = struct.unpack_from("<I", image, 0x3C)[0]
    if image[pe_offset:pe_offset + 6] != b"PE\0\0\x64\xaa":
        raise RuntimeError("Expected an ARM64 PE driver")
    struct.pack_into("<I", image, pe_offset + 24 + 64, pe_checksum(image))
    raw.write_bytes(image)

    trust = ROOT / "out/ufs-driver"
    cert = trust / "cs-cert.pem"
    signed = package / f"{NAME}.sys"
    temp = output / f"{NAME}-signed.tmp"
    temp.unlink(missing_ok=True)
    subprocess.run([
        "osslsigncode", "sign", "-certs", str(cert),
        "-key", str(trust / "test-key.pem"), "-h", "sha256",
        "-n", "Exynos 8895 Battery", "-in", str(raw), "-out", str(temp),
    ], check=True)
    subprocess.run([
        "osslsigncode", "verify", "-CAfile", str(cert),
        "-in", str(temp),
    ], check=True)
    temp.replace(signed)
    inf = (source / f"{NAME}.inf").read_text()
    inf_out = package / f"{NAME}.inf"
    inf_out.write_bytes(inf.replace("\n", "\r\n").encode("ascii"))
    (package / f"{NAME}.cdf").write_bytes(
        f"[CatalogHeader]\r\nName={NAME}.cat\r\n\r\n[CatalogFiles]\r\n"
        f"<HASH>{NAME}.inf={NAME}.inf\r\n<HASH>{NAME}.sys={NAME}.sys\r\n".encode("ascii")
    )
    raw_cat = output / f"{NAME}-unsigned.cat"
    signed_cat = package / f"{NAME}.cat"
    temp_cat = output / f"{NAME}-cat.tmp"
    raw_cat.write_bytes(build_unsigned_cat(inf_out, signed))
    temp_cat.unlink(missing_ok=True)
    subprocess.run([
        "osslsigncode", "sign", "-certs", str(cert),
        "-key", str(trust / "test-key.pem"), "-h", "sha256",
        "-n", "Exynos 8895 Battery", "-in", str(raw_cat), "-out", str(temp_cat),
    ], check=True)
    temp_cat.replace(signed_cat)
    subprocess.run([
        "osslsigncode", "verify", "-CAfile", str(cert),
        "-catalog", str(signed_cat), "-in", str(signed),
    ], check=True)
    cer_dst = package / f"{NAME}-Test.cer"
    subprocess.run(["openssl", "x509", "-in", str(cert), "-outform", "DER", "-out", str(cer_dst)], check=True)
    query_object = output / "BatteryQuery.obj"
    subprocess.run([
        "clang", "--target=aarch64-pc-windows-msvc", "-std=c11", "-O2",
        "-ffreestanding", "-fms-extensions", "-fms-compatibility", "-fno-stack-protector",
        "-mno-stack-arg-probe",
        *[part for include in (
            wdk / f"Include/{WDK_VERSION}/km/crt",
            *[sdk / f"Include/{WDK_VERSION}/{subdir}" for subdir in ("um", "shared", "ucrt")],
        ) for part in ("-isystem", str(include))],
        "-c", str(ROOT / "Tools/BatteryProbe/query.c"), "-o", str(query_object),
    ], check=True)
    arm = toolchain / "microsoft.windows.sdk.cpp.arm64/c/um/arm64"
    sdk_imports = {path.name.lower(): path for path in arm.iterdir()}
    subprocess.run([
        str(linker), "/entry:mainCRTStartup", "/subsystem:console,6.02", "/machine:arm64",
        "/nodefaultlib", f"/out:{output / 'BatteryQuery.exe'}", str(query_object),
        str(sdk_imports["kernel32.lib"]), str(sdk_imports["setupapi.lib"]),
    ], env=env, check=True)
    print(package)


if __name__ == "__main__":
    main()
