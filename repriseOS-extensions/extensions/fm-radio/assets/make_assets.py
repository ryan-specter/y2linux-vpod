#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Rebuild the two Radio mask assets from the OSOS Settings_Radio_Image copy in
firmware/poc/iridium-osos-art.h (IR_OSOS_GLYPH index 2, 78 x 121 coverage):

  settings-radio.png    the full 78 x 121 pane icon mask (icon and reflection)
  indicator-radio.png   the icon part, cropped and fitted to 14 px high for the
                        Now Playing indicator

    python3 assets/make_assets.py
"""
import re
from pathlib import Path

from PIL import Image

HERE = Path(__file__).resolve().parent
HEADER = HERE.parents[3] / "firmware" / "poc" / "iridium-osos-art.h"
W, H = 78, 121


def glyph(index):
    text = HEADER.read_text()
    start = text.index("static const uint8_t IR_OSOS_GLYPH")
    end = text.index("#define IR_OSOS_YTM_W", start)
    chunk = text[start:end].split("=", 1)[1]
    values = [int(v) for v in re.findall(r"\d+", chunk)]
    return values[index * W * H : (index + 1) * W * H]


def main():
    data = glyph(2)  # Settings_Radio_Image, the order of enum ir_osos_icon
    icon = Image.new("L", (W, H))
    icon.putdata(data)
    icon.save(HERE / "settings-radio.png", optimize=True)
    top = icon.crop((0, 0, W, 78))
    box = top.point(lambda v: 255 if v > 8 else 0).getbbox()
    crop = top.crop(box)
    height = 14
    width = round(crop.width * height / crop.height)
    crop.resize((width, height), Image.LANCZOS).save(HERE / "indicator-radio.png", optimize=True)


if __name__ == "__main__":
    main()
