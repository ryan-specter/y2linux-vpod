#!/usr/bin/env python3
"""Build a guest disk whose first 32 KiB is a real firmware directory block.

Measured 2026-12-10 on the host runner. The layer's stock disk gives the guest
no firmware directory, so its second read lands at LBA 131576 and the font
lookup dead-ends. With a directory block that the parse accepts, the same guest
reads a different address, which is what this script exists to move around.

Layout (512-byte sectors):

    0..63        the first 32 KiB of qemu/Firmware-38.9.0.5: the ]ih[ header
                 and the 40-byte directory at 0x5000 (rsrc/osos/aupd/hash)
    65600..      the real FAT16 IPODRESOURC volume, copied byte for byte from
                 that image at 0x6000, 80 MiB
    229440..     the FAT32 data volume, copied from classic-disk.img at 187048
    0            the MBR: entry 0 covers the header plus the resource volume,
                 entry 1 covers the data volume, signature 0xaa55

Note: sector 0 is the MBR, so the `]ih[` bytes at 0x100 do NOT survive. The
directory at 0x5000 does. That is deliberate: it is the smallest change that
moved the guest's second read (131576 -> 1311232).

Usage: python3 tools/make-firmware-disk.py OUT.img
"""
import struct
import sys

SEC = 512
CACHE = "firmware/.cache/classic"
RSRC_LBA = 65600
RSRC_BYTES = 0x5000000
DATA_LBA = RSRC_LBA + RSRC_BYTES // SEC
DATA_SEC = 524288
DIR = 0x5000


def main(out_path):
    fw = open(f"{CACHE}/qemu/Firmware-38.9.0.5", "rb").read()
    old = open(f"{CACHE}/classic-disk.img", "rb").read()
    out = bytearray((DATA_LBA + DATA_SEC) * SEC)

    out[0:0x8000] = fw[0:0x8000]
    for i in range(4):
        start = DIR + 40 * i
        e = bytearray(out[start:start + 40])
        kind = bytes(e[4:8])
        if kind == b"crsr":
            struct.pack_into("<I", e, 0x0C, RSRC_LBA * SEC)
            struct.pack_into("<I", e, 0x10, RSRC_BYTES)
        elif kind == b"hsah":
            struct.pack_into("<I", e, 0x0C, 0)
            struct.pack_into("<I", e, 0x10, 0x1000)
        else:
            struct.pack_into("<I", e, 0x0C, 0)
        out[start:start + 40] = e

    out[RSRC_LBA * SEC:RSRC_LBA * SEC + RSRC_BYTES] = fw[0x6000:0x6000 + RSRC_BYTES]
    out[DATA_LBA * SEC:DATA_LBA * SEC + DATA_SEC * SEC] = \
        old[187048 * SEC:187048 * SEC + DATA_SEC * SEC]

    mbr = bytearray(512)
    for idx, (typ, lba, cnt) in enumerate(((0x00, 0, 64 + RSRC_BYTES // SEC),
                                           (0x0B, DATA_LBA, DATA_SEC))):
        e = bytearray(16)
        e[0] = 0x80 if idx == 0 else 0
        e[4] = typ
        struct.pack_into("<I", e, 8, lba)
        struct.pack_into("<I", e, 12, cnt)
        mbr[446 + 16 * idx:446 + 16 * (idx + 1)] = e
    mbr[510:512] = b"\x55\xaa"
    out[0:512] = mbr

    open(out_path, "wb").write(bytes(out))
    print(f"{out_path}: {len(out) // SEC} sectors, resource volume at LBA "
          f"{RSRC_LBA}, data volume at LBA {DATA_LBA}")


if __name__ == "__main__":
    main(sys.argv[1] if len(sys.argv) > 1 else "/tmp/disk-e.img")
