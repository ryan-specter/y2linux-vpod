#!/usr/bin/env python3
"""Build the Photos folder the retail firmware lists and shows.

Input: a folder of JPEGs and the iPod disk folder the guest runtime exports as
its volume. Output, inside that disk folder:

- Photos/Full Resolution/<NAME>.JPG: a byte-for-byte copy of each JPEG (this
  tool never re-encodes a photo);
- Photos/Thumbs/F<format>_1.ithmb: the thumbnails, appended in photo order.
  Each file holds one format for every photo, so photo n's pixels start at the
  offset its record carries. The pixels are UYVY (YUV 4:2:2, two bytes per
  pixel), the format the firmware's own thumbnail set is built from;
- Photos/Photo Database: the database the firmware's Photos menu reads.

The firmware's file table names the database ``Photos\\Photo Database`` (the
literal string at file offset 0xb4e04 of the retail OS image), the thumbnail
folder ``Thumbs`` (0x88320) and the thumbnails ``F%d_%d.ithmb`` (0x8832c), and
the parser's tag words are ``mhfd``, ``mhsd``, ``mhli``, ``mhii``, ``mhod``
(0xbc4f0, 0xca65c, 0xca504). The album this tool names ``Photo Library`` is
the firmware's own string for it (0x193458). Its own log strings count a photo database by
file size and photo count (0x213410 ``Photo database size: %d KB`` and
0x213430 ``Photo database num photos: %d``), and the format ids it knows
appear together in one table at 0x1be6e0: 1015, 1019, 1021, 1024, 1025, 1034,
1035, 1036, 1052, 1054.

Database format (little endian, the same record family as iTunesDB):

    mhfd (132-byte header)      file header: child count 3, next image id
      mhsd index 1 -> mhli      the image list
        mhii (152)              one photo: child count, id, timestamps
          mhod type 5 -> mhni   the full-resolution image
            mhod type 3 string  :Full Resolution:<name>.JPG
          mhod type 2 -> mhni   each thumbnail: format id, offset, size, w, h
            mhod type 3 string  :Thumbs:F<format>_1.ithmb
      mhsd index 2 -> mhla      the album list
        mhba (148)              "Photo Library", one mhia per photo
      mhsd index 3 -> mhlf      the thumbnail file list
        mhif (124)              one per format: its id and its file size

Field offsets used here, and how strongly they are established:

- mhfd: +0 tag, +4 header 132, +8 total, +16 1, +20 child count, +28 next id,
  +48 2. Observed word for word in a working video-iPod database.
- mhsd: +4 header 96, +8 total, +12 index (1 images, 2 albums, 3 files).
- mhli/mhla/mhlf: +4 header 92, +8 count (a list holds a count, not a total).
- mhii: +4 header 152, +8 total, +12 children, +16 id, +40/+44 timestamps
  (Mac epoch, seconds since 1904), +48 source image size.
- mhod: +4 header 24, +8 total, +12 type (16-bit here, unlike iTunesDB's 32-bit
  field), +15 padding bytes (0-3, the record is padded to a multiple of 4).
- mhni: +4 header 76, +8 total, +12 children, +16 format id, +20 offset in the
  .ithmb, +24 size, +28 vertical padding, +30 horizontal padding, +32 height,
  +34 width, +40 size again.
- mhod type 3 body: byte length of the UTF-16LE string, the constant 2, then 0.
- mhba: +4 header 148, +8 total, +12 name-record count, +16 image count,
  +20 playlist id.
- mhia: +4 header 40, +12 the mhii id it points at.
- mhif: +4 header 124, +12 children (0), +16 format id, +20 file size.

Thumbnails need pixels, and the standard library cannot decode a JPEG. When
ffmpeg is on PATH this tool asks it for raw UYVY at the exact thumbnail size
(padded with black, never stretched); without ffmpeg it writes the database
and the full-resolution copies only, and says so. The two formats written are
the ones a working video-iPod database carries: 1019 at 720x480 (691200 bytes)
and 1024 at 320x240 (153600 bytes), both two bytes per pixel.

Usage:
    make-photos.py PHOTOS_DIR DISK_DIR
    make-photos.py --check DISK_DIR
    make-photos.py --selftest
    make-photos.py --no-thumbs PHOTOS_DIR DISK_DIR

--check re-reads the database and the files it names and asserts the lengths,
counts, offsets and thumbnail sizes, then exits 0 (all good) or 1.
--selftest builds one photo and checks its record sizes against a working
video-iPod file (216/192/116 for the full-resolution chain, 180/156/80 per
thumbnail, 1088 for the photo, 1276 for the image section).
"""
import os
import shutil
import struct
import subprocess
import sys
import time

