#!/usr/bin/env python3
"""Build and test-sign Exynos8895MaliWddm.sys for ARM64 WinPE/Windows 11."""

import argparse
import base64
import hashlib
from pathlib import Path
import secrets
import shutil
import struct
import subprocess
import tempfile
import time

from driver_catalog import _cat_entry_flat_sha1, _cat_entry_pe_sha1, _ctx, _int_one, _null, _octet, _oid, _seq, _set, _tlv
from build_touch_driver import pe_checksum
ROOT = Path(__file__).resolve().parents[1]
TOOLCHAIN = ROOT / "out/windows-toolchain"


def pe_any_authenticode_sha1(pe_bytes: bytes) -> bytes:
    """Compute Authenticode SHA-1 for either PE32 (0x10b) or PE32+ (0x20b)."""
    pe_off = struct.unpack_from("<I", pe_bytes, 0x3C)[0]
    opt_off = pe_off + 24
    magic = struct.unpack_from("<H", pe_bytes, opt_off)[0]
    checksum_off = opt_off + 64
    if magic == 0x20B:
        cert_dir_off = opt_off + 144
    elif magic == 0x10B:
        cert_dir_off = opt_off + 128
    else:
        raise RuntimeError(f"Unsupported PE magic {magic:#x}")
    cert_va, cert_sz = struct.unpack_from("<II", pe_bytes, cert_dir_off)
    limit = cert_va if cert_va and cert_sz else len(pe_bytes)
    h = hashlib.sha1()
    h.update(pe_bytes[:checksum_off])
    h.update(pe_bytes[checksum_off + 4:cert_dir_off])
    h.update(pe_bytes[cert_dir_off + 8:limit])
    return h.digest()


def build_mali_unsigned_cat(package: Path) -> bytes:
    inf_sha1 = hashlib.sha1((package / "Exynos8895MaliWddm.inf").read_bytes()).digest()
    entries = [_cat_entry_flat_sha1(inf_sha1)]
    for pe_name in (
        "Exynos8895MaliWddm.sys",
        "maliumd_fwd.dll",
        "maliumd_arm64.dll",
        "maliumd_x64.dll",
        "maliumd_x86.dll",
    ):
        entries.append(_cat_entry_pe_sha1(pe_any_authenticode_sha1((package / pe_name).read_bytes())))
    utc_str = time.strftime("%y%m%d%H%M%SZ", time.gmtime()).encode("ascii")
    ctl_body = _seq(
        _seq(_oid("1.3.6.1.4.1.311.12.1.1")),
        _octet(secrets.token_bytes(16)),
        _tlv(0x17, utc_str),
        _seq(_oid("1.3.6.1.4.1.311.12.1.2"), _null()),
        _seq(*entries),
    )
    content_info = _seq(_oid("1.3.6.1.4.1.311.10.1"), _ctx(0, ctl_body, constructed=True))
    signed_data = _seq(_int_one(), _set(), content_info, _set())
    return _seq(_oid("1.2.840.113549.1.7.2"), _ctx(0, signed_data, constructed=True))


SOURCES = [
    "adapter.c",
    "display.c",
    "memory.c",
    "command.c",
    "version.c",
    "probe.c",
    "wddm2x.c",
    "maligpu.c",
    "cache.c",
    "exynos_platform.c",
]


