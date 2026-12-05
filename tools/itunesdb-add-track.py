#!/usr/bin/env python3
"""Insert one audio track into a native-version iTunesDB.

libgpod always writes database version 0x30. A device whose database is 0x0d
must keep its own record layout, so this tool edits the original database
instead of rewriting it: it clones an existing native track record, replaces
the fixed-format string records, appends the track to the track list and the
master playlist, and updates the enclosing length/count fields. The header
version, header length and every existing track's bytes are preserved.

Usage:
  itunesdb-add-track.py DB SRC_AUDIO TITLE ARTIST [PATH]

DB is the original iTunesDB. SRC_AUDIO supplies the file size written into the
track record. PATH is the on-device path, default
":iPod_Control:Music:F00:sync-proof.mp3"; the caller still copies SRC_AUDIO to
the matching file under the mounted volume.

The tool does not write checksums (version 0x0d databases do not carry the
extended hash block), does not create artwork, and does not renumber existing
tracks. It prints the new track ID, path and track count for verification.
"""

import struct
import sys


def u32(data, offset):
    return struct.unpack_from("<I", data, offset)[0]


def put32(data, offset, value):
    struct.pack_into("<I", data, offset, value)


def mhod(kind, text):
    """Build one v0x0d string record.

    The 24-byte header is magic, header length, total length, type and eight
    reserved bytes. The payload then carries encoding, byte length, a flag and
    a zero word before the UTF-16LE string; the original records use exactly
    this layout.
    """
    raw = text.encode("utf-16-le")
    payload = struct.pack("<IIII", 1, len(raw), 1, 0) + raw
    total = 24 + len(payload)
    header = b"mhod" + struct.pack("<IIIII", 24, total, kind, 0, 0)
    return header + payload


def track_record(template, track_id, title, artist, album, genre, path,
                 size, tracklen, year, bitrate):
    """Clone a native MHIT and replace its string children and scalar fields."""
    header_len = u32(template, 4)
    count = u32(template, 12)
    record = bytearray(template[:header_len])
    children = []
    offset = header_len
    field = {1: title, 2: path, 3: album, 4: artist, 5: genre,
             6: "MPEG audio file"}
    for _ in range(count):
        kind = u32(template, offset + 12)
        total = u32(template, offset + 8)
        if kind in field:
            children.append(mhod(kind, field[kind]))
        else:
            children.append(template[offset:offset + total])
        offset += total

    put32(record, 0x10, track_id)
    put32(record, 0x24, size)
    put32(record, 0x28, tracklen)
    put32(record, 0x2c, 1)          # track number
    put32(record, 0x30, 1)          # total tracks
    put32(record, 0x34, year)
    put32(record, 0x38, bitrate)
    put32(record, 12, len(children))
    body = b"".join(children)
    put32(record, 8, len(record) + len(body))
    return bytes(record) + body


def main(argv):
    if len(argv) not in (5, 6):
        print(__doc__.strip().splitlines()[0], file=sys.stderr)
        return 2
    db_path, src, title, artist = argv[1:5]
    path = argv[5] if len(argv) == 6 else ":iPod_Control:Music:F00:sync-proof.mp3"
    data = open(db_path, "rb").read()
    if data[:4] != b"mhbd" or u32(data, 16) != 0x0D:
        print("refusing: not a version 0x0d iTunesDB", file=sys.stderr)
        return 1
    size = len(open(src, "rb").read())

    header_len = u32(data, 4)
    total = u32(data, 8)
    sections = []
    offset = header_len
    for _ in range(u32(data, 20)):
        length = u32(data, offset + 8)
        sections.append((u32(data, offset + 12), bytearray(data[offset:offset + length])))
        offset += length
    if offset != total or not sections:
        print("refusing: database child lengths do not match its total", file=sys.stderr)
        return 1

    tracks = next(s for kind, s in sections if kind == 1)
    playlists = next(s for kind, s in sections if kind == 2)
    mhlt = u32(tracks, 4)
    count = u32(tracks, mhlt + 8)
    first = mhlt + u32(tracks, mhlt + 4)

    # The first record supplies the unknown scalar fields, file type and the
    # children this database actually uses.
    template = tracks[first:first + u32(tracks, first + 8)]
    max_id = 0
    pos = first
    for _ in range(count):
        max_id = max(max_id, u32(tracks, pos + 0x10))
        pos += u32(tracks, pos + 8)
    track_id = max_id + 1
    record = track_record(template, track_id, title, artist, "Compatibility Layer",
                          "Test", path, size, 3000, 2026, 128)

    tracks.extend(record)
    put32(tracks, mhlt + 8, count + 1)
    put32(tracks, 8, u32(tracks, 8) + len(record))

    # Master playlist: clone its last mhip and point it at the new track.
    mhlp = u32(playlists, 4)
    mhyp = mhlp + u32(playlists, mhlp + 4)
    start = playlists.rfind(b"mhip")
    if start < mhyp:
        print("refusing: master playlist has no mhip entries", file=sys.stderr)
        return 1
    item = bytearray(playlists[start:start + u32(playlists, start + 8)])
    put32(item, 0x18, track_id)
    playlists.extend(item)
    put32(playlists, mhyp + 8, u32(playlists, mhyp + 8) + len(item))
    put32(playlists, mhyp + 0x10, u32(playlists, mhyp + 0x10) + 1)
    put32(playlists, 8, u32(playlists, 8) + len(item))

    header = bytearray(data[:header_len])
    out = b"".join(bytes(s) for _, s in sections)
    put32(header, 8, len(header) + len(out))
    open(db_path + ".native", "wb").write(bytes(header) + out)
    print(f"id={track_id} path={path} size={size} tracks={count + 1} "
          f"version=0x{u32(header, 16):02x} out={db_path}.native")
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