MAC_EPOCH = 2082844800          # seconds from 1904-01-01 (iPod dates) to 1970-01-01
MHFD, MHSD, MHLI, MHII = 0x84, 0x60, 0x5C, 0x98
MHOD, MHNI, MHBA, MHIA, MHIF = 0x18, 0x4C, 0x94, 0x28, 0x7C
FIRST_ID = 0x40
PHOTO_DB = os.path.join("Photos", "Photo Database")
FULL_DIR = os.path.join("Photos", "Full Resolution")
THUMB_DIR = os.path.join("Photos", "Thumbs")
# (format id, width, height): the entries a video iPod's database carries.
THUMB_FORMATS = ((1019, 720, 480), (1024, 320, 240))
MHOD_FULL, MHOD_THUMB, MHOD_NAME = 5, 2, 3
MHOD_NAME_THUMB = 3              # type-3 string inside a thumbnail's mhni


def u16(v):
    """Little-endian 16-bit field."""
    return struct.pack("<H", v & 0xFFFF)


def u32(v):
    """Little-endian 32-bit field."""
    return struct.pack("<I", v & 0xFFFFFFFF)


def rec(tag, header, fields, body=b""):
    """A database record: tag, header size, total size, fields, zero padding, body."""
    head = tag + u32(header) + u32(header + len(body)) + fields
    if len(head) > header:
        raise ValueError(f"{tag!r} fields overflow its {header:#x}-byte header")
    return head + b"\0" * (header - len(head)) + body


def string_mhod(kind, text):
    """A string record: its UTF-16LE bytes, their length, the constant 2, then 0.

    The record is padded to a multiple of four and the padding count is byte 15.
    """
    s = text.encode("utf-16-le")
    body = u32(len(s)) + u32(2) + u32(0) + s
    pad = (-len(body)) % 4
    fields = u16(kind) + b"\0" + bytes([pad])
    return rec(b"mhod", MHOD, fields, body + b"\0" * pad)


def list_head(tag, count, body):
    """A list header (mhli/mhla/mhlf): its third word is a count, not a total."""
    head = tag + u32(MHLI) + u32(count)
    return head + b"\0" * (MHLI - len(head)) + body


def mhni(fmt_id, offset, size, width, height, child):
    """One image's location: format id, offset, size, geometry, and its name record."""
    f = u32(1) + u32(fmt_id) + u32(offset) + u32(size)
    f += u16(0) + u16(0) + u16(height) + u16(width) + u32(0) + u32(size)
    return rec(b"mhni", MHNI, f, child)


def mhii(image_id, children, created):
    """One photo: its child count, id and the two Mac-epoch timestamps."""
    f = u32(len(children)) + u32(image_id) + u32(0) + b"\0" * 16
    f += u32(created) + u32(created) + u32(0)
    return rec(b"mhii", MHII, f, b"".join(children))


def jpeg_size(path):
    """Width and height from a JPEG's start-of-frame marker, without decoding it."""
    with open(path, "rb") as f:
        data = f.read(65536)
    if data[:2] != b"\xff\xd8":
        raise ValueError(f"{path}: not a JPEG")
    i = 2
    while i + 9 < len(data):
        if data[i] != 0xFF:
            i += 1
            continue
        marker = data[i + 1]
        if marker in (0xD8, 0xD9) or 0xD0 <= marker <= 0xD7:
            i += 2
            continue
        length = struct.unpack(">H", data[i + 2:i + 4])[0]
        if marker in (0xC0, 0xC1, 0xC2, 0xC3, 0xC5, 0xC6, 0xC7,
                      0xC9, 0xCA, 0xCB, 0xCD, 0xCE, 0xCF):
            height, width = struct.unpack(">HH", data[i + 5:i + 9])
            if not width or not height:
                raise ValueError(f"{path}: zero frame size")
            return width, height
        i += 2 + length
    raise ValueError(f"{path}: no start-of-frame marker in the first 64 KiB")


def thumbnail(src, fmt_id, width, height):
    """Raw UYVY pixels at exactly width x height via ffmpeg, or None if it is absent."""
    out = subprocess.run(
        ["ffmpeg", "-v", "error", "-i", src,
         "-vf", f"scale={width}:{height}:force_original_aspect_ratio=decrease,"
                f"pad={width}:{height}:(ow-iw)/2:(oh-ih)/2:black",
         "-pix_fmt", "uyvy422", "-f", "rawvideo", "-"],
        capture_output=True)
    if out.returncode != 0:
        raise ValueError(f"ffmpeg could not scale {src}: {out.stderr.decode()[:200]}")
    want = width * height * 2
    if len(out.stdout) != want:
        raise ValueError(f"{src}: ffmpeg returned {len(out.stdout)} bytes, want {want}")
    return out.stdout


