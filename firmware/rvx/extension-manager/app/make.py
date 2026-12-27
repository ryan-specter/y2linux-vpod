#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Draw the Get More icon and write the RepriseOS app Manifest.plist.

No third-party modules are needed. Run after a change here:
    python3 app/make.py
"""

import plistlib
import struct
import zlib
from pathlib import Path

HERE = Path(__file__).parent
SIDE, STRIDE, SCALE = 55, 112, 8
PROGRAM = b"The Get More extension opens this app.\n"


def inside_triangle(x, y, a, b, c):
    def cross(p, q, r):
        return (q[0] - p[0]) * (r[1] - p[1]) - (q[1] - p[1]) * (r[0] - p[0])
    d1, d2, d3 = cross(a, b, (x, y)), cross(b, c, (x, y)), cross(c, a, (x, y))
    return not ((d1 < 0 or d2 < 0 or d3 < 0) and (d1 > 0 or d2 > 0 or d3 > 0))


def shade(x, y):
    """The colour at x, y in 55-pixel coordinates: a white down arrow on a
    blue disc over the grey iPod tile gradient."""
    tile = tuple(round(a + (b - a) * (y / (SIDE - 1))) for a, b in ((233, 206), (236, 212), (241, 223)))
    dx, dy = x - 27.5, y - 27.5
    if dx * dx + dy * dy <= 21.5 ** 2:
        if dx * dx + dy * dy <= 17.0 ** 2:
            if dx * dx + dy * dy > 15.0 ** 2:
                return (255, 255, 255)
            if abs(dx) <= 2.3 and -8.5 <= dy <= 0.5:
                return (255, 255, 255)
            if -0.5 <= dy <= 8.5 and inside_triangle(
                    x, y, (19.5, 27.0), (35.5, 27.0), (27.5, 36.0)):
                return (255, 255, 255)
        return (0, 122, 204)
    return tile


def raster():
    pixels = []
    for py in range(SIDE):
        row = []
        for px in range(SIDE):
            total = [0.0, 0.0, 0.0]
            for sy in range(SCALE):
                for sx in range(SCALE):
                    r, g, b = shade(px + (sx + 0.5) / SCALE, py + (sy + 0.5) / SCALE)
                    total[0] += r
                    total[1] += g
                    total[2] += b
            row.append(tuple(round(c / (SCALE * SCALE)) for c in total))
        pixels.append(row)
    return pixels


def rgb565(pixels):
    out = bytearray(struct.pack("<III4s", SIDE, SIDE, STRIDE, b"565L"))
    for row in pixels:
        for r, g, b in row:
            out += struct.pack("<H", (r >> 3) << 11 | (g >> 2) << 5 | b >> 3)
        out += b"\0\0"
    return bytes(out)


def png(pixels):
    def chunk(tag, body):
        return struct.pack(">I", len(body)) + tag + body + struct.pack(">I", zlib.crc32(tag + body))
    raw = b"".join(b"\0" + bytes(c for rgb in row for c in rgb) for row in pixels)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", SIDE, SIDE, 8, 2, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


def manifest(files):
    platform = {"PlatformVersion": 1, "BuildID": 1, "ExecutablePath": "get-more.eapp",
                "LaunchingArtwork": "icon.raw.lcd5"}
    return plistlib.dumps({
        "Name": "Get More...", "BuildIdentifier": "get-more", "GUID": "get-more",
        "Version": "1.0", "Author": "Ryan Specter", "License": "GPL-3.0-only",
        "Repository": "https://github.com/ryan-specter/y2linux-vpod", "HeapSize": 1024,
        "UserDataPath": "get-more",
        "Files": [{"Path": name, "Size": len(data), "DRM": False, "Verify": False}
                  for name, data in files.items()],
        "Platforms": [{"PlatformID": 2, **platform}, {"PlatformID": 3, **platform}],
    }, sort_keys=False)


if __name__ == "__main__":
    pixels = raster()
    (HERE / "icon.png").write_bytes(png(pixels))
    files = {"icon.raw.lcd5": rgb565(pixels), "get-more.eapp": PROGRAM}
    files["Manifest.plist"] = manifest(files)
    for name, data in files.items():
        (HERE / name).write_bytes(data)
        print(name, len(data), "bytes")
