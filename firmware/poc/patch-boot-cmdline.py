#!/usr/bin/env python3
"""Change one kernel command-line token in a Y2 BOOTIMG, in place.

Input: a BOOTIMG.img (Android boot image, header v0, page size from the
header) whose kernel carries an appended flattened device tree; the token to
replace and its replacement.
Output: a new image file. The original is never modified.

Why this exists: the Y2 kernel takes its command line from the
``/chosen/bootargs`` string of the device tree appended to the kernel, not
from the boot header's cmdline field (which is empty). The default command
line contains ``user_debug=31``, which makes the ARM kernel print a register
dump for every user-space undefined instruction and page fault, even ones the
process handles. The guest runtime takes thousands of such traps per second
by design, so each trap costs ~150 us of kernel logging. ``user_debug=0``
turns that off and changes nothing else.

How: the replacement must have exactly the same length as the token, so no
device-tree size, offset or string-block length changes; pad with trailing
spaces (the kernel ignores extra whitespace). The token must occur exactly
once, inside the appended device tree. The header ``id`` (SHA-1 over kernel,
ramdisk and second stage with their sizes) is recomputed so the image stays
self-consistent.

Usage: patch-boot-cmdline.py IN.img OUT.img user_debug=31 "user_debug=0 "
"""
import hashlib
import struct
import sys

HEADER_MAGIC = b"ANDROID!"
FDT_MAGIC = b"\xd0\x0d\xfe\xed"
ID_OFFSET = 0x240            # header v0: 32-byte id field
ID_SHA1_LEN = 20


def pages(size, page):
    """Return size rounded up to a whole number of pages."""
    return (size + page - 1) // page * page


def parse_header(img):
    """Return (kernel_size, ramdisk_size, second_size, page_size) of a v0 header."""
    if img[:8] != HEADER_MAGIC:
        raise SystemExit("not an Android boot image")
    ks, _, rs, _, ss, _, _, ps = struct.unpack_from("<8I", img, 8)
    return ks, rs, ss, ps


def fdt_ranges(kernel):
    """Yield (start, end) of each plausible device tree inside the kernel blob."""
    i = 0
    while True:
        i = kernel.find(FDT_MAGIC, i)
        if i < 0:
            return
        total = struct.unpack_from(">I", kernel, i + 4)[0]
        if 0x40 <= total <= len(kernel) - i:
            yield i, i + total
        i += 4


def header_id(img, ks, rs, ss, ps):
    """Compute the standard boot-image id: SHA-1 of each part and its size."""
    k0 = ps
    r0 = k0 + pages(ks, ps)
    s0 = r0 + pages(rs, ps)
    h = hashlib.sha1()
    for start, size in ((k0, ks), (r0, rs), (s0, ss)):
        h.update(img[start:start + size])
        h.update(struct.pack("<I", size))
    return h.digest()


def main():
    """Validate, patch the token inside the device tree, fix the id, write OUT."""
    if len(sys.argv) != 5:
        raise SystemExit(__doc__)
    src, dst, old, new = sys.argv[1], sys.argv[2], sys.argv[3].encode(), sys.argv[4].encode()
    if len(old) != len(new):
        raise SystemExit("replacement must be the same length as the token (pad with spaces)")
    img = bytearray(open(src, "rb").read())
    ks, rs, ss, ps = parse_header(img)
    if bytes(img[ID_OFFSET:ID_OFFSET + ID_SHA1_LEN]) != header_id(img, ks, rs, ss, ps):
        raise SystemExit("input header id does not match its contents; refusing to patch")
    kernel = bytes(img[ps:ps + ks])
    hits = [i for i in range(len(kernel)) if kernel.startswith(old, i)]
    if len(hits) != 1:
        raise SystemExit(f"token found {len(hits)} times in the kernel; expected exactly 1")
    if not any(a <= hits[0] < b for a, b in fdt_ranges(kernel)):
        raise SystemExit("token is not inside an appended device tree; refusing to patch")
    at = ps + hits[0]
    img[at:at + len(old)] = new
    img[ID_OFFSET:ID_OFFSET + ID_SHA1_LEN] = header_id(img, ks, rs, ss, ps)
    open(dst, "wb").write(img)
    print(f"patched {old.decode()!r} -> {new.decode()!r} at 0x{at:x}; id updated -> {dst}")


if __name__ == "__main__":
    main()