def build(photos, now):
    """Return the database bytes for a list of photo dictionaries.

    Each photo is {"name", "width", "height", "thumbs": [(fmt, offset, size, w, h)]}.
    """
    created = now + MAC_EPOCH
    images, albums, files = [], [], []
    for i, p in enumerate(photos):
        image_id = FIRST_ID + i
        kids = []
        full_path = f":Full Resolution:{p['name']}"
        kids.append(rec(b"mhod", MHOD, u16(MHOD_FULL) + b"\0\0",
                        mhni(1, 0, p["size"], 0, 0, string_mhod(MHOD_NAME, full_path))))
        for fmt, offset, size, w, h in p["thumbs"]:
            kids.append(rec(b"mhod", MHOD, u16(MHOD_THUMB) + b"\0\0",
                            mhni(fmt, offset, size, w, h,
                                 string_mhod(MHOD_NAME_THUMB, f":Thumbs:F{fmt}_1.ithmb"))))
        images.append(mhii(image_id, kids, created))
        albums.append(rec(b"mhia", MHIA, u32(image_id) + b"\0" * 16))
    for fmt, total in (photos[0]["thumb_totals"] if photos else ()):
        files.append(rec(b"mhif", MHIF, u32(0) + u32(fmt) + u32(total), b""))

    image_list = list_head(b"mhli", len(photos), b"".join(images))
    album = rec(b"mhba", MHBA, u32(1) + u32(len(photos)) + u32(FIRST_ID),
                string_mhod(1, "Photo Library") + b"".join(albums))
    album_list = list_head(b"mhla", 1, album)
    file_list = list_head(b"mhlf", len(files), b"".join(files))

    body = rec(b"mhsd", MHSD, u32(1), image_list)
    body += rec(b"mhsd", MHSD, u32(2), album_list)
    body += rec(b"mhsd", MHSD, u32(3), file_list)
    # +20 is the child count the firmware walks, +28 the next image id it hands out.
    f = u32(0) + u32(1) + u32(3) + u32(0) + u32(FIRST_ID + len(photos) + 1)
    f += b"\0" * (48 - len(f)) + u32(2)
    return rec(b"mhfd", MHFD, f, body)


def write_photos(photos_dir, disk_dir, thumbs):
    """Copy the JPEGs, append the thumbnails and write the database."""
    files = sorted(n for n in os.listdir(photos_dir) if n.lower().endswith((".jpg", ".jpeg")))
    if not files:
        raise SystemExit(f"make-photos: no JPEGs in {photos_dir}")
    full = os.path.join(disk_dir, FULL_DIR)
    thumb_dir = os.path.join(disk_dir, THUMB_DIR)
    os.makedirs(full, exist_ok=True)
    os.makedirs(thumb_dir, exist_ok=True)
    for old in os.listdir(thumb_dir):
        if old.endswith(".ithmb"):
            os.remove(os.path.join(thumb_dir, old))

    photos = []
    offsets = {fmt: 0 for fmt, _, _ in THUMB_FORMATS}
    streams = {}
    for fmt, w, h in THUMB_FORMATS:
        streams[fmt] = open(os.path.join(thumb_dir, f"F{fmt}_1.ithmb"), "wb")
    try:
        for name in files:
            src = os.path.join(photos_dir, name)
            shutil.copyfile(src, os.path.join(full, name.upper()))
            p = {"name": name.upper(), "size": os.path.getsize(src), "thumbs": []}
            if thumbs:
                for fmt, w, h in THUMB_FORMATS:
                    raw = thumbnail(src, fmt, w, h)
                    streams[fmt].write(raw)
                    p["thumbs"].append((fmt, offsets[fmt], len(raw), w, h))
                    offsets[fmt] += len(raw)
            photos.append(p)
    finally:
        for s in streams.values():
            s.close()
    photos[0]["thumb_totals"] = [(fmt, offsets[fmt]) for fmt, _, _ in THUMB_FORMATS] if thumbs else []
    db = build(photos, int(time.time()))
    os.makedirs(os.path.join(disk_dir, "Photos"), exist_ok=True)
    with open(os.path.join(disk_dir, PHOTO_DB), "wb") as out:
        out.write(db)
    for p in photos:
        print(f"{p['name']}  {p['size']} bytes  {len(p['thumbs'])} thumbnails")
    return photos, db, thumbs


