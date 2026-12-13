#!/usr/bin/env python3
"""Sign an iTunesDB with the digest the Classic guest actually verifies.

The guest's own SHA-1 trace names the scheme: it zeroes only the 20-byte
hash58 field (mhbd+0x58) and computes HMAC-SHA1 over the whole database with a
64-byte key, the 20-byte key followed by 44 zero bytes. libgpod's extra xor
step and its zeroing of db_id and the unknown field are not part of that
check, and a database signed that way hashes to a different value.

The key is the 20 bytes the guest loads into its HMAC (traced prefix
6723fe30...). It is derivable from the FireWire GUID, so the GUID tables
remain for reference, but --key makes the guest's own key the input.

Usage: sign-db.py DATABASE --key=<40 hex chars>
"""
import hashlib
import hmac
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
    "72F8F66486689816D4A45CCC5D65B6926C704850FDEDB9DA5E154657A78D9D84"
    "90D8AB008CBCD30AF7E45805B8B34506D02C1E8FCA3F0F02C1AFBD0301138A6B"
    "3A9111414F67DCEA97F2CFCEF0B4E67396AC7422E7AD3585E2F937E81C75DF6E"
    "47F11A711D29C5896FB7620EAA18BE1BFC563E4BC6D279209ADBC0FE78CD5AF4"
    "1FDDA8338807C731B11210592780EC5F60517FA919B54A0D2DE57A9F93C99CEF"
    "A0E03B4DAE2AF5B0C8EBBB3C83539961172B047EBA77D626E169146355210C7D"
)
FIXED = bytes.fromhex("6723FE304533F89099210 7C1D012B2A10781".replace(" ", ""))
DB_ID_OFF, DB_ID_LEN = 0x18, 8
UNK_OFF, UNK_LEN = 0x32, 20
HASH_OFF, HASH_LEN = 0x58, 20
SCHEME_OFF = 0x30


def table(v):
    return TABLE1[v], TABLE2[v]


def lcm(a, b):
    from math import gcd
    return 1 if a == 0 or b == 0 else a * b // gcd(a, b)


def generate_key(guid):
    y = bytearray()
    for i in range(4):
        cur = lcm(guid[i * 2], guid[i * 2 + 1])
        hi, lo = (cur >> 8) & 0xFF, cur & 0xFF
        y += bytes((TABLE1[hi], TABLE2[hi], TABLE1[lo], TABLE2[lo]))
    return hashlib.sha1(FIXED + bytes(y)).digest() + b"\0" * 44


def digest_for(data, key60):
    """The Classic's own acceptance digest.

    Measured on the guest: it reads the database, zeroes only the 20-byte
    hash58 field, and computes HMAC-SHA1 with a 64-byte key (the 20-byte key
    followed by 44 zero bytes). It does not run libgpod's extra xor/hash step
    and it does not zero db_id or the unknown field. A database signed with
    that plain HMAC is the one the guest reports as its own chain digest.
    """
    body = bytearray(data)
    body[HASH_OFF:HASH_OFF + HASH_LEN] = b"\0" * HASH_LEN
    return hmac.new(key60, bytes(body), hashlib.sha1).digest()


def sign(path, guid=None, key20=None):
    db = bytearray(open(path, "rb").read())
    if db[:4] != b"mhbd":
        raise SystemExit("not an iTunesDB (no mhbd)")
    key60 = (bytes.fromhex(key20) + b"\0" * 44) if key20 else generate_key(guid)
    digest = digest_for(bytes(db), key60)
    db[HASH_OFF:HASH_OFF + HASH_LEN] = digest
    open(path, "wb").write(db)
    print(f"hash58 {digest.hex()} written")


if __name__ == "__main__":
    if len(sys.argv) < 2:
        raise SystemExit(__doc__)
    key = None

    for arg in sys.argv[2:]:
        if arg.startswith("--key="):
            key = arg[6:]
    if key is None:
        raise SystemExit("pass --key=<40 hex chars> (the guest's traced key)")
    if len(key) != 40:
        raise SystemExit("key must be 20 bytes (40 hex chars)")
    sign(sys.argv[1], key20=key)
