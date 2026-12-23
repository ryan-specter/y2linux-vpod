#!/usr/bin/env python3
"""Build the iPod disk folder's music library from a folder of media files.

Input: a folder of media (mp3, m4a/aac, m4b, wav, aif/aiff audio; m4v/mp4/mov
H.264 video) and the iPod disk folder the guest runtime exports as its FAT32
volume. Output, inside that disk folder:

- iPod_Control/Music/F00/PODnnnn.<ext>: a copy of each media file under a
  short 8.3 name, the form the iPod firmware itself uses;
- iPod_Control/iTunes/iTunesDB: a database listing every track.

Existing files in Music/F00 named PODnnnn.* are replaced; nothing else in the
disk folder is touched (SysInfo stays as it is).

Database format (iTunesDB version 0x0d, little endian), as the iPod Video
firmware reads it:

    mhbd                        database header
      mhsd 1 -> mhlt            track list, one mhit per track
        mhit (0x270-byte header) + mhod strings: title(1) location(2)
                                album(3) artist(4) genre(5) type text(6)
      mhsd 2 -> mhlp            playlist list
        mhyp master playlist    one mhip per track, in track order

The media type at mhit+0xd0 decides the menu a track appears in: 1 music,
2 movie (Videos > Movies), 4 podcast, 8 audiobook.

Needs ffprobe on PATH for durations, bit rates and tags.
Usage: make-library.py MEDIA_DIR DISK_DIR [LIBRARY_NAME]
"""
import json
import os
import shutil
import struct
import subprocess
import sys
import time

MAC_EPOCH = 2082844800          # seconds from 1904-01-01 (iPod dates) to 1970-01-01
FIRST_TRACK_ID = 100
MHIT_SIZE = 0x270

MEDIA_MUSIC, MEDIA_MOVIE, MEDIA_PODCAST, MEDIA_AUDIOBOOK = 1, 2, 4, 8

# extension -> (media type, 4-byte type code, type text the iPod shows in File Info)
FORMATS = {
    "mp3": (MEDIA_MUSIC, b"MP3 ", "MPEG audio file"),
    "m4a": (MEDIA_MUSIC, b"M4A ", "AAC audio file"),
    "aac": (MEDIA_MUSIC, b"M4A ", "AAC audio file"),
    "m4b": (MEDIA_AUDIOBOOK, b"M4B ", "AAC audio book file"),
    "wav": (MEDIA_MUSIC, b"WAV ", "WAV audio file"),
    "aif": (MEDIA_MUSIC, b"AIFF", "AIFF audio file"),
    "aiff": (MEDIA_MUSIC, b"AIFF", "AIFF audio file"),
    "m4v": (MEDIA_MOVIE, b"M4V ", "MPEG-4 video file"),
    "mp4": (MEDIA_MOVIE, b"MP4 ", "MPEG-4 video file"),
    "mov": (MEDIA_MOVIE, b"MOV ", "QuickTime movie file"),
}


def u8(v):
    """One byte."""
    return struct.pack("<B", v & 0xFF)


def u16(v):
    """Little-endian 16-bit field."""
    return struct.pack("<H", v & 0xFFFF)


def u32(v):
    """Little-endian 32-bit field."""
    return struct.pack("<I", v & 0xFFFFFFFF)


def u64(v):
    """Little-endian 64-bit field."""
    return struct.pack("<Q", v & 0xFFFFFFFFFFFFFFFF)


def record(tag, header, fields, body):
    """A database record: tag, header size, total size, fields padded to the header, body."""
    head = tag + u32(header) + u32(header + len(body)) + fields
    if len(head) > header:
        raise ValueError(f"{tag!r} fields overflow its {header:#x}-byte header")
    return head + b"\0" * (header - len(head)) + body


def mhod_string(kind, text):
    """A UTF-16 string record of the given kind (1 title, 2 location, ...)."""
    s = text.encode("utf-16-le")
    body = u32(1) + u32(len(s)) + u32(1) + u32(0) + s
    return record(b"mhod", 0x18, u32(kind) + u32(0) + u32(0), body)


def mhod_position(pos):
    """The playlist-position record (kind 100) that follows each playlist item."""
    return record(b"mhod", 0x18, u32(100) + u32(0) + u32(0), u32(pos) + b"\0" * 16)


def probe(path):
    """Return duration (ms), bit rate (kbps), sample rate and tags of a file via ffprobe."""
    out = subprocess.run(
        ["ffprobe", "-v", "error", "-print_format", "json", "-show_format", "-show_streams", path],
        check=True, capture_output=True, text=True).stdout
    info = json.loads(out)
    fmt = info.get("format", {})
    tags = {k.lower(): v for k, v in fmt.get("tags", {}).items()}
    audio = next((s for s in info.get("streams", []) if s.get("codec_type") == "audio"), {})
    return {
        "ms": int(float(fmt.get("duration", 0)) * 1000),
        "kbps": int(fmt.get("bit_rate", 0)) // 1000,
        "rate": int(audio.get("sample_rate", 44100) or 44100),
        "title": tags.get("title") or os.path.splitext(os.path.basename(path))[0],
        "artist": tags.get("artist", ""),
        "album": tags.get("album", ""),
        "genre": tags.get("genre", ""),
        "track": int(str(tags.get("track", "0")).split("/")[0] or 0),
        "year": int(str(tags.get("date", "0"))[:4] or 0),
    }