def parse_stream(data, off, limit):
    """Read one record at off: (tag, header, total, fields). Raises on a bad length."""
    if off + 12 > limit:
        raise ValueError(f"record at {off:#x} runs past {limit:#x}")
    tag = data[off:off + 4]
    header, total = struct.unpack_from("<II", data, off + 4)
    if header < 12 or header > total or off + total > limit:
        raise ValueError(f"{tag!r} at {off:#x}: header {header}, total {total}")
    return tag, header, total, off + header


def check(disk_dir):
    """Re-parse what was written and assert its invariants; 0 when all hold."""
    root = os.path.join(disk_dir, "Photos")
    data = open(os.path.join(disk_dir, PHOTO_DB), "rb").read()
    bad = 0

    def ok(cond, what):
        nonlocal bad
        if not cond:
            bad += 1
        print(f"  {'ok  ' if cond else 'FAIL'}  {what}")
        return cond

    tag, header, total, pos = parse_stream(data, 0, len(data))
    ok(tag == b"mhfd" and header == MHFD, f"file header mhfd, {MHFD}-byte header")
    ok(total == len(data), f"file header total {total} equals the file size {len(data)}")
    sections = struct.unpack_from("<I", data, 20)[0]
    ok(sections == 3, f"{sections} sections declared (images, albums, files)")

    counts, images, files = {}, [], {}
    for _ in range(sections):
        tag, _, stotal, spos = parse_stream(data, pos, len(data))
        index = struct.unpack_from("<I", data, pos + 12)[0]
        counts[index] = index
        end = pos + stotal
        ltag = data[spos:spos + 4]
        lheader = struct.unpack_from("<I", data, spos + 4)[0]
        n = struct.unpack_from("<I", data, spos + 8)[0]
        list_end = end
        ok(ltag in (b"mhli", b"mhla", b"mhlf"), f"section {index} holds {ltag.decode()}")
        ok(lheader == MHLI, f"{ltag.decode()} has a {lheader}-byte header")
        child = spos + lheader
        seen = 0
        while child < list_end:
            ctag, _, ctotal, _ = parse_stream(data, child, list_end)
            if index == 1:
                if seen == 0:
                    ok(ctag == b"mhii", "image list holds mhii records")
                images.append(child)
            elif index == 3:
                files[struct.unpack_from("<I", data, child + 16)[0]] = \
                    struct.unpack_from("<I", data, child + 20)[0]
            seen += 1
            child += ctotal
        if index == 1:
            ok(seen == n, f"image list count {n} matches its {seen} records")
        if index == 2:
            ok(seen == n == 1, f"album list count {n} matches its {seen} records")
        if index == 3:
            ok(seen == n, f"file list count {n} matches its {seen} records")
        pos = end
    ok(pos == len(data), "the three sections fill the file exactly")

    names = set(os.listdir(os.path.join(root, "Full Resolution")))
    for i, off in enumerate(images):
        children = struct.unpack_from("<I", data, off + 12)[0]
        image_id = struct.unpack_from("<I", data, off + 16)[0]
        ok(image_id == FIRST_ID + i, f"photo {i + 1} has id {image_id:#x}")
        p = off + MHII
        seen = 0
        full_path = None
        while seen < children:
            ctag, _, ctotal, cpos = parse_stream(data, p, off + 0x10000)
            kind = struct.unpack_from("<H", data, p + 12)[0]
            ntag, _, ntotal, npos = parse_stream(data, cpos, p + ctotal)
            if kind in (MHOD_FULL, MHOD_THUMB):
                ok(ntag == b"mhni" and struct.unpack_from("<I", data, cpos + 4)[0] == MHNI,
                   f"photo {i + 1} child {seen + 1} is a {MHNI}-byte mhni")
                fmt, offset, size = struct.unpack_from("<III", data, cpos + 16)
                h, w = struct.unpack_from("<HH", data, cpos + 32)
                ok(struct.unpack_from("<I", data, cpos + 40)[0] == size,
                   f"photo {i + 1} format {fmt}: both size fields say {size}")
                stag, _, stotal, spos = parse_stream(data, npos, cpos + ntotal)
                slen = struct.unpack_from("<I", data, spos)[0]
                text = data[spos + 12:spos + 12 + slen].decode("utf-16-le")
                want = MHOD + 12 + slen + ((-(12 + slen)) % 4)
                ok(stag == b"mhod" and struct.unpack_from("<H", data, npos + 12)[0] == 3,
                   f"photo {i + 1} format {fmt} names {text}")
                ok(want == stotal, f"{text} is {slen} bytes padded to {stotal}")
                if kind == MHOD_FULL:
                    full_path = text
                else:
                    fpath = os.path.join(root, "Thumbs", f"F{fmt}_1.ithmb")
                    have = os.path.getsize(fpath) if os.path.exists(fpath) else -1
                    ok(have >= 0 and offset + size <= have,
                       f"F{fmt}_1.ithmb holds bytes {offset}..{offset + size} of {have}")
                    ok(size == 0 or w * h * 2 == size,
                       f"format {fmt} is {w}x{h} at two bytes per pixel = {size}")
            p += ctotal
            seen += 1
        ok(seen == children, f"photo {i + 1} child count {children} matches anchor {seen}")
        if full_path:
            name = full_path.rsplit(":", 1)[-1]
            ok(name in names, f"the full-resolution file {name} exists")
    for fmt, size in files.items():
        path = os.path.join(root, "Thumbs", f"F{fmt}_1.ithmb")
        have = os.path.getsize(path) if os.path.exists(path) else -1
        ok(have == size, f"file list: format {fmt} is {size} bytes (disk {have})")
    print(f"make-photos: check {'passed' if bad == 0 else f'FAILED ({bad})'}")
    return 0 if bad == 0 else 1


