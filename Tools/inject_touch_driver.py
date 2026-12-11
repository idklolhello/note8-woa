#!/usr/bin/env python3
"""Offline SYSTEM registry hive injector for Exynos8895Touch on Win11 ARM64."""
import ctypes
from ctypes import c_char_p, c_int, c_size_t, c_void_p, c_uint64, Structure, POINTER, byref
from pathlib import Path
import shutil
import struct
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
LIBHIVEX_PATH = "/opt/homebrew/lib/libhivex.dylib"

REG_SZ = 1
REG_EXPAND_SZ = 2
REG_BINARY = 3
REG_DWORD = 4
REG_MULTI_SZ = 7

HIVEX_OPEN_WRITE = 4

VERSION_BLOB_HIDCLASS = bytes.fromhex(
    "ffff0c00"
    "00000000"
    "a0175a74d374d011b6fe00a0c90f57da"
    "00808ca3c594c601"
    "aa045d5800000a00"
    "0000000000000000"
)
DRIVER_DATE_DATA = bytes.fromhex("00808ca3c594c601")


class HiveSetValue(Structure):
    _fields_ = [
        ("key", c_char_p),
        ("t", c_int),
        ("len", c_size_t),
        ("value", c_char_p),
    ]


lib = ctypes.CDLL(LIBHIVEX_PATH)
lib.hivex_open.argtypes = [c_char_p, c_int]
lib.hivex_open.restype = c_void_p
lib.hivex_close.argtypes = [c_void_p]
lib.hivex_close.restype = c_int
lib.hivex_root.argtypes = [c_void_p]
lib.hivex_root.restype = c_size_t
lib.hivex_node_get_child.argtypes = [c_void_p, c_size_t, c_char_p]
lib.hivex_node_get_child.restype = c_size_t
lib.hivex_node_add_child.argtypes = [c_void_p, c_size_t, c_char_p]
lib.hivex_node_add_child.restype = c_size_t
lib.hivex_node_set_value.argtypes = [c_void_p, c_size_t, POINTER(HiveSetValue), c_int]
lib.hivex_node_set_value.restype = c_int
lib.hivex_commit.argtypes = [c_void_p, c_char_p, c_int]
lib.hivex_commit.restype = c_int


def ensure_path(h, root, parts):
    node = root
    for p in parts:
        child = lib.hivex_node_get_child(h, node, p.encode("utf-8"))
        if child == 0:
            child = lib.hivex_node_add_child(h, node, p.encode("utf-8"))
            if child == 0:
                raise RuntimeError(f"Failed creating node {p} in {'/'.join(parts)}")
        node = child
    return node


def set_val(h, node, name, rtype, data):
    buf = ctypes.create_string_buffer(data, len(data))
    v = HiveSetValue(
        name.encode("utf-8"),
        rtype,
        len(data),
        ctypes.cast(buf, c_char_p),
    )
    if lib.hivex_node_set_value(h, node, byref(v), 0) != 0:
        raise RuntimeError(f"Failed setting value {name}")


def sz(s: str) -> bytes:
    return (s + "\x00").encode("utf-16le")


def msz(items) -> bytes:
    return ("".join(x + "\x00" for x in items) + "\x00").encode("utf-16le")


def dw(x: int) -> bytes:
    return struct.pack("<I", x)


def find_free_class_idx(hive_path: Path, guid: str) -> str:
    p = subprocess.run(
        ["hivexsh", str(hive_path)],
        input=f"cd ControlSet001\ncd Control\ncd Class\ncd {guid}\nls\n",
        text=True,
        capture_output=True,
        check=True,
    )
    existing = set(x.strip() for x in p.stdout.splitlines() if x.strip().isdigit() and len(x.strip()) == 4)
    for i in range(100):
        cand = f"{i:04d}"
        if cand not in existing:
            return cand
    raise RuntimeError("No free class index")


