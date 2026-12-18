#!/usr/bin/env python3
"""Check the Classic patch set against the tracked firmware bodies.

Why: patch words are offsets into the loaded body before the guest relocates
it down by 0xAF98. One wrong ORIGINAL word makes the runner refuse the whole
set at boot, so every word and the relative branch to the USB slot flush are
checked here on the shipping bodies.
"""
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
PATCH = ROOT / "firmware/patches/classic/read10-direct-055.patch"
IMAGES = [
    ROOT / "firmware/guest/classic-2.0.5/reprise.bin",
    ROOT / "firmware/guest/classic-2.0.5/osos.bin",
    ROOT / "firmware/.cache/reprise-0.5.5.bin",
]
RELOC = 0xAF98


def fail(msg):
    raise SystemExit(f"FAIL: {msg}")


def body_of(path):
    data = path.read_bytes()
    start = 0x800 if len(data) > 0x800 and struct.unpack_from("<I", data, 0x800)[0] == 0xEA002258 else 0
    return data[start:]


def word(body, off):
    return struct.unpack_from("<I", body, off)[0]


def main():
    patches = []
    for line in PATCH.read_text().splitlines():
        line = line.split("#", 1)[0].strip()
        if not line:
            continue
        off, old, new = line.split()
        patches.append((int(off, 16), int(old, 16), int(new, 16)))
    if len(patches) != 10:
        fail(f"expected 10 words in {PATCH.name}, got {len(patches)}")

    checked = 0
    for path in IMAGES:
        if not path.exists():
            continue
        body = bytearray(body_of(path))
        for off, old, new in patches:
            if word(body, off) != old:
                fail(f"{path.name}: offset {off:x} is {word(body, off):08x}, expected {old:08x}")
            struct.pack_into("<I", body, off, new)

        if word(body, 0xF8F78) != 0xE3A00000 or word(body, 0xF96D0) != 0xE3A00000:
            fail(f"{path.name}: READ(10)/WRITE(10) cache tests are not disabled")
        if word(body, 0xFD0AC) != 0xE1A00004 or word(body, 0xFD0B4) != 0xE3A00001 or word(body, 0xFD0B8) != 0xE320F000:
            fail(f"{path.name}: SYNCHRONIZE CACHE block does not set up the flush and sync call")
        bl = word(body, 0xFD0B0)
        off24 = bl & 0xFFFFFF
        if off24 & 0x800000:
            off24 -= 0x1000000
        pc = 0x08000000 + 0xFD0B0 - RELOC + 8
        target = (pc + (off24 << 2)) & 0xFFFFFFFF
        if bl >> 24 != 0xEB or target != 0x080F1720:
            fail(f"{path.name}: sync bl targets {target:08x}, expected 080f1720")

        checked += 1
        print(f"PASS: {path.name}: {len(patches)} words apply; sync bl -> 0x{target:08x}")

    if checked < 2:
        fail("tracked Classic bodies are missing")
    return 0


if __name__ == "__main__":
    sys.exit(main())