def sign_catalog(log_path: Path, package: Path) -> None:
    text = log_path.read_bytes().decode("latin1")
    marker = "MALI_CATALOG_BASE64="
    idx = text.rfind(marker)
    if idx < 0:
        raise RuntimeError(f"MALI_CATALOG_BASE64 not found in {log_path}")
    b64 = text[idx + len(marker):].splitlines()[0].strip()
    catalog = base64.b64decode(b64, validate=True)
    inf_sha1 = hashlib.sha1((package / "Exynos8895MaliWddm.inf").read_bytes()).digest()
    if bytes((0x04, len(inf_sha1))) + inf_sha1 not in catalog:
        raise RuntimeError("Catalog does not contain current INF digest")

    cert = ROOT / "out/ufs-driver/cs-cert.pem"
    key = ROOT / "out/ufs-driver/test-key.pem"
    signer = shutil.which("osslsigncode") or "/opt/homebrew/bin/osslsigncode"
    with tempfile.TemporaryDirectory(prefix="mali-cat-", dir=package.parent) as tmp:
        raw = Path(tmp) / "unsigned.cat"
        signed = Path(tmp) / "signed.cat"
        raw.write_bytes(catalog)
        subprocess.run([
            signer, "sign", "-certs", str(cert), "-key", str(key), "-h", "sha256",
            "-n", "Exynos 8895 Mali-G71 WDDM", "-in", str(raw), "-out", str(signed),
        ], check=True)
        for pe_name in (
            "Exynos8895MaliWddm.sys",
            "maliumd_fwd.dll",
            "maliumd_arm64.dll",
            "maliumd_x64.dll",
            "maliumd_x86.dll",
        ):
            subprocess.run([
                signer, "verify", "-CAfile", str(cert), "-catalog", str(signed),
                "-in", str(package / pe_name),
            ], check=True)
        signed.replace(package / "Exynos8895MaliWddm.cat")
    print("Signed and verified:", package / "Exynos8895MaliWddm.cat")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--catalog-log", type=Path, help="Sign Exynos8895MaliWddm.cat from WinPE ramoops log")
    parser.add_argument("--output", type=Path, default=ROOT / "out/mali-wddm",
                        help="Directory for build products and the driver package")
    parser.add_argument("--umd-dir", type=Path, default=ROOT / "out/mali-umd",
                        help="Directory containing the four Panfrost UMDs with their package names")
    args = parser.parse_args()

    out = args.output.resolve()
    obj_dir = out / "obj"
    package = out / "package"
    if args.catalog_log is not None:
        sign_catalog(args.catalog_log, package)
        return
    out.mkdir(parents=True, exist_ok=True)
    obj_dir.mkdir(parents=True, exist_ok=True)
    package.mkdir(parents=True, exist_ok=True)

    wdk = TOOLCHAIN / "wdk/c"
    sdk = TOOLCHAIN / "microsoft.windows.sdk.cpp/c"
    src_dir = ROOT / "Drivers/Exynos8895MaliWddm"

    includes = [
        src_dir,
        wdk / "Include/10.0.26100.0/km",
        wdk / "Include/10.0.26100.0/km/crt",
        wdk / "Include/10.0.26100.0/shared",
        sdk / "Include/10.0.26100.0/shared",
        sdk / "Include/10.0.26100.0/ucrt",
    ]

    clang = shutil.which("clang") or "/usr/bin/clang"
    lld_link = shutil.which("lld-link") or "/opt/homebrew/opt/lld/bin/lld-link"
    signer = shutil.which("osslsigncode") or "/opt/homebrew/bin/osslsigncode"

    cflags = [
        "--target=aarch64-pc-windows-msvc",
        "-std=c11",
        "-ffreestanding",
        "-fms-extensions",
        "-fms-compatibility",
        "-D_ARM64_",
        "-D_WIN64",
        "-D_KERNEL_MODE",
        "-DNTDDI_VERSION=0x0A000010",
        "-DWINVER=0x0A00",
        "-DMW_BUILD=1",
        "-O2",
        "-Wall",
        "-Wextra",
        "-Wno-microsoft-enum-forward-reference",
        "-Wno-microsoft-anon-tag",
        "-Wno-gnu-zero-variadic-macro-arguments",
        "-Wno-unknown-pragmas",
        "-Wno-ignored-attributes",
        "-Wno-pragma-pack",
        "-Wno-unused-parameter",
        "-Wno-missing-field-initializers",
        "-Wno-nonportable-include-path",
        "-I", str(src_dir),
        *(flag for d in includes[1:] for flag in ("-isystem", str(d))),
    ]

    objs = []
    for name in SOURCES:
        src = src_dir / name
        obj = obj_dir / (src.stem + ".obj")
        subprocess.run([clang, *cflags, "-c", str(src), "-o", str(obj)], check=True)
        objs.append(str(obj))

    raw = out / "Exynos8895MaliWddm-unsigned.sys"
    km = wdk / "Lib/10.0.26100.0/km/ARM64"
    subprocess.run([
        lld_link,
        "/driver",
        "/subsystem:native,10.00",
        "/machine:arm64",
        "/entry:GsDriverEntry",
        "/nodefaultlib",
        "/tsaware:no",
        "/opt:ref",
        "/timestamp:0",
        f"/out:{raw}",
        *objs,
        str(km / "displib.lib"),
        str(km / "ntoskrnl.lib"),
        str(km / "hal.lib"),
        str(km / "bufferoverflowfastfailk.lib"),
        str(km / "libcntpr.lib"),
        str(km / "ntstrsafe.lib"),
    ], check=True)

    image = bytearray(raw.read_bytes())
    pe = struct.unpack_from("<I", image, 0x3C)[0]
    if image[pe:pe + 4] != b"PE\0\0" or struct.unpack_from("<H", image, pe + 4)[0] != 0xAA64:
        raise RuntimeError("expected an ARM64 PE driver image")
    opt = pe + 24
    if struct.unpack_from("<H", image, opt + 70)[0] & 0x8000:
        raise RuntimeError("TSAWARE flag is invalid for drivers")
    if struct.unpack_from("<H", image, pe + 22)[0] & 1:
        raise RuntimeError("Driver relocations were stripped")
    struct.pack_into("<I", image, opt + 64, pe_checksum(image))
    raw.write_bytes(image)

    cert = ROOT / "out/ufs-driver/cs-cert.pem"
    key = ROOT / "out/ufs-driver/test-key.pem"
    signed = out / "Exynos8895MaliWddm-signed.tmp"
    signed.unlink(missing_ok=True)
    subprocess.run([
        signer, "sign", "-certs", str(cert), "-key", str(key), "-h", "sha256",
        "-n", "Exynos 8895 Mali-G71 WDDM", "-in", str(raw), "-out", str(signed),
    ], check=True)
    subprocess.run([signer, "verify", "-CAfile", str(cert), "-in", str(signed)], check=True)

    signed.replace(package / "Exynos8895MaliWddm.sys")
    for name in ("Exynos8895MaliWddm.inf", "Exynos8895MaliWddm.cdf"):
        text = (src_dir / name).read_text().replace("\r\n", "\n").replace("\n", "\r\n")
        (package / name).write_bytes(text.encode("ascii"))

    # A caller can pre-stage the exact UMDs in the package or provide new ones.
    for name in ("maliumd_fwd.dll", "maliumd_arm64.dll", "maliumd_x64.dll", "maliumd_x86.dll"):
        source = args.umd_dir / name
        if source.is_file() and source.resolve() != (package / name).resolve():
            shutil.copyfile(source, package / name)
        if not (package / name).is_file():
            raise FileNotFoundError(f"Missing Panfrost UMD: {source}")

    # Copy test cert as DER (.cer) for Windows 11/WinPE certutil
    subprocess.run([
        "openssl", "x509", "-in", str(cert), "-outform", "der",
        "-out", str(package / "Exynos8895MaliWddm-Test.cer"),
    ], check=True)

    # Build and sign Exynos8895MaliWddm.cat locally
    with tempfile.TemporaryDirectory(prefix="mali-cat-", dir=package.parent) as tmp:
        raw_cat = Path(tmp) / "unsigned.cat"
        signed_cat = Path(tmp) / "signed.cat"
        raw_cat.write_bytes(build_mali_unsigned_cat(package))
        subprocess.run([
            signer, "sign", "-certs", str(cert), "-key", str(key), "-h", "sha256",
            "-n", "Exynos 8895 Mali-G71 WDDM", "-in", str(raw_cat), "-out", str(signed_cat),
        ], check=True)
        for pe_name in (
            "Exynos8895MaliWddm.sys",
            "maliumd_fwd.dll",
            "maliumd_arm64.dll",
            "maliumd_x64.dll",
            "maliumd_x86.dll",
        ):
            subprocess.run([
                signer, "verify", "-CAfile", str(cert), "-catalog", str(signed_cat),
                "-in", str(package / pe_name),
            ], check=True)
        signed_cat.replace(package / "Exynos8895MaliWddm.cat")

    # Build freestanding wddm_check.exe
    um_src = ROOT / "Tools/MaliWddm/wddm_check.c"
    um_obj = out / "wddm_check.obj"
    um_exe = out / "wddm_check.exe"
    arm_lib = TOOLCHAIN / "microsoft.windows.sdk.cpp.arm64/c/um/arm64"
    subprocess.run([
        clang,
        "--target=aarch64-pc-windows-msvc",
        "-std=c11",
        "-ffreestanding",
        "-mno-stack-arg-probe",
        "-fno-stack-protector",
        "-fms-extensions",
        "-fms-compatibility",
        "-D_ARM64_",
        "-D_WIN64",
        "-O2",
        "-Wall",
        "-Wno-nonportable-include-path",
        "-Wno-unknown-pragmas",
        "-Wno-ignored-attributes",
        "-I", str(src_dir),
        "-isystem", str(wdk / "Include/10.0.26100.0/km/crt"),
        "-isystem", str(sdk / "Include/10.0.26100.0/um"),
        "-isystem", str(sdk / "Include/10.0.26100.0/shared"),
        "-isystem", str(sdk / "Include/10.0.26100.0/ucrt"),
        "-c", str(um_src), "-o", str(um_obj),
    ], check=True)
    subprocess.run([
        lld_link,
        "/subsystem:console,6.02",
        "/machine:arm64",
        "/entry:mainCRTStartup",
        "/nodefaultlib",
        f"/out:{um_exe}",
        str(um_obj),
        str(arm_lib / "kernel32.Lib"),
    ], check=True)

    # Build freestanding MaliCatDump.exe
    cat_src = ROOT / "Tools/MaliWddm/MaliCatDump.c"
    cat_obj = out / "MaliCatDump.obj"
    cat_exe = out / "MaliCatDump.exe"
    subprocess.run([
        clang,
        "--target=aarch64-pc-windows-msvc",
        "-std=c11",
        "-ffreestanding",
        "-mno-stack-arg-probe",
        "-fno-stack-protector",
        "-fms-extensions",
        "-fms-compatibility",
        "-D_ARM64_",
        "-D_WIN64",
        "-O2",
        "-Wno-nonportable-include-path",
        "-Wno-unknown-pragmas",
        "-Wno-ignored-attributes",
        "-isystem", str(wdk / "Include/10.0.26100.0/km/crt"),
        "-isystem", str(sdk / "Include/10.0.26100.0/um"),
        "-isystem", str(sdk / "Include/10.0.26100.0/shared"),
        "-c", str(cat_src), "-o", str(cat_obj),
    ], check=True)
    subprocess.run([
        lld_link,
        "/subsystem:console,6.02",
        "/machine:arm64",
        "/entry:mainCRTStartup",
        "/nodefaultlib",
        f"/out:{cat_exe}",
        str(cat_obj),
        str(arm_lib / "kernel32.Lib"),
        str(arm_lib / "crypt32.Lib"),
    ], check=True)

    print("Built package:", package)


if __name__ == "__main__":
    main()
