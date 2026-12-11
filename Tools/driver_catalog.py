"""DER helpers for Windows driver catalogs."""
import hashlib
from pathlib import Path
import secrets
import struct
import time

def _der_len(n: int) -> bytes:
    if n < 0x80:
        return bytes([n])
    enc = n.to_bytes((n.bit_length() + 7) // 8, "big")
    return bytes([0x80 | len(enc)]) + enc


def _tlv(tag: int, val: bytes) -> bytes:
    return bytes([tag]) + _der_len(len(val)) + val


def _seq(*parts: bytes) -> bytes:
    return _tlv(0x30, b"".join(parts))


def _set(*parts: bytes) -> bytes:
    return _tlv(0x31, b"".join(parts))


def _oid(dotted: str) -> bytes:
    arcs = [int(x) for x in dotted.split(".")]
    out = bytearray([40 * arcs[0] + arcs[1]])
    for arc in arcs[2:]:
        if arc == 0:
            out.append(0)
        else:
            chunks = []
            while arc:
                chunks.append(arc & 0x7F)
                arc >>= 7
            chunks.reverse()
            for i, c in enumerate(chunks):
                out.append(c | (0x80 if i + 1 < len(chunks) else 0))
    return _tlv(0x06, bytes(out))


def _octet(data: bytes) -> bytes:
    return _tlv(0x04, data)


def _int_one() -> bytes:
    return b"\x02\x01\x01"


def _null() -> bytes:
    return b"\x05\x00"


def _ctx(num: int, val: bytes, constructed: bool = True) -> bytes:
    tag = (0xA0 if constructed else 0x80) | num
    return _tlv(tag, val)


def _bmp(s: str) -> bytes:
    return _tlv(0x1E, s.encode("utf-16-be"))


def _pe_authenticode_sha1(pe_bytes: bytes) -> bytes:
    """Compute PE Authenticode SHA-1 image digest matching Windows/osslsigncode."""
    pe_off = struct.unpack_from("<I", pe_bytes, 0x3C)[0]
    opt_off = pe_off + 24
    magic = struct.unpack_from("<H", pe_bytes, opt_off)[0]
    assert magic == 0x20B, f"Unexpected PE magic {magic:#x}"
    checksum_off = opt_off + 64
    cert_dir_off = opt_off + 144  # PE32+ DataDirectory[4] (SECURITY)
    cert_va, cert_sz = struct.unpack_from("<II", pe_bytes, cert_dir_off)
    limit = cert_va if cert_va and cert_sz else len(pe_bytes)
    h = hashlib.sha1()
    h.update(pe_bytes[:checksum_off])
    h.update(pe_bytes[checksum_off + 4:cert_dir_off])
    h.update(pe_bytes[cert_dir_off + 8:limit])
    return h.digest()


def _cat_subject_id_hex(digest: bytes) -> bytes:
    # MakeCat CTL v1 uses uppercase hex UTF-16LE + NUL as SubjectIdentifier (82 bytes for SHA-1).
    return _octet(digest.hex().upper().encode("utf-16-le") + b"\x00\x00")


def _cat_memberinfo_v1() -> bytes:
    info = _seq(_bmp("{DE351A42-8E59-11D0-8C47-00C04FC295EE}"), _tlv(0x02, b"\x02\x00"))
    return _seq(_oid("1.3.6.1.4.1.311.12.2.2"), _set(info))


def _cat_entry_flat_sha1(digest: bytes) -> bytes:
    indirect = _seq(
        _seq(_oid("1.3.6.1.4.1.311.2.1.25"), _ctx(2, _ctx(0, b"", constructed=False), constructed=True)),
        _seq(_seq(_oid("1.3.14.3.2.26"), _null()), _octet(digest)),
    )
    attrs = _set(
        _seq(_oid("1.3.6.1.4.1.311.2.1.4"), _set(indirect)),
        _cat_memberinfo_v1(),
    )
    return _seq(_cat_subject_id_hex(digest), attrs)


def _cat_entry_pe_sha1(digest: bytes) -> bytes:
    pe_data = _seq(
        _tlv(0x03, b"\x00\x00"),
        _ctx(0, _ctx(2, _ctx(0, b"", constructed=False), constructed=True), constructed=True),
    )
    indirect = _seq(
        _seq(_oid("1.3.6.1.4.1.311.2.1.15"), pe_data),
        _seq(_seq(_oid("1.3.14.3.2.26"), _null()), _octet(digest)),
    )
    attrs = _set(
        _seq(_oid("1.3.6.1.4.1.311.2.1.4"), _set(indirect)),
        _cat_memberinfo_v1(),
    )
    return _seq(_cat_subject_id_hex(digest), attrs)


def build_unsigned_cat(inf_path: Path, sys_path: Path) -> bytes:
    """Build an unsigned Windows MakeCat-format SHA-1 driver catalog (.cat)."""
    inf_sha1 = hashlib.sha1(inf_path.read_bytes()).digest()
    sys_auth_sha1 = _pe_authenticode_sha1(sys_path.read_bytes())

    utc_str = time.strftime("%y%m%d%H%M%SZ", time.gmtime()).encode("ascii")
    ctl_body = _seq(
        _seq(_oid("1.3.6.1.4.1.311.12.1.1")),
        _octet(secrets.token_bytes(16)),
        _tlv(0x17, utc_str),
        _seq(_oid("1.3.6.1.4.1.311.12.1.2"), _null()),
        _seq(
            _cat_entry_flat_sha1(inf_sha1),
            _cat_entry_pe_sha1(sys_auth_sha1),
        ),
    )
    content_info = _seq(_oid("1.3.6.1.4.1.311.10.1"), _ctx(0, ctl_body, constructed=True))
    signed_data = _seq(_int_one(), _set(), content_info, _set())
    return _seq(_oid("1.2.840.113549.1.7.2"), _ctx(0, signed_data, constructed=True))
