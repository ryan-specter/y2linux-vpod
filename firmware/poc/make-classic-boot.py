#!/usr/bin/env python3
"""Generate iridium-boot-art.h from the stock OSOS 2.0.5 boot bitmaps.

The two PNGs in firmware/poc/assets/classic-boot/ are extracted unchanged
from firmware/guest/classic-2.0.5/osos.bin (catalog: Background_LightBlue_Image
320x240 and Settings_About_Logo_Image 64x72). This script keeps a 20x15 RGB
sample grid of the gradient (the OSOS sky is smooth; bilinear rebuild is within
5 levels), the Apple logo as RGBA runs, and an anti-aliased Helvetica Bold
"Iridium" wordmark as RGBA runs for iridium-boot-render.h. It also emits
native 480x360 wordmark and glyph tables under #ifdef IRIDIUM_LOGO_480_ASSETS
for make-iridium-logo.py (adding 0 bytes to C targets).

Usage:
    python3 firmware/poc/make-classic-boot.py [--preview out.png] [--font TTC_OR_TTF]
"""
from __future__ import annotations

import argparse
import math
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parents[2]
ASSETS = ROOT / "firmware/poc/assets/classic-boot"
OUT = ROOT / "firmware/poc/iridium-boot-art.h"
DEFAULT_TTC = Path("/System/Library/Fonts/Helvetica.ttc")
GRID_W, GRID_H = 20, 15
LOGO_X, LOGO_Y = 128, 66
FIRST, LAST = 32, 126
UNITS = 2048


def rgba_runs(img: Image.Image) -> bytes:
    px = img.load()
    data = bytearray()
    prev = None
    count = 0
    for y in range(img.height):
        for x in range(img.width):
            c = px[x, y]
            if c == prev and count < 255:
                count += 1
            else:
                if prev is not None:
                    data += bytes((count, *prev))
                prev, count = c, 1
    if prev is not None:
        data += bytes((count, *prev))
    assert len(data) % 5 == 0
    return bytes(data)


def render_wordmark(font_path: Path, size: float) -> Image.Image:
    f = ImageFont.truetype(str(font_path), size, index=1, layout_engine=ImageFont.Layout.BASIC)
    box = f.getbbox("Iridium")
    w, h = box[2] - box[0], box[3] - box[1]
    alpha = Image.new("L", (w, h), 0)
    ImageDraw.Draw(alpha).text((-box[0], -box[1]), "Iridium", font=f, fill=255)
    rgba = Image.new("RGBA", (w, h), (255, 255, 255, 0))
    rgba.putalpha(alpha)
    return rgba


def render_ascii_table(font_path: Path, index: int, size: float, name: str) -> str:
    f = ImageFont.truetype(str(font_path), size, index=index, layout_engine=ImageFont.Layout.BASIC)
    design = ImageFont.truetype(str(font_path), UNITS, index=index, layout_engine=ImageFont.Layout.BASIC)
    ascent, descent = f.getmetrics()
    data, glyphs = [], []
    for code in range(FIRST, LAST + 1):
        ch = chr(code)
        advance = math.floor(design.getlength(ch) * size / UNITS + 0.5)
        box = f.getbbox(ch)
        w, h = max(0, box[2] - box[0]), max(0, box[3] - box[1])
        offset = len(data)
        if w and h:
            img = Image.new("L", (w, h), 0)
            ImageDraw.Draw(img).text((-box[0], -box[1]), ch, font=f, fill=255)
            data.extend(img.tobytes())
        glyphs.append(f"    {{ {offset}, {w}, {h}, {box[0]}, {box[1] - ascent}, {advance} }},")
    lines = [f"static const unsigned char {name}_data[{max(1, len(data))}] = {{"]
    for i in range(0, len(data), 24):
        lines.append("    " + ", ".join(str(b) for b in data[i : i + 24]) + ",")
    lines.append("};")
    lines.append(f"static const struct ir_logo_glyph {name}_glyphs[{LAST - FIRST + 1}] = {{")
    lines.extend(glyphs)
    lines.append("};")
    lines.append(f"/* height={ascent + descent} ascent={ascent} */")
    return "\n".join(lines)


