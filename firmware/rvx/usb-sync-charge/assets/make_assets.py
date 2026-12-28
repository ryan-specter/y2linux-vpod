#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Rebuild the USB disk-screen assets from the stock OSOS 2.0.5 firmware.

The RepriseOS guest draws the iPod's own disk-mode pages (Connected,
Synchronizing, OK to Disconnect) on a canvas. The pictures are the stock
bitmaps, copied byte for byte from firmware/guest/classic-2.0.5/osos.bin as
BMaps, so the guest draws the firmware's own artwork:

  disk-disc.bin              DiskModeImage_SyncIcon          112x112 indexed16
  disk-connected.bin         DiskModeImage_ConnectedIcon     113x113 indexed8
  disk-disconnect.bin        DiskModeImage_DisconnectIcon    112x112 indexed8
  disk-arrows.bin            9 turning-arrow frames (76x76 mask4), joined:
                             SyncArrow1, 5, ..., 33 (3600 bytes each + header)
  disk-bar-empty-left.bin    DiskModeImage_Progress_Empty_LeftCap    8x12 indexed8
  disk-bar-empty-fill.bin    DiskModeImage_Progress_Empty_Fill       1x12 indexed8
  disk-bar-empty-right.bin   DiskModeImage_Progress_Empty_RightCap   8x12 bgra8888
  disk-bar-empty-*-dark.bin  the same three with black changed to #6e6e6e, as
                             the Classic dark theme recolours them
  disk-bar-full-left.bin     DiskModeImage_Progress_Full_LeftCap     7x12 bgra8888
  disk-bar-full-fill.bin     DiskModeImage_Progress_Full_Fill        1x12 bgra8888
  disk-bar-full-right.bin    DiskModeImage_Progress_Full_RightCap    7x12 bgra8888

Run from the repository root:

    PYTHONPATH=repriseOS-extensions/themes /opt/homebrew/bin/python3.12 \\
        firmware/rvx/usb-sync-charge/assets/make_assets.py
"""
from __future__ import annotations

import struct
import sys
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]
sys.path.insert(0, str(ROOT / "repriseOS-extensions/themes"))
from rvt import catalog  # noqa: E402

OSOS = ROOT / "firmware/guest/classic-2.0.5/osos.bin"

ARROWS = [1, 5, 9, 13, 17, 21, 25, 29, 33]

INDEXED16 = 0x65
INDEXED8 = 0x64
BGRA8888 = 0x1888


def raw(cat, fw: bytes, name: str) -> bytes:
    """The stock BMap bytes of firmware bitmap `name`, checksum checked."""
    for a in cat.assets:
        if a["name"] == name:
            data = fw[a["offset"] : a["offset"] + a["bytes"]]
            if len(data) != a["bytes"] or zlib.crc32(data) != a["crc32"]:
                raise ValueError(f"{name}: firmware bitmap checksum mismatch")
            fmt, _, stride, depth = struct.unpack_from("<4H", data, 0)
            height, width = struct.unpack_from("<II", data, 16)
            payload = struct.unpack_from("<I", data, 24)[0]
            if fmt == 0 and payload == 0:
                raise ValueError(f"{name}: no BMap header")
            if height != a["height"] or width != a["width"] or fmt != a["format"]:
                raise ValueError(f"{name}: catalog and BMap header disagree")
            if stride != a["stride"] or depth != a["depth"]:
                raise ValueError(f"{name}: catalog and BMap stride disagree")
            return data
    raise KeyError(name)


def recolor_dark_bmap(data: bytearray) -> bytearray:
    """Black (#000000) with its alpha changed to #6e6e6e, as Classic dark does."""
    out = bytearray(data)
    fmt, _, stride, depth = struct.unpack_from("<4H", out, 0)
    height, width = struct.unpack_from("<II", out, 16)
    if fmt == INDEXED8:
        colors = struct.unpack_from("<I", out, 28)[0]
        if colors > 256:
            raise ValueError("indexed8 bitmap has too many colours")
        for i in range(colors):
            at = 32 + i * 4
            b, g, r, a = out[at : at + 4]
            if b == 0 and g == 0 and r == 0:
                out[at : at + 4] = bytes((0x6E, 0x6E, 0x6E, a))
        return out
    if fmt == BGRA8888:
        at = 28
        for _ in range(width * height):
            b, g, r, a = out[at : at + 4]
            if b == 0 and g == 0 and r == 0:
                out[at : at + 4] = bytes((0x6E, 0x6E, 0x6E, a))
            at += 4
        return out
    raise ValueError(f"unexpected bar bitmap format {fmt:#x}")


def main() -> int:
    cat = catalog.load()
    fw = OSOS.read_bytes()
    out = HERE

    def save(name: str, data: bytes) -> None:
        path = out / name
        path.write_bytes(data)
        print(f"wrote {path.relative_to(ROOT)} ({len(data)} bytes)")

    save("disk-disc.bin", raw(cat, fw, "DiskModeImage_SyncIcon"))
    save("disk-connected.bin", raw(cat, fw, "DiskModeImage_ConnectedIcon"))
    save("disk-disconnect.bin", raw(cat, fw, "DiskModeImage_DisconnectIcon"))

    frames = [raw(cat, fw, f"DiskModeImage_SyncArrow{n}") for n in ARROWS]
    widths = {len(f) for f in frames}
    if len(widths) != 1:
        raise ValueError("arrow frames differ in size")
    save("disk-arrows.bin", b"".join(frames))

    for part, cap in (("LeftCap", "left"), ("Fill", "fill"), ("RightCap", "right")):
        light = bytearray(raw(cat, fw, f"DiskModeImage_Progress_Empty_{part}"))
        save(f"disk-bar-empty-{cap}.bin", bytes(light))
        save(f"disk-bar-empty-{cap}-dark.bin", bytes(recolor_dark_bmap(light)))
    for part, cap in (("LeftCap", "left"), ("Fill", "fill"), ("RightCap", "right")):
        save(f"disk-bar-full-{cap}.bin", raw(cat, fw, f"DiskModeImage_Progress_Full_{part}"))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
