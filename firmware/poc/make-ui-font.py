#!/usr/bin/env python3
"""Render the iPod's own typeface into a C header (podium-ui-font.h).

Iridium's screens draw straight to the framebuffer with no font engine, so the
face is rasterised here, at build time, into anti-aliased 8-bit coverage maps
for printable ASCII (32-126) and for the other letters that names of songs,
networks and headphones are written with (LETTERS). The faces are Helvetica and
Helvetica Bold from the resource partition of the iPod Classic 2.0.5 firmware
image, the ones the guest draws its own menus with.

The sizes were measured on 320x240 frames of the running guest (2026-12-22) by
fitting these fonts to them. The guest advances the pen by each letter's design
width at that size, rounded to a whole pixel, and so does this table.

    python3 firmware/poc/make-ui-font.py Firmware-38.9.0.5 \
        > firmware/poc/podium-ui-font.h
"""
import io
import math
import struct
import sys

from PIL import Image, ImageDraw, ImageFont

REGULAR, BOLD = "Helvetica.ttf", "HelveticaBold.ttf"
# (C name, file, glyph size in px, size the advances are taken at, where the
# guest uses it). The guest's smallest size is a touch lighter than its spacing.
SIZES = [
    ("UI_TITLE", BOLD, 12.8, 13, "title bar, and the caption under a pane's icon"),
    ("UI_ROW", BOLD, 16.3, 16.3, "list rows"),
    ("UI_VALUE", BOLD, 14.5, 14.5, "the blue value at the right of a row"),
    ("UI_HEAD", BOLD, 17.5, 17.5, "white heading or caption on the sky"),
    ("UI_KEY", BOLD, 17, 17, "the letter tray's keys and field"),
    ("UI_SMALL", REGULAR, 12.8, 13, "the small text of a dialog, and the second line of a tall row"),
]
FIRST, LAST = 32, 126
# Western, Central and Eastern European, Turkish, Romanian, Greek, Cyrillic and
# Vietnamese, and the signs of print. What the faces do not hold is left out
# (they have no Arabic, Hebrew, Thai or Asian letters).
LETTERS = [*range(0xA0, 0x180), *range(0x218, 0x21C), *range(0x384, 0x3CF), *range(0x400, 0x460),
           0x490, 0x491, *range(0x1E80, 0x1E86), *range(0x1EA0, 0x1EFA), 0x1EF2, 0x1EF3,
           *range(0x2013, 0x2015), *range(0x2018, 0x201F), *range(0x2020, 0x2023), 0x2026, 0x2030,
           0x2039, 0x203A, 0x20AC, 0x2116, 0x2122]
UNITS = 2048                                    # design units per em of both faces


def resource_fonts(image: bytes) -> dict:
    """The files of /Resources/Fonts in the firmware image's FAT16 volume."""
    base = image.find(b"IPODRESOURCFAT16") - 43
    if base < 0:
        raise SystemExit("no iPod resource partition in this file")
    bps, spc, reserved, fats, roots = struct.unpack_from("<HBHBH", image, base + 11)
    fat = base + reserved * bps
    root = fat + fats * struct.unpack_from("<H", image, base + 22)[0] * bps
    data = root + roots * 32

    def chain(cluster: int) -> bytes:
        out = bytearray()
        while 2 <= cluster < 0xFFF0:
            at = data + (cluster - 2) * spc * bps
            out += image[at:at + spc * bps]
            cluster = struct.unpack_from("<H", image, fat + cluster * 2)[0]
        return bytes(out)

    def entries(buf: bytes) -> dict:
        found, long_name = {}, ""
        for i in range(0, len(buf), 32):
            e = buf[i:i + 32]
            if e[0] == 0:
                break
            if e[0] == 0xE5:
                long_name = ""
            elif e[11] == 0x0F:                 # one piece of a long name, last piece first
                piece = (e[1:11] + e[14:26] + e[28:32]).decode("utf-16le", "ignore")
                long_name = piece.split("\0")[0].replace("\uffff", "") + long_name
            else:
                ext = e[8:11].decode("latin1").strip()
                short = e[:8].decode("latin1").strip() + ("." + ext if ext else "")
                found[(long_name or short).lower()] = struct.unpack_from("<HI", e, 26)
                long_name = ""
        return found

    here = entries(image[root:data])
    for folder in ("resources", "fonts"):
        here = entries(chain(here[folder][0]))
    return {n: chain(here[n.lower()][0])[:here[n.lower()][1]] for n in (REGULAR, BOLD)}