def format_rle_rows(blob: bytes) -> str:
    return ",\n".join(
        "    " + ", ".join(f"0x{b:02x}" for b in blob[i : i + 20])
        for i in range(0, len(blob), 20)
    )


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--preview", type=Path, default=None)
    ap.add_argument("--font", type=Path, default=DEFAULT_TTC)
    args = ap.parse_args()

    if not args.font.is_file():
        raise SystemExit(f"font not found: {args.font}")

    bg = Image.open(ASSETS / "background-320x240.png").convert("RGB")
    logo = Image.open(ASSETS / "apple-logo-64x72.png").convert("RGBA")
    assert bg.size == (320, 240) and logo.size == (64, 72)

    grid = []
    for gy in range(GRID_H):
        row = []
        for gx in range(GRID_W):
            sx = min(int((gx + 0.5) * 320 / GRID_W), 319)
            sy = min(int((gy + 0.5) * 240 / GRID_H), 239)
            row.append(bg.getpixel((sx, sy)))
        grid.append(row)

    runs = rgba_runs(logo)
    wm240 = render_wordmark(args.font, 36.0)
    wm240_runs = rgba_runs(wm240)
    wm480 = render_wordmark(args.font, 54.0)
    wm480_runs = rgba_runs(wm480)
    title480_tbl = render_ascii_table(args.font, 1, 19.2, "IR_LOGO_TITLE_480")
    sub480_tbl = render_ascii_table(args.font, 0, 18.0, "IR_LOGO_SUB_480")

    grid_rows = ",\n".join(
        "    {" + ", ".join("{" + ", ".join(f"0x{c:02x}" for c in cell) + "}" for cell in row) + "}"
        for row in grid
    )

    header = f"""/* Generated by firmware/poc/make-classic-boot.py; do not edit.
 * OSOS 2.0.5 Background_LightBlue_Image and Settings_About_Logo_Image,
 * kept at 240p and upscaled by iridium-boot-render.h like a guest frame. */
#ifndef IRIDIUM_BOOT_ART_H
#define IRIDIUM_BOOT_ART_H

#define IR_BOOT_GRID_W {GRID_W}
#define IR_BOOT_GRID_H {GRID_H}
#define IR_BOOT_LOGO_X {LOGO_X}
#define IR_BOOT_LOGO_Y {LOGO_Y}
#define IR_BOOT_LOGO_W {logo.width}
#define IR_BOOT_LOGO_H {logo.height}
#define IR_BOOT_LOGO_RUNS {len(runs) // 5}
#define IR_BOOT_WORDMARK_W {wm240.width}
#define IR_BOOT_WORDMARK_H {wm240.height}
#define IR_BOOT_WORDMARK_RUNS {len(wm240_runs) // 5}

static const unsigned char ir_boot_grid[{GRID_H}][{GRID_W}][3] = {{
{grid_rows}
}};

/* Rows of (count, r, g, b, a) for the 64x72 logo. */
static const unsigned char ir_boot_logo_rle[{len(runs)}] = {{
{format_rle_rows(runs)}
}};

/* Rows of (count, r, g, b, a) for the 240p Helvetica Bold "Iridium" wordmark. */
static const unsigned char ir_boot_wordmark_rle[{len(wm240_runs)}] = {{
{format_rle_rows(wm240_runs)}
}};

#ifdef IRIDIUM_LOGO_480_ASSETS
/* Native 480x360 assets parsed by make-iridium-logo.py (0 bytes in C builds). */
#define IR_BOOT_WORDMARK_480_W {wm480.width}
#define IR_BOOT_WORDMARK_480_H {wm480.height}
static const unsigned char ir_boot_wordmark_480_rle[{len(wm480_runs)}] = {{
{format_rle_rows(wm480_runs)}
}};

struct ir_logo_glyph {{ unsigned offset, w, h; int left, top; unsigned advance; }};
{title480_tbl}

{sub480_tbl}
#endif

#endif
"""
    OUT.write_text(header)
    print(f"{OUT}: {GRID_W}x{GRID_H} grid, {len(runs) // 5} logo runs, wordmark {wm240.width}x{wm240.height} ({len(wm240_runs) // 5} runs), 480p {wm480.width}x{wm480.height}")

    if args.preview:
        # Straight 240p composite for a quick asset sanity check.
        comp = bg.copy()
        comp.paste(logo, (LOGO_X, LOGO_Y), logo)
        args.preview.parent.mkdir(parents=True, exist_ok=True)
        comp.save(args.preview)
        print(f"preview: {args.preview}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
