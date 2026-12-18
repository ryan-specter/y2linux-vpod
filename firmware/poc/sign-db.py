#!/usr/bin/env python3
"""Sign an iTunesDB with hash58, the checksum an iPod Classic verifies.

libgpod's hash58 (itdb_hash58.c), Apple's Finder/Music writer and the Classic
guest agree byte for byte: set hashing_scheme to 1 at mhbd+0x30, zero db_id
(0x18, 8 bytes), the 20 unknown bytes at 0x32 and the 20-byte hash at 0x58,
derive a 64-byte HMAC key from the first 8 bytes of the FireWire GUID, and
compute HMAC-SHA1 over the whole file.  The 20-byte result goes at 0x58.

Measured 2026-12-17: Finder's 0x75 database (sha256 3be0dbe7...) hashes to its
stored f97973c9... with this algorithm and is accepted and played by the guest;
libgpod 0.8.3 writes the same scheme and the guest lists its tracks too.

The GUID comes from --guid, or from iPod_Control/Device/SysInfo (or
SysInfoExtended) beside the database.  --key supplies a 20-byte key directly
for tests.

Usage: sign-db.py DATABASE [--guid=<16 hex>] [--key=<40 hex>]
"""
import hashlib
import hmac
import os
import re
import struct
import sys

TABLE1 = bytes.fromhex(
    "637C777BF26B6FC53001672BFED7AB76CA82C97DFA5947F0ADD4A2AF9CA472C0"
    "B7FD9326363FF7CC34A5E5F171D8311504C723C31896059A071280E2EB27B275"
    "09832C1A1B6E5AA0523BD6B329E32F8453D100ED20FCB15B6ACBBE394A4C58CF"
    "D0EFAAFB434D338545F9027F503C9FA851A3408F929D38F5BCB6DA2110FFF3D2"
    "CD0C13EC5F974417C4A77E3D645D197360814FDC222A908846EEB814DE5E0BDB"
    "E0323A0A4906245CC2D3AC629195E479E7C8376D8DD54EA96C56F4EA657AAE08"
    "BA78252E1CA6B4C6E8DD741F4BBD8B8A703EB5664803F60E613557B986C11D9E"
    "E1F8981169D98E949B1E87E9CE5528DF8CA1890DBFE6426841992D0FB054BB16"
)
TABLE2 = bytes.fromhex(
    "52096AD53036A538BF40A39E81F3D7FB7CE339829B2FFF87348E4344C4DEE9CB"
    "547B9432A6C2233DEE4C950B42FAC34E082EA16628D924B2765BA2496D8BD125"
    "72F8F66486689816D4A45CCC5D65B6926C704850FDEDB9DA5E154657A78D9D84"
    "90D8AB008CBCD30AF7E45805B8B34506D02C1E8FCA3F0F02C1AFBD0301138A6B"
    "3A9111414F67DCEA97F2CFCEF0B4E67396AC7422E7AD3585E2F937E81C75DF6E"
    "47F11A711D29C5896FB7620EAA18BE1BFC563E4BC6D279209ADBC0FE78CD5AF4"
    "1FDDA8338807C731B11210592780EC5F60517FA919B54A0D2DE57A9F93C99CEF"
    "A0E03B4DAE2AF5B0C8EBBB3C83539961172B047EBA77D626E169146355210C7D"
)
FIXED = bytes.fromhex("6723FE304533F890992107C1D012B2A10781")
DB_ID_OFF, DB_ID_LEN = 0x18, 8
UNK_OFF, UNK_LEN = 0x32, 20
HASH_OFF, HASH_LEN = 0x58, 20
SCHEME_OFF = 0x30


def lcm(a, b):
    from math import gcd
    return 1 if a == 0 or b == 0 else a * b // gcd(a, b)


def generate_key(guid):
    """libgpod's 64-byte hash58 key: SHA-1(fixed + y), zero-padded."""
    if len(guid) < 8:
        raise ValueError("GUID must have at least 8 bytes")
    y = bytearray()
    for i in range(4):
        cur = lcm(guid[i * 2], guid[i * 2 + 1])
        hi, lo = (cur >> 8) & 0xFF, cur & 0xFF
        y += bytes((TABLE1[hi], TABLE2[hi], TABLE1[lo], TABLE2[lo]))
    return hashlib.sha1(FIXED + bytes(y)).digest() + b"\0" * 44


def digest_for(data, key60):
    """The hash58 digest: zero db_id, the 0x32 field and the hash, then HMAC-SHA1."""
    body = bytearray(data)
    body[DB_ID_OFF:DB_ID_OFF + DB_ID_LEN] = b"\0" * DB_ID_LEN
    body[UNK_OFF:UNK_OFF + UNK_LEN] = b"\0" * UNK_LEN
    body[HASH_OFF:HASH_OFF + HASH_LEN] = b"\0" * HASH_LEN
    return hmac.new(key60, bytes(body), hashlib.sha1).digest()


def guid_bytes(hex_text):
    text = hex_text.strip().lower().removeprefix("0x")
    if len(text) != 16:
        raise ValueError("GUID must be 16 hex characters")
    return bytes.fromhex(text)


def read_device_guid(db_path):
    """Find the FireWire GUID in the Device files beside an iPod_Control tree."""
    dev = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(db_path))),
                       "Device")
    try:
        text = open(os.path.join(dev, "SysInfo"), encoding="utf-8", errors="replace").read()
        m = re.search(r"(?im)^\s*FirewireGuid\s*:\s*(0x[0-9a-f]+|[0-9a-f]{16})\s*$", text)
        if m:
            return guid_bytes(m.group(1))
    except OSError:
        pass
    try:
        text = open(os.path.join(dev, "SysInfoExtended"), encoding="utf-8", errors="replace").read()
        m = re.search(r"<key>\s*FireWireGUID\s*</key>\s*<string>\s*([0-9a-fA-F]{16})\s*</string>", text)
        if m:
            return bytes.fromhex(m.group(1))
    except OSError:
        pass
    return None


def sign(path, guid=None, key20=None):
    db = bytearray(open(path, "rb").read())
    if len(db) < 0x6C or db[:4] != b"mhbd":
        raise SystemExit("not an iTunesDB (no mhbd header)")
    if key20 is not None:
        key60 = key20 + b"\0" * 44
    else:
        if guid is None:
            guid = read_device_guid(path)
            if guid is None:
                raise SystemExit("pass --guid=<16 hex> or --key=<40 hex>")
        key60 = generate_key(guid)
    db[SCHEME_OFF:SCHEME_OFF + 2] = struct.pack("<H", 1)
    digest = digest_for(bytes(db), key60)
    db[HASH_OFF:HASH_OFF + HASH_LEN] = digest
    open(path, "wb").write(db)
    print(f"hash58 {digest.hex()} written")


if __name__ == "__main__":
    if len(sys.argv) < 2:
        raise SystemExit(__doc__)
    guid_hex = None
    key_hex = None
    for arg in sys.argv[2:]:
        if arg.startswith("--guid="):
            guid_hex = arg[7:]
        elif arg.startswith("--key="):
            key_hex = arg[6:]
    if guid_hex is not None and key_hex is not None:
        raise SystemExit("pass only one of --guid and --key")
    if key_hex is not None and len(key_hex) != 40:
        raise SystemExit("key must be 20 bytes (40 hex chars)")
    try:
        guid = guid_bytes(guid_hex) if guid_hex is not None else None
        key20 = bytes.fromhex(key_hex) if key_hex is not None else None
    except ValueError as exc:
        raise SystemExit(str(exc))
    sign(sys.argv[1], guid=guid, key20=key20)