def main():
    src = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / "out/win11-pretouch/SYSTEM"
    dst = Path(sys.argv[2]) if len(sys.argv) > 2 else ROOT / "out/win11-pretouch/SYSTEM.touch"
    shutil.copyfile(src, dst)

    hid_guid = "{745a17a0-74d3-11d0-b6fe-00a0c90f57da}"
    class_idx = find_free_class_idx(dst, hid_guid)
    print(f"Using Class\\{hid_guid}\\{class_idx}")

    pkg_id = "exynos8895touch.inf_arm64_0000000000000001"
    inf_sec = "Exynos8895Touch_Inst.NT"
    desc = "Samsung Y761 HID Touchscreen (Exynos 8895)"

    h = lib.hivex_open(str(dst).encode("utf-8"), HIVEX_OPEN_WRITE)
    if not h:
        raise RuntimeError("hivex_open failed")

    try:
        root = lib.hivex_root(h)

        # 1. ControlSet001\Services\Exynos8895Touch
        svc = ensure_path(h, root, ["ControlSet001", "Services", "Exynos8895Touch"])
        set_val(h, svc, "Type", REG_DWORD, dw(1))
        set_val(h, svc, "Start", REG_DWORD, dw(3))
        set_val(h, svc, "ErrorControl", REG_DWORD, dw(1))
        set_val(h, svc, "Group", REG_SZ, sz("Extended Base"))
        set_val(h, svc, "ImagePath", REG_EXPAND_SZ, sz(r"\SystemRoot\System32\drivers\Exynos8895Touch.sys"))
        set_val(h, svc, "DisplayName", REG_SZ, sz("Exynos 8895 Touchscreen HID Minidriver"))
        set_val(h, svc, "Owners", REG_MULTI_SZ, msz(["exynos8895touch.inf"]))

        # 2. ControlSet001\Control\CriticalDeviceDatabase\ACPI#EXYN8896
        cdd = ensure_path(h, root, ["ControlSet001", "Control", "CriticalDeviceDatabase", "ACPI#EXYN8896"])
        set_val(h, cdd, "Service", REG_SZ, sz("Exynos8895Touch"))
        set_val(h, cdd, "ClassGUID", REG_SZ, sz(hid_guid))

        # 3. ControlSet001\Control\Class\{745a17a0-...}\0000
        cls_node = ensure_path(h, root, ["ControlSet001", "Control", "Class", hid_guid, class_idx])
        set_val(h, cls_node, "DriverDesc", REG_SZ, sz(desc))
        set_val(h, cls_node, "ProviderName", REG_SZ, sz("Exynos8895"))
        set_val(h, cls_node, "DriverDateData", REG_BINARY, DRIVER_DATE_DATA)
        set_val(h, cls_node, "DriverDate", REG_SZ, sz("6-21-2006"))
        set_val(h, cls_node, "DriverVersion", REG_SZ, sz("10.0.22621.1194"))
        set_val(h, cls_node, "InfPath", REG_SZ, sz("exynos8895touch.inf"))
        set_val(h, cls_node, "InfSection", REG_SZ, sz(inf_sec))
        set_val(h, cls_node, "MatchingDeviceId", REG_SZ, sz(r"ACPI\EXYN8896"))

        # 4. ControlSet001\Enum\ACPI\EXYN8896\0
        enum_node = ensure_path(h, root, ["ControlSet001", "Enum", "ACPI", "EXYN8896", "0"])
        set_val(h, enum_node, "Capabilities", REG_DWORD, dw(0x30))
        set_val(h, enum_node, "ContainerID", REG_SZ, sz("{00000000-0000-0000-ffff-ffffffffffff}"))
        set_val(h, enum_node, "HardwareID", REG_MULTI_SZ, msz([r"ACPI\VEN_EXYN&DEV_8896", r"ACPI\EXYN8896", "*EXYN8896"]))
        set_val(h, enum_node, "ClassGUID", REG_SZ, sz(hid_guid))
        set_val(h, enum_node, "Service", REG_SZ, sz("Exynos8895Touch"))
        set_val(h, enum_node, "DeviceDesc", REG_SZ, sz(desc))
        set_val(h, enum_node, "Driver", REG_SZ, sz(f"{hid_guid}\\{class_idx}"))
        set_val(h, enum_node, "Mfg", REG_SZ, sz("Exynos8895"))
        set_val(h, enum_node, "ConfigFlags", REG_DWORD, dw(0))
        dev_params = ensure_path(h, enum_node, ["Device Parameters"])
        set_val(h, dev_params, "EnhancedPowerManagementEnabled", REG_DWORD, dw(1))
        set_val(h, dev_params, "LegacyTouchScaling", REG_DWORD, dw(0))

        # 5. DriverDatabase entries
        dev_id = ensure_path(h, root, ["DriverDatabase", "DeviceIds", "ACPI", "EXYN8896"])
        set_val(h, dev_id, "exynos8895touch.inf", REG_BINARY, bytes.fromhex("01ff0000"))

        inf_node = ensure_path(h, root, ["DriverDatabase", "DriverInfFiles", "exynos8895touch.inf"])
        set_val(h, inf_node, "", REG_MULTI_SZ, msz([pkg_id]))
        set_val(h, inf_node, "Active", REG_SZ, sz(pkg_id))
        set_val(h, inf_node, "Configurations", REG_MULTI_SZ, msz([inf_sec]))

        pkg = ensure_path(h, root, ["DriverDatabase", "DriverPackages", pkg_id])
        set_val(h, pkg, "", REG_SZ, sz("exynos8895touch.inf"))
        set_val(h, pkg, "Provider", REG_SZ, sz("Exynos8895"))
        set_val(h, pkg, "SignerScore", REG_DWORD, dw(0x0D000003))
        set_val(h, pkg, "StatusFlags", REG_DWORD, dw(0x12))
        set_val(h, pkg, "Version", REG_BINARY, VERSION_BLOB_HIDCLASS)

        cfg = ensure_path(h, pkg, ["Configurations", inf_sec])
        set_val(h, cfg, "Service", REG_SZ, sz("Exynos8895Touch"))
        set_val(h, cfg, "ConfigScope", REG_DWORD, dw(7))
        set_val(h, cfg, "ConfigFlags", REG_DWORD, dw(0))
        ensure_path(h, cfg, ["Services", "Exynos8895Touch"])
        cfg_dev = ensure_path(h, cfg, ["Device"])
        set_val(h, cfg_dev, "EnhancedPowerManagementEnabled", REG_DWORD, dw(1))
        set_val(h, cfg_dev, "LegacyTouchScaling", REG_DWORD, dw(0))

        dscr = ensure_path(h, pkg, ["Descriptors", "ACPI", "EXYN8896"])
        set_val(h, dscr, "Configuration", REG_SZ, sz(inf_sec))
        set_val(h, dscr, "Manufacturer", REG_SZ, sz("Exynos8895"))
        set_val(h, dscr, "Description", REG_SZ, sz(desc))

        ensure_path(h, root, ["DriverDatabase", "DriverFiles", "Exynos8895Touch.sys"])

        if lib.hivex_commit(h, str(dst).encode("utf-8"), 0) != 0:
            raise RuntimeError("hivex_commit failed")
    finally:
        lib.hivex_close(h)

    print("Successfully injected Exynos8895Touch into", dst)


if __name__ == "__main__":
    main()
