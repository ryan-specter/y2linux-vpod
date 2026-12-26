#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Draw the icon of YouTube Music in Extras > Apps and write its Manifest.plist.

    python3 make.py        (needs Pillow; run it after a change here)

The iPod's list takes an icon of 55 x 55 pixels as RGB565 behind a header of 16
bytes, each row of pixels 112 bytes long. It leaves out an app whose program is
not among its files, so there is one, which never runs: the extension opens its
own page instead. It also puts the three files on the drive (app.c)."""

import plistlib
import struct
from pathlib import Path

from PIL import Image, ImageDraw

HERE = Path(__file__).parent
SIDE, STRIDE = 55, 112
RED, WHITE = (214, 28, 32), (255, 255, 255)
PROGRAM = b"The YouTube Music extension opens this app.\n"


def icon():
    """A play sign in a ring on a red disc, on the grey of the iPod's own tiles."""
    n = 8  # drawn larger, then made small, for smooth edges
    s = SIDE * n
    tile = Image.new("RGB", (s, s))
    draw = ImageDraw.Draw(tile)
    for y in range(s):
        part = y / (s - 1)
        draw.line([(0, y), (s, y)], fill=tuple(round(a + (b - a) * part) for a, b in
                                                 ((233, 206), (236, 212), (241, 223))))
    middle = s / 2

    def disc(radius, fill):
        draw.ellipse([middle - radius, middle - radius, middle + radius, middle + radius], fill=fill)

    disc(21.5 * n, RED)
    disc(11.5 * n, WHITE)
    disc(9.9 * n, RED)
    r = 5.6 * n
    # A triangle's weight is a third of its height from its back: that point is the middle.
    draw.polygon([(middle - r * 0.62, middle - r), (middle - r * 0.62, middle + r),
                  (middle + r * 1.12, middle)], fill=WHITE)
    return tile.resize((SIDE, SIDE), Image.LANCZOS)


def rgb565(image):
    out = bytearray(struct.pack("<III4s", SIDE, SIDE, STRIDE, b"565L"))
    for y in range(SIDE):
        for x in range(SIDE):
            r, g, b = image.getpixel((x, y))
            out += struct.pack("<H", (r >> 3) << 11 | (g >> 2) << 5 | b >> 3)
        out += b"\0\0"
    return bytes(out)


def manifest(files):
    """What the iPod reads of an app: its name, its icon and its program."""
    platform = {"PlatformVersion": 1, "BuildID": 1, "ExecutablePath": "youtube-music.eapp",
                "LaunchingArtwork": "icon.raw.lcd5"}
    return plistlib.dumps({
        "Name": "YouTube Music", "BuildIdentifier": "youtube-music", "GUID": "youtube-music",
        "Version": "1.0", "Author": "vPod contributors", "License": "GPL-3.0-only",
        "Repository": "https://github.com/ryan-specter/y2linux-vpod", "HeapSize": 1024,
        "UserDataPath": "youtube-music",
        "Files": [{"Path": name, "Size": len(data), "DRM": False, "Verify": False}
                  for name, data in files.items()],
        "Platforms": [{"PlatformID": 2, **platform}, {"PlatformID": 3, **platform}],
    }, sort_keys=False)


if __name__ == "__main__":
    picture = icon()
    picture.save(HERE / "icon.png")
    files = {"icon.raw.lcd5": rgb565(picture), "youtube-music.eapp": PROGRAM}
    files["Manifest.plist"] = manifest(files)
    for name, data in files.items():
        (HERE / name).write_bytes(data)
        print(name, len(data), "bytes")
