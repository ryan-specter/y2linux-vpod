#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Rebuild the Radio assets from the pinned OSOS 2.0.5 image copies:

  radio-pane.png        Radio_Icon_Image (146 x 110 RGBA): the Main Menu pane
                        picture for the Radio row, from IR_FM_RADIO_ICON and
                        its alpha in firmware/poc/iridium-fm-art.h
  radio-badge.png       Radio_Signal_Indicator_Dark_Image (20 x 16 RGBA):
                        the badge before the pane's frequency caption, from
                        IR_FM_SIGNAL_DARK and its alpha in iridium-fm-art.h
    python3 assets/make_assets.py
"""
import re
import struct
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
FM_ART = HERE.parents[3] / "firmware" / "poc" / "iridium-fm-art.h"
PANE_W, PANE_H = 146, 110


def array_values(text, name):
    match = re.search(
        r"static const uint(?:8|16)_t\s+" + re.escape(name) + r"\[\d+\]\s*=\s*\{(.*?)\};",
        text, re.S)
    if not match:
        raise SystemExit(f"array {name} not found")
    return [int(v, 0) for v in re.findall(r"0x[0-9a-fA-F]+|\d+", match.group(1))]


def png_rgba(path, width, height, rows):
    """Write an 8-bit RGBA PNG without depending on PIL's RGBA support."""
    raw = b"".join(b"\x00" + bytes(row) for row in rows)

    def chunk(tag, data):
        body = tag + data
        return struct.pack(">I", len(data)) + body + struct.pack(">I", zlib.crc32(body) & 0xFFFFFFFF)

    path.write_bytes(
        b"\x89PNG\r\n\x1a\n"
        + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0))
        + chunk(b"IDAT", zlib.compress(raw, 9))
        + chunk(b"IEND", b"")
    )


def radio_pane():
    text = FM_ART.read_text()
    pixels = array_values(text, "IR_FM_RADIO_ICON")
    alpha = array_values(text, "IR_FM_RADIO_ICON_A")
    assert len(pixels) == PANE_W * PANE_H, len(pixels)
    assert len(alpha) == PANE_W * PANE_H, len(alpha)
    rows = []
    for y in range(PANE_H):
        row = bytearray()
        for x in range(PANE_W):
            i = y * PANE_W + x
            v = pixels[i]
            r, g, b = (v >> 11) & 31, (v >> 5) & 63, v & 31
            row += bytes((((r << 3) | (r >> 2)), ((g << 2) | (g >> 4)), ((b << 3) | (b >> 2)), alpha[i]))
        rows.append(row)
    png_rgba(HERE / "radio-pane.png", PANE_W, PANE_H, rows)


def radio_badge():
    text = FM_ART.read_text()
    pixels = array_values(text, "IR_FM_SIGNAL_DARK")
    alpha = array_values(text, "IR_FM_SIGNAL_DARK_A")
    assert len(pixels) == 20 * 16, len(pixels)
    assert len(alpha) == 20 * 16, len(alpha)
    rows = []
    for y in range(16):
        row = bytearray()
        for x in range(20):
            i = y * 20 + x
            v = pixels[i]
            r, g, b = (v >> 11) & 31, (v >> 5) & 63, v & 31
            row += bytes((((r << 3) | (r >> 2)), ((g << 2) | (g >> 4)), ((b << 3) | (b >> 2)), alpha[i]))
        rows.append(row)
    png_rgba(HERE / "radio-badge.png", 20, 16, rows)


def main():
    radio_pane()
    radio_badge()


if __name__ == "__main__":
    main()
