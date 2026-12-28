#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Host preview of the usb-sync-charge disk-mode canvas.

This is NOT a device capture. It composes the extension's assets with the
coordinates used in firmware/rvx/usb-sync-charge/main.c on the stock OSOS
background and title bar, so the positions can be compared with the stock
frames in docs/evidence/2026-12-15-sync-charged/.

    python3 docs/evidence/2026-12-27-usb-guest-ui/render_preview.py

It runs on the macOS system Python 3.9 with Pillow. Text uses the system
Helvetica (Regular 12.8 px, Bold 17.5 px), which is close to, not identical
to, the firmware's own Helvetica that the extension draws through the core
(RV_FONT_TEXT, RV_FONT_LARGE). The title bar is drawn by the core on the
device; the preview paints the stock bar behind it so the page looks whole.
"""
from __future__ import annotations

import json
import struct
import sys
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parents[3]
HERE = Path(__file__).resolve().parent
CATALOG = ROOT / "repriseOS-extensions/themes/rvt/data/osos-2.0.5.json"
ASSETS = ROOT / "firmware/rvx/usb-sync-charge/assets"
OSOS = ROOT / "firmware/guest/classic-2.0.5/osos.bin"
DARK_BG = ROOT / "repriseOS-extensions/themes/themes/classic/dark/apple/Background_LightBlue_Image.png"
DARK_STATUS = ROOT / "repriseos-main/themes/dark/status-bar-background.png"

# The geometry in firmware/rvx/usb-sync-charge/main.c, canvas coordinates under
# the 20 px title bar.
TITLE_H = 20
DISC = (104, 24)
ICON = (104, 24)
ARROW = (122, 42)
HEAD_BASE = 167
DETAIL_BASE = 186
BAR = (60, 187, 200, 12)

INDEXED8, INDEXED16, BGRA8888, RGB565, MASK4, MASK8 = 100, 101, 0x1888, 0x565, 4, 8


def unpack_565(word: int):
    return (word >> 11) << 3, (word >> 5 & 63) << 2, (word & 31) << 3


def decode(info: dict, payload: bytes) -> bytes:
    """RGBA pixels of a catalog BMap from its record payload."""
    fmt, stride = info["format"], info["stride"]
    width, height = info["width"], info["height"]
    start = info["pixels_offset"] - info["data_offset"]
    palette = []
    for i in range(info["palette_colors"]):
        blue, green, red, alpha = payload[i * 4 : i * 4 + 4]
        palette.append(bytes((red, green, blue, alpha)))
    out = bytearray()
    for y in range(height):
        row = start + y * stride
        for x in range(width):
            if fmt == INDEXED8:
                out += palette[payload[row + x]]
            elif fmt == INDEXED16:
                out += palette[struct.unpack_from("<H", payload, row + 2 * x)[0]]
            elif fmt == BGRA8888:
                blue, green, red, alpha = payload[row + 4 * x : row + 4 * x + 4]
                out += bytes((red, green, blue, alpha))
            elif fmt == RGB565:
                out += bytes((*unpack_565(struct.unpack_from("<H", payload, row + 2 * x)[0]), 255))
            elif fmt == MASK8:
                out += bytes((payload[row + x],) * 3) + b"\xff"
            else:
                nibble = payload[row + x // 2] >> (4 if x % 2 == 0 else 0) & 15
                out += bytes((nibble * 17,) * 3) + b"\xff"
    return bytes(out)


def bmap(path: Path) -> Image.Image:
    data = path.read_bytes()
    fmt, _, stride, depth = struct.unpack_from("<4H", data, 0)
    height, width = struct.unpack_from("<II", data, 16)
    # A raw BMap asset: 28-byte header; paletted formats put the palette count
    # and palette right after it. (disk-arrows.bin joins nine frames, so the
    # header's payload length is not the file length.)
    start = 28
    colors = struct.unpack_from("<I", data, start)[0] if fmt in (INDEXED8, INDEXED16) else 0
    info = {
        "format": fmt,
        "stride": stride,
        "width": width,
        "height": height,
        "data_offset": start + (4 if colors else 0),
        "pixels_offset": start + (4 + colors * 4 if colors else 0),
        "palette_colors": colors,
    }
    payload = data[info["data_offset"] :]
    if fmt == MASK4:  # black with the 4-bit coverage as alpha
        out = bytearray()
        for y in range(height):
            row = info["pixels_offset"] - info["data_offset"] + y * stride
            for x in range(width):
                nibble = payload[row + x // 2] >> (4 if x % 2 == 0 else 0) & 15
                out += bytes((0, 0, 0, nibble * 17))
        return Image.frombytes("RGBA", (width, height), bytes(out))
    return Image.frombytes("RGBA", (width, height), decode(info, payload))


def fw_bitmap(bitmaps: list[dict], fw: bytes, name: str) -> Image.Image:
    for a in bitmaps:
        if a["name"] == name:
            data = fw[a["offset"] : a["offset"] + a["bytes"]]
            payload = data[a["data_offset"] :]
            return Image.frombytes("RGBA", (a["width"], a["height"]), decode(a, payload))
    raise KeyError(name)


def load_fonts():
    face = "/System/Library/Fonts/Helvetica.ttc"
    regular = ImageFont.truetype(face, 12.8, index=0, layout_engine=ImageFont.Layout.BASIC)
    bold = ImageFont.truetype(face, 17.5, index=1, layout_engine=ImageFont.Layout.BASIC)
    title = ImageFont.truetype(face, 12.8, index=1, layout_engine=ImageFont.Layout.BASIC)
    return regular, bold, title, "system Helvetica Regular 12.8 px / Bold 17.5 px"


def centred(draw: ImageDraw.ImageDraw, text: str, cx: int, baseline: int, font, fill):
    width = draw.textlength(text, font=font)
    draw.text((cx - width / 2, baseline), text, font=font, fill=fill, anchor="ls")


def screen(bitmaps: list[dict], fw: bytes, fonts, name: str, dark: bool, battery: int) -> Image.Image:
    regular, bold, title, _ = fonts
    if dark:
        frame = Image.open(DARK_BG).convert("RGBA")
        status = Image.open(DARK_STATUS).convert("RGBA")
    else:
        frame = fw_bitmap(bitmaps, fw, "Background_LightBlue_Image").copy()
        status = fw_bitmap(bitmaps, fw, "StatusBarBlack_Background_Image")
    frame.alpha_composite(status, (0, 0))
    draw = ImageDraw.Draw(frame)
    centred(draw, "iPod", 160, 15, title, (216, 216, 216, 255))
    if not dark:
        gauge = fw_bitmap(bitmaps, fw, "StatusBarBlack_Battery_Image_18")
        frame.alpha_composite(gauge, (320 - 31, 4))  # 26x13 gauge at the right
    oy = TITLE_H
    frame.alpha_composite(bmap(ASSETS / "disk-disc.bin"), (DISC[0], DISC[1] + oy))
    if name == "connected":
        frame.alpha_composite(bmap(ASSETS / "disk-connected.bin"), (ICON[0], ICON[1] + oy))
        centred(draw, "Connected", 160, HEAD_BASE + oy, bold, (255, 255, 255, 255))
        centred(draw, "Eject before disconnecting.", 160, DETAIL_BASE + oy, regular, (240, 240, 240, 255))
    elif name == "synchronizing":
        frame.alpha_composite(bmap(ASSETS / "disk-arrows.bin"), (ARROW[0], ARROW[1] + oy))
        centred(draw, "Synchronizing", 160, HEAD_BASE + oy, bold, (255, 255, 255, 255))
        centred(draw, "Do not disconnect.", 160, DETAIL_BASE + oy, regular, (240, 240, 240, 255))
    else:
        frame.alpha_composite(bmap(ASSETS / "disk-disconnect.bin"), (ICON[0], ICON[1] + oy))
        centred(draw, "OK to Disconnect", 160, HEAD_BASE + oy, bold, (255, 255, 255, 255))
        suffix = "-dark" if dark else ""
        for cap in ("left", "fill", "right"):
            piece = bmap(ASSETS / ("disk-bar-empty-%s%s.bin" % (cap, suffix)))
            if cap == "left":
                frame.alpha_composite(piece, (BAR[0], BAR[1] + oy))
            elif cap == "fill":
                for x in range(BAR[0] + 8, BAR[0] + BAR[2] - 8):
                    frame.alpha_composite(piece, (x, BAR[1] + oy))
            else:
                frame.alpha_composite(piece, (BAR[0] + BAR[2] - 8, BAR[1] + oy))
        if battery > 0:
            w = max(BAR[2] * battery * 41 >> 12, 14)
            for cap in ("left", "fill", "right"):
                piece = bmap(ASSETS / ("disk-bar-full-%s.bin" % cap))
                if cap == "left":
                    frame.alpha_composite(piece, (BAR[0], BAR[1] + oy))
                elif cap == "fill":
                    for x in range(BAR[0] + 7, BAR[0] + w - 7):
                        frame.alpha_composite(piece, (x, BAR[1] + oy))
                else:
                    frame.alpha_composite(piece, (BAR[0] + w - 7, BAR[1] + oy))
    return frame.convert("RGB")


def main() -> int:
    bitmaps = json.loads(CATALOG.read_text())["bitmaps"]
    fw = OSOS.read_bytes()
    fonts = load_fonts()
    print("text: " + fonts[3])
    jobs = [
        ("connected", False, -1),
        ("synchronizing", False, -1),
        ("ejecting", False, 31),
        ("connected-dark", True, -1),
        ("synchronizing-dark", True, -1),
        ("ejecting-dark", True, 31),
    ]
    for label, dark, battery in jobs:
        kind = label.split("-")[0]
        image = screen(bitmaps, fw, fonts, kind, dark, battery)
        path = HERE / ("preview-%s.png" % label)
        image.save(path)
        print("wrote " + str(path.relative_to(ROOT)))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
