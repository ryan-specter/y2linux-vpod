#!/usr/bin/env python3
"""Make the firmware partition the guest runtime presents as disk partition 1.

Input: the ``Firmware-*`` file from an iPod IPSW (the raw firmware partition).
Output: ``firmware.bin``, the same bytes with the image directory rewritten
for the virtual disk's 512-byte sectors.

Why: retailOS locates each image (osos, rsrc, aupd) at its directory offset
+ 0x200 + the entry's own field, i.e. it assumes one 512-byte header sector
before every image. A 5.5G partition is laid out for 2048-byte sectors and
has a 0x800-byte header instead, so on a 512-byte-sector disk every image is
read 0x600 bytes too early. The visible symptom is that retailOS cannot find
its fonts in rsrc, never initialises the display and restarts in a loop.
Adding 0x600 to each offset (and removing it from each length) leaves the
image contents where they are and makes them land where retailOS looks.

A 5G partition already has the 512-byte layout and is copied unchanged.

Usage: make-firmware-bin.py Firmware-25.6.3 firmware.bin
"""
import struct
import sys

DIRECTORY_FROM = 0x1000   # the image directory follows the partition header
ENTRY = 40                # bytes per "!ATA" directory entry
HEADER_5G = 0x200         # header before an image on a 512-byte-sector disk
HEADER_55G = 0x800        # header before an image on a 2048-byte-sector disk


def le32(buf, off):
    """Read a little-endian 32-bit word at off."""
    return struct.unpack_from("<I", buf, off)[0]


def has_vectors(buf, off):
    """True if the first two words at off are ARM branches (an image's vectors)."""
    return (off + 8 <= len(buf)
            and le32(buf, off) >> 24 == 0xEA
            and le32(buf, off + 4) >> 24 == 0xEA)


def directory(buf):
    """Return the file offsets of every "!ATA" directory entry."""
    first = buf.find(b"!ATA", DIRECTORY_FROM)
    if first < 0:
        raise SystemExit("no image directory in the firmware partition")
    entries, e = [], first
    while buf[e:e + 4] == b"!ATA":
        entries.append(e)
        e += ENTRY
    return entries


def convert(buf):
    """Rewrite a 5.5G directory to the 512-byte layout in place.

    Returns True if the directory was changed and False if it was already in
    the 512-byte layout. The image name is stored byte-reversed ("soso").
    """
    entries = directory(buf)
    osos = [e for e in entries if buf[e + 4:e + 8] == b"soso"]
    if not osos:
        raise SystemExit("no retailOS (osos) image in the directory")
    off = le32(buf, osos[0] + 12)
    if has_vectors(buf, off + HEADER_5G):
        return False
    if not has_vectors(buf, off + HEADER_55G):
        raise SystemExit("the osos image does not start with ARM vectors")
    shift = HEADER_55G - HEADER_5G
    for e in entries:
        struct.pack_into("<I", buf, e + 12, le32(buf, e + 12) + shift)  # offset
        struct.pack_into("<I", buf, e + 16, le32(buf, e + 16) - shift)  # length
    return True


def main():
    """Read the partition, convert it and write the result."""
    if len(sys.argv) != 3:
        raise SystemExit(__doc__)
    buf = bytearray(open(sys.argv[1], "rb").read())
    changed = convert(buf)
    open(sys.argv[2], "wb").write(buf)
    print(("converted 5.5G layout" if changed else "already 512-byte layout")
          + " -> " + sys.argv[2])


if __name__ == "__main__":
    main()
