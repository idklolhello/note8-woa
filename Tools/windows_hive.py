"""Hivex helpers for the Windows driver installer."""
import ctypes
from ctypes import c_char_p, c_int, c_size_t, c_void_p, POINTER, byref, Structure
import hashlib
from pathlib import Path

LIBHIVEX_PATH = "/opt/homebrew/lib/libhivex.dylib"
BOOT = "/dev/block/by-name/BOOT"
WIN_BY_NAME = "/dev/block/by-name/WIN"
BOOT_SIZE = 40 * 1024 * 1024


REG_SZ = 1
REG_DWORD = 4
HIVEX_OPEN_WRITE = 4

class HiveSetValue(Structure):
    _fields_ = [
        ("key", c_char_p),
        ("t", c_int),
        ("len", c_size_t),
        ("value", c_char_p),
    ]


def replay_dirty_hive(hive_path: Path, log1_path: Path, log2_path: Path) -> None:
    from contextlib import ExitStack
    from struct import unpack

    with hive_path.open("rb") as hive_file:
        magic, primary, secondary = unpack("<4sII", hive_file.read(12))
        if magic != b"regf":
            raise ValueError(f"Invalid hive header: {hive_path}")
        if primary == secondary:
            return

    from yarp import Registry

    recovered = hive_path.with_suffix(".recovered")
    with ExitStack() as files:
        hive = Registry.RegistryHive(files.enter_context(hive_path.open("rb")))
        logs = [
            files.enter_context(path.open("rb")) if path.is_file() and path.stat().st_size else None
            for path in (log1_path, log2_path)
        ]
        result = hive.recover_auto(None, *logs)
        if not result.recovered:
            raise RuntimeError(f"Unable to recover dirty hive: {hive_path}")
        hive.save_recovered_hive(str(recovered))
    recovered.replace(hive_path)


def _load_hivex():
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
    return lib


def _ensure(lib, h, root, parts):
    node = root
    for p in parts:
        child = lib.hivex_node_get_child(h, node, p.encode("utf-8"))
        if child == 0:
            child = lib.hivex_node_add_child(h, node, p.encode("utf-8"))
            if child == 0:
                raise RuntimeError(f"Failed creating {p}")
        node = child
    return node


def _set_val(lib, h, node, name, rtype, data):
    buf = ctypes.create_string_buffer(data, len(data))
    v = HiveSetValue(name.encode("utf-8"), rtype, len(data), ctypes.cast(buf, c_char_p))
    if lib.hivex_node_set_value(h, node, byref(v), 0) != 0:
        raise RuntimeError(f"Failed setting {name}")


def sha256(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()