def mhit(track_id, t, mac):
    """The track record for one track dictionary t (see build())."""
    strings = [(1, t["title"]), (2, t["location"])]
    strings += [(k, t[n]) for k, n in ((3, "album"), (4, "artist"), (5, "genre")) if t[n]]
    strings.append((6, t["type_text"]))
    body = b"".join(mhod_string(k, v) for k, v in strings)
    mp3 = t["type_code"] == b"MP3 "
    f = u32(len(strings)) + u32(track_id) + u32(1) + t["type_code"][::-1]   # type code is stored reversed
    f += u8(mp3) + u8(mp3) + u8(0) + u8(0)        # 0x1c: type flags, compilation, rating
    f += u32(mac) + u32(t["size"]) + u32(t["ms"]) + u32(t["track"]) + u32(0)
    f += u32(t["year"]) + u32(t["kbps"]) + u32(t["rate"] << 16)
    f += b"\0" * 28                               # 0x40..0x5b: volume, times, play counts
    f += u32(0) + u32(0) + u32(0) + u32(mac) + u32(0)   # 0x5c: disc, discs, user, added, bookmark
    f += u64(0x1000000000000000 + track_id)       # 0x70: database id
    f += b"\0" * 4                                # 0x78: checked, rating, BPM
    f += u16(0) + u16(0) + u32(0)                 # 0x7c: artwork count, 0x80: artwork size
    f += b"\0" * (0xA4 - 0x84)
    spoken = t["media"] in (MEDIA_PODCAST, MEDIA_AUDIOBOOK)
    f += u8(2) + u8(spoken) + u8(spoken) + u8(t["media"] == MEDIA_PODCAST)  # 0xa4..0xa7
    f += b"\0" * (0xD0 - 0xA8)
    f += u32(t["media"])                          # 0xd0: media type
    f += b"\0" * (0x12C - 0xD4) + u32(t["size"])  # 0x12c: the file's size once more
    return record(b"mhit", MHIT_SIZE, f, body)


def mhip(track_id, item_id, pos, mac):
    """One master-playlist item pointing at a track."""
    f = u32(1) + u16(0) + u16(0) + u32(item_id) + u32(track_id) + u32(mac) + u32(0)
    return record(b"mhip", 0x4C, f, mhod_position(pos))


def build(tracks, name, now):
    """Return the complete database bytes for a list of track dictionaries."""
    mac = now + MAC_EPOCH
    ids = [FIRST_TRACK_ID + i for i in range(len(tracks))]
    mhits = b"".join(mhit(i, t, mac) for i, t in zip(ids, tracks))
    items = b"".join(mhip(i, 0x1000 + n + 1, n + 1, mac) for n, i in enumerate(ids))
    pl = u32(1) + u32(len(ids)) + u32(1) + u32(mac) + u64(0x2000000000000001) + u32(0) + u16(1) + u16(0)
    master = record(b"mhyp", 0x6C, pl, mhod_string(1, name) + items)

    def lst(tag, count, body):
        """A list header (mhlt/mhlp) with its item count; it has no total-size field."""
        head = tag + u32(0x5C) + u32(count)
        return head + b"\0" * (0x5C - len(head)) + body

    body = record(b"mhsd", 0x60, u32(1), lst(b"mhlt", len(tracks), mhits))
    body += record(b"mhsd", 0x60, u32(2), lst(b"mhlp", 1, master))
    f = u32(1) + u32(0x0D) + u32(2) + u64(0x5EED5EED5EED5EED) + u16(2)
    return record(b"mhbd", 0x68, f, body)


def main():
    """Copy the media into the disk folder and write the database."""
    if len(sys.argv) not in (3, 4):
        raise SystemExit(__doc__)
    media_dir, disk_dir = sys.argv[1], sys.argv[2]
    name = sys.argv[3] if len(sys.argv) == 4 else "iPod"
    music = os.path.join(disk_dir, "iPod_Control", "Music", "F00")
    itunes = os.path.join(disk_dir, "iPod_Control", "iTunes")
    os.makedirs(music, exist_ok=True)
    os.makedirs(itunes, exist_ok=True)
    for old in os.listdir(music):
        if old.upper().startswith("POD"):
            os.remove(os.path.join(music, old))
    tracks = []
    for fn in sorted(os.listdir(media_dir)):
        ext = fn.rsplit(".", 1)[-1].lower()
        if ext not in FORMATS:
            continue
        media, code, text = FORMATS[ext]
        short = f"POD{len(tracks) + 1:04d}.{ext.upper()[:3]}"
        src = os.path.join(media_dir, fn)
        shutil.copyfile(src, os.path.join(music, short))
        t = probe(src)
        t.update(media=media, type_code=code, type_text=text, size=os.path.getsize(src),
                 location=f":iPod_Control:Music:F00:{short}")
        tracks.append(t)
        kind = {MEDIA_MOVIE: "video"}.get(media, "audio")
        print(f"{short}  {kind:5}  {t['ms'] / 1000:6.1f}s  {t['title']} - {t['artist']}")
    db = build(tracks, name, int(time.time()))
    with open(os.path.join(itunes, "iTunesDB"), "wb") as out:
        out.write(db)
    print(f"iTunesDB: {len(tracks)} tracks, {len(db)} bytes")


if __name__ == "__main__":
    main()