def held(font: bytes) -> set:
    """The characters a TrueType face has a picture of (its Unicode cmap, format 4)."""
    tables = {font[i:i + 4]: struct.unpack_from(">I", font, i + 8)[0]
              for i in range(12, 12 + 16 * struct.unpack_from(">H", font, 4)[0], 16)}
    cmap = tables[b"cmap"]
    for i in range(struct.unpack_from(">H", font, cmap + 2)[0]):
        at = cmap + struct.unpack_from(">HHI", font, cmap + 4 + 8 * i)[2]
        if struct.unpack_from(">H", font, at)[0] == 4:
            break
    else:
        raise SystemExit("the face has no format 4 cmap")
    n = struct.unpack_from(">H", font, at + 6)[0]
    ends, starts = at + 14, at + 16 + n
    found = set()
    for i in range(0, n, 2):
        end, start, delta, offset = (struct.unpack_from(">H", font, t + i)[0]
                                     for t in (ends, starts, starts + n, starts + 2 * n))
        for code in range(start, min(end, 0xFFFE) + 1):
            glyph = code
            if offset:
                glyph = struct.unpack_from(">H", font, starts + 2 * n + i + offset + 2 * (code - start))[0]
            if glyph and (glyph + delta) & 0xFFFF:
                found.add(code)
    return found


def render(font: bytes, name: str, size: float, spacing: float, codes: list) -> str:
    """One size as C: the coverage bytes, the glyph table and the font."""
    basic = ImageFont.Layout.BASIC
    f = ImageFont.truetype(io.BytesIO(font), size, layout_engine=basic)
    design = ImageFont.truetype(io.BytesIO(font), UNITS, layout_engine=basic)
    ascent, descent = f.getmetrics()
    data, glyphs = [], []
    for code in codes:
        ch = chr(code)
        advance = math.floor(design.getlength(ch) * spacing / UNITS + 0.5)
        box = f.getbbox(ch)                     # (left, top, right, bottom); top from the line's top
        w, h = max(0, box[2] - box[0]), max(0, box[3] - box[1])
        offset = len(data)
        if w and h:
            img = Image.new("L", (w, h), 0)
            ImageDraw.Draw(img).text((-box[0], -box[1]), ch, font=f, fill=255)
            data.extend(img.tobytes())
        glyphs.append(f"    {{ {offset}, {w}, {h}, {box[0]}, {box[1] - ascent}, {advance} }},  /* {ch!r} */")
    # A string, because a compiler reads it twenty times as fast as a list of numbers.
    lines = [f"static const uint8_t {name}_data[] ="]
    for i in range(0, len(data), 32):
        lines.append('    "' + "".join(f"\\{b:o}" for b in data[i:i + 32]) + '"')
    lines[-1] += ";"
    lines.append(f"static const struct ui_glyph {name}_glyphs[{len(codes)}] = {{")
    lines.extend(glyphs)
    lines.append("};")
    lines.append(f"static const struct ui_font {name} __attribute__((unused)) =")
    lines.append(f"    {{ {name}_data, {name}_glyphs, {ascent + descent}, {ascent} }};")
    return "\n".join(lines)


def main() -> int:
    """Write the header for the firmware image given as the only argument."""
    if len(sys.argv) != 2:
        print(__doc__, file=sys.stderr)
        return 2
    with open(sys.argv[1], "rb") as image:
        fonts = resource_fonts(image.read())
    letters = sorted(set(LETTERS) & held(fonts[REGULAR]) & held(fonts[BOLD]))
    codes = [*range(FIRST, LAST + 1), *letters]
    print("/* podium-ui-font.h - generated by make-ui-font.py; do not edit.")
    print(" * Anti-aliased coverage maps (0-255) of printable ASCII and of the letters")
    print(" * in UI_LETTERS, rendered from Helvetica and Helvetica Bold of the iPod")
    print(" * Classic 2.0.5 firmware at the sizes the guest draws its own menus with:")
    for name, _, size, _, use in SIZES:
        print(f" *   {name:9} {size:g} px  {use}")
    print(" */")
    print("#ifndef PODIUM_UI_FONT_INCLUDED\n#define PODIUM_UI_FONT_INCLUDED\n#include <stdint.h>\n")
    print("/* One glyph: its coverage map at data + offset (w x h bytes), drawn with")
    print(" * its top-left at (pen x + left, baseline + top); the pen then moves by")
    print(" * advance. top is negative above the baseline. */")
    print("struct ui_glyph { uint32_t offset; uint8_t w, h; int8_t left, top; uint8_t advance; };\n")
    print("/* A font: glyphs for ASCII 32-126 and then for UI_LETTERS, the line height and")
    print(" * the ascent, in px. */")
    print("struct ui_font { const uint8_t *data; const struct ui_glyph *glyphs; int height, ascent; };\n")
    print("/* The letters after ASCII, by their Unicode numbers, in order. */")
    print(f"#define UI_LETTER_COUNT {len(letters)}")
    print("static const uint16_t UI_LETTERS[UI_LETTER_COUNT] __attribute__((unused)) = {")
    for i in range(0, len(letters), 12):
        print("    " + ", ".join(f"0x{c:04x}" for c in letters[i:i + 12]) + ",")
    print("};\n")
    for name, face, size, spacing, _ in SIZES:
        print(render(fonts[face], name, size, spacing, codes) + "\n")
    print("#endif")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