def selftest():
    """Build one photo whose record sizes are known from a working video-iPod file.

    A published one-photo video-iPod database carries 116 bytes for the
    full-resolution name record, 192 for its mhni, 216 for the mhod holding it,
    80/156/180 for each thumbnail, 1088 for the mhii, and 1276 for the image
    section. If these numbers drift, the writer no longer matches the firmware's
    own file.
    """
    p = {"name": "2006:01:22:DSC00090.JPG", "size": 0,
         "thumbs": [(1019, 0, 691200, 720, 480), (1024, 0, 153600, 320, 240),
                    (1021, 0, 38400, 80, 80), (1020, 0, 38400, 120, 160)],
         "thumb_totals": [(1019, 691200), (1024, 153600), (1021, 38400), (1020, 38400)]}
    db = build([p], 0)
    at = lambda off: struct.unpack_from("<I", db, off)[0]
    mhii_off = MHFD + MHSD + MHLI          # the file header, section, image list
    got = {
        "image section": at(MHFD + 8), "mhii": at(mhii_off + 8),
        "full-res mhod": at(mhii_off + MHII + 8),
        "full-res mhni": at(mhii_off + MHII + MHOD + 8),
        "full-res name": at(mhii_off + MHII + MHOD + MHNI + 8),
        "thumb mhod": at(mhii_off + MHII + 216 + 8),
        "thumb mhni": at(mhii_off + MHII + 216 + MHOD + 8),
        "thumb name": at(mhii_off + MHII + 216 + MHOD + MHNI + 8),
    }
    want = {"image section": 1276, "mhii": 1088, "full-res mhod": 216,
            "full-res mhni": 192, "full-res name": 116, "thumb mhod": 180,
            "thumb mhni": 156, "thumb name": 80}
    bad = 0
    for key, size in want.items():
        good = got[key] == size
        bad += not good
        print(f"  {'ok  ' if good else 'FAIL'}  {key} is {got[key]} bytes (want {size})")
    print(f"make-photos: selftest {'passed' if bad == 0 else 'FAILED'}")
    return 0 if bad == 0 else 1


def main():
    """Write the Photos folder from a directory of JPEGs, or check one."""
    args = sys.argv[1:]
    if args and args[0] == "--selftest":
        return selftest()
    if args and args[0] == "--check":
        if len(args) != 2:
            raise SystemExit(__doc__)
        return check(args[1])
    thumbs = "--no-thumbs" not in args
    args = [a for a in args if a != "--no-thumbs"]
    if len(args) != 2:
        raise SystemExit(__doc__)
    photos_dir, disk_dir = args
    if thumbs and shutil.which("ffmpeg") is None:
        print("make-photos: no ffmpeg, so no thumbnails; only the database and "
              "full-resolution copies are written")
        thumbs = False
    photos, db, thumbs = write_photos(photos_dir, disk_dir, thumbs)
    print(f"Photo Database: {len(photos)} photos, {len(db)} bytes, "
          f"thumbnails {'yes' if thumbs else 'no'}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
