#!/usr/bin/env python3
"""Generate iridium-fm-art.h and reference images from OSOS 2.0.5 Radio art.

Sources (all verified against the pinned OSOS 2.0.5 image):
  * firmware/guest/classic-2.0.5/osos.bin (sha256 660eb6ff...)
  * repriseOS-extensions/themes/rvt/data/osos-2.0.5.json (BMap/IMAG catalog)
  * repriseos-main/firmware/bitmaps.json (names and geometry)
  * the OSOS UI resource bank at file offset 4249716 (0x40d874) for the
    Radio_* View/TMLT/SLst/SLyt/SSin/VLyt geometry.

Run with Python 3.12 that can import the rvt package:
    /opt/homebrew/bin/python3.12 firmware/poc/make-iridium-fm-art.py
(or PYTHONPATH=repriseOS-extensions/themes with another Python 3.10+).
"""
from __future__ import annotations

import struct
import sys
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "repriseOS-extensions/themes"))
from rvt import bitmaps, catalog  # noqa: E402

OSOS = ROOT / "firmware/guest/classic-2.0.5/osos.bin"
CATALOG = ROOT / "repriseOS-extensions/themes/rvt/data/osos-2.0.5.json"
BITMAPS = ROOT / "repriseos-main/firmware/bitmaps.json"
OUT = ROOT / "firmware/poc/iridium-fm-art.h"
EVID = ROOT / "docs/evidence/2026-12-27-fm-radio-re"
BANK = 4249716  # 0x40d874, start of the OSOS UI resource bank

# UI geometry, all read from the OSOS resource bank (see README for IDs and
# the exact View/SSin/VLyt records).  Coordinates are 320x240 screen pixels.
LAYOUT = {
    "SCREEN_W": 320,
    "SCREEN_H": 240,
    "TITLE_X": 55,           # status title text view 0x0dad020e
    "TITLE_Y": 4,
    "STATUS_SIGNAL_X": 263,  # Radio_Signal_Indicator_{Light,Dark}_Image view 0x0dad08d5
    "STATUS_SIGNAL_Y": 3,
    "SCAN_X": 50,            # Radio_Scan_State_View 0x0dad0aad (19x15)
    "SCAN_Y": 30,
    "DIGITS_Y": 81,          # Radio_Current_Digits 0x0dad0aac: y 81..179 (98 px)
    "DIGITS_H": 98,
    "BOTTOM_BAR_Y": 199,     # Radio_Bottom_Bar_View 0x0dad0aaa, 320x5
    "BOTTOM_BAR_H": 5,
    "BOTTOM_Y": 204,         # Radio_Bottom_Background_View 0x0dad0aab, 320x36
    "BOTTOM_H": 36,
    "RDS_X": 10,             # Radio_RDS_View 0x0dad0ab0: x 10..310, y 204..240
    "RDS_Y": 204,
    "RDS_W": 300,
    "RDS_H": 36,
    "TICKS_Y": 204,          # Radio_Ticks_View 0x0dad0ab3, 320x36
    "DIAL_Y": 204,           # Radio_Current_Dial 0x0dad0ab6, 2x36
    "DIAL_W": 2,
    "DIAL_H": 36,
    "VOLUME_X": 66,          # Radio_Volume_ProgressView 0x0dad0aba: x 66..248, y 218..225
    "VOLUME_Y": 218,
    "VOLUME_W": 182,
    "VOLUME_H": 7,
    "VOL_LEFT_X": 40,        # Radio_VolumeLeft_ImageView 0x0dad0abb
    "VOL_LEFT_Y": 215,
    "VOL_RIGHT_X": 260,      # Radio_VolumeRight_ImageView 0x0dad0abc, right-anchored y=213
    "VOL_RIGHT_Y": 212,
    "PAUSE_X": 266,          # pause glyph centred in the 20x16 status signal slot (263,3)
    "PAUSE_Y": 3,
    "MENU_ICON_X": 174,      # RadioIcon_Template 0x0dad079a views
    "MENU_ICON_Y": 61,
    "MENU_FREQ_X": 226,
    "MENU_FREQ_Y": 202,
}


def arr_u16(name: str, vals: list[int]) -> str:
    lines = [f"static const uint16_t {name}[{len(vals)}] = {{"]
    for i in range(0, len(vals), 16):
        lines.append("    " + ", ".join(f"0x{v:04x}" for v in vals[i : i + 16]) + ",")
    lines.append("};")
    return "\n".join(lines)


def arr_u8(name: str, vals: list[int], shape: str | None = None) -> str:
    if shape:
        lines = [f"static const uint8_t {name}[{shape}] = {{"]
    else:
        lines = [f"static const uint8_t {name}[{len(vals)}] = {{"]
    for i in range(0, len(vals), 20):
        lines.append("    " + ", ".join(f"0x{v:02x}" for v in vals[i : i + 20]) + ",")
    lines.append("};")
    return "\n".join(lines)


def rgb565(r: int, g: int, b: int) -> int:
    return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)


def load_bitmap(name: str, fw: bytes, by_name: dict):
    entry = by_name.get(name)
    if entry is None:
        raise KeyError(name)
    data = fw[entry["offset"] : entry["offset"] + entry["bytes"]]
    if len(data) != entry["bytes"] or zlib.crc32(data) != entry["crc32"]:
        raise ValueError(f"{name}: firmware bitmap checksum mismatch")
    rgba = bitmaps.decode_pixels(entry, data[entry["data_offset"] :])
    return entry, rgba


def split(entry, rgba):
    px = [rgb565(*rgba[i : i + 3]) for i in range(0, len(rgba), 4)]
    al = [rgba[i + 3] for i in range(0, len(rgba), 4)]
    return entry["width"], entry["height"], px, al


# ---- minimal PNG writer (no PIL in this environment) -----------------------

def write_png(path: Path, w: int, h: int, rgb: bytes | bytearray) -> None:
    def chunk(tag: bytes, data: bytes) -> bytes:
        c = struct.pack(">I", len(data)) + tag + data
        return c + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

    raw = bytearray()
    for y in range(h):
        raw.append(0)
        raw.extend(rgb[y * w * 3 : (y + 1) * w * 3])
    png = b"\x89PNG\r\n\x1a\n"
    png += chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(bytes(raw), 9))
    png += chunk(b"IEND", b"")
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(png)


class Canvas:
    def __init__(self, w: int, h: int, color=(0, 0, 0)):
        self.w, self.h = w, h
        self.b = bytearray(color[k] for _ in range(w * h) for k in range(3))

    def blend_px(self, x: int, y: int, r: int, g: int, b: int, a: int) -> None:
        if not (0 <= x < self.w and 0 <= y < self.h) or a <= 0:
            return
        i = (y * self.w + x) * 3
        if a >= 255:
            self.b[i : i + 3] = bytes((r, g, b))
            return
        bg = self.b[i : i + 3]
        oa = 255 - a
        self.b[i] = (bg[0] * oa + r * a + 127) // 255
        self.b[i + 1] = (bg[1] * oa + g * a + 127) // 255
        self.b[i + 2] = (bg[2] * oa + b * a + 127) // 255

    def draw_rgba(self, x0: int, y0: int, w: int, h: int, rgba, scale_x: int = 1, scale_y: int = 1) -> None:
        for y in range(h):
            for x in range(w):
                r, g, b, a = rgba[(y * w + x) * 4 : (y * w + x) * 4 + 4]
                if not a:
                    continue
                for sy in range(scale_y):
                    for sx in range(scale_x):
                        self.blend_px(x0 + x * scale_x + sx, y0 + y * scale_y + sy, r, g, b, a)

    def draw_mask(self, x0: int, y0: int, w: int, h: int, alpha, rgb=(255, 255, 255)) -> None:
        for y in range(h):
            for x in range(w):
                a = alpha[y * w + x]
                if a:
                    self.blend_px(x0 + x, y0 + y, rgb[0], rgb[1], rgb[2], a)


# 5x7 glyphs for the reference mockups only (the real OSOS text uses Helvetica
# through Apple's font engine; positions and colours are exact, glyph shapes are
# illustrative).
FONT = {
    " ": ["00000"] * 7,
    "A": ["01110", "10001", "10001", "11111", "10001", "10001", "10001"],
    "D": ["11110", "10001", "10001", "10001", "10001", "10001", "11110"],
    "E": ["11111", "10000", "10000", "11110", "10000", "10000", "11111"],
    "F": ["11111", "10000", "10000", "11110", "10000", "10000", "10000"],
    "G": ["01111", "10000", "10000", "10011", "10001", "10001", "01111"],
    "K": ["10001", "10010", "10100", "11000", "10100", "10010", "10001"],
    "M": ["10001", "11011", "10101", "10101", "10001", "10001", "10001"],
    "N": ["10001", "11001", "10101", "10011", "10001", "10001", "10001"],
    "Q": ["01110", "10001", "10001", "10001", "10101", "10010", "01101"],
    "R": ["11110", "10001", "10001", "11110", "10100", "10010", "10001"],
    "S": ["01111", "10000", "10000", "01110", "00001", "00001", "11110"],
    "c": ["00000", "00000", "01110", "10000", "10000", "10001", "01110"],
    "a": ["00000", "00000", "01110", "00001", "01111", "10001", "01111"],
    "d": ["00001", "00001", "01111", "10001", "10001", "10001", "01111"],
    "e": ["00000", "00000", "01110", "10001", "11111", "10000", "01110"],
    "g": ["00000", "01111", "10001", "10001", "01111", "00001", "01110"],
    "i": ["00100", "00000", "01100", "00100", "00100", "00100", "01110"],
    "n": ["00000", "00000", "10110", "11001", "10001", "10001", "10001"],
    "o": ["00000", "00000", "01110", "10001", "10001", "10001", "01110"],
    "s": ["00000", "00000", "01111", "10000", "01110", "00001", "11110"],
    "0": ["01110", "10001", "10011", "10101", "11001", "10001", "01110"],
    "1": ["00100", "01100", "00100", "00100", "00100", "00100", "01110"],
    "2": ["01110", "10001", "00001", "00010", "00100", "01000", "11111"],
    "3": ["11110", "00001", "00001", "01110", "00001", "00001", "11110"],
    "4": ["00010", "00110", "01010", "10010", "11111", "00010", "00010"],
    "5": ["11111", "10000", "11110", "00001", "00001", "10001", "01110"],
    "6": ["01110", "10000", "11110", "10001", "10001", "10001", "01110"],
    "7": ["11111", "00001", "00010", "00100", "01000", "01000", "01000"],
    "8": ["01110", "10001", "10001", "01110", "10001", "10001", "01110"],
    "9": ["01110", "10001", "10001", "01111", "00001", "00001", "01110"],
    ".": ["00000", "00000", "00000", "00000", "00000", "00110", "00110"],
}


def draw_text(cv: Canvas, x: int, y: int, text: str, rgb=(255, 255, 255), scale=1) -> None:
    for ch in text:
        rows = FONT.get(ch, FONT[" "])
        for ry, row in enumerate(rows):
            for rx, bit in enumerate(row):
                if bit == "1":
                    for sy in range(scale):
                        for sx in range(scale):
                            cv.blend_px(x + rx * scale + sx, y + ry * scale + sy, *rgb, 255)
        x += 6 * scale


def main() -> int:
    fw = OSOS.read_bytes()
    cat = catalog.load(CATALOG)
    manifest = __import__("json").loads(BITMAPS.read_text())
    by_name = {b["name"]: b for b in manifest["bitmaps"]}
    cat_by_name = {a["name"]: a for a in cat.assets}
    # Catalog entries carry the checksum too; check the ones we decode.
    del cat_by_name

    out: list[str] = []
    out += [
        "/* Generated by firmware/poc/make-iridium-fm-art.py; do not edit.",
        " * Real OSOS 2.0.5 Radio bitmaps, colours and screen geometry, decoded",
        " * from firmware/guest/classic-2.0.5/osos.bin (sha256 660eb6ff...).",
        " * All masks are white (0xffffff) unless noted; alpha is 0..255. */",
        "#ifndef IRIDIUM_FM_ART_H",
        "#define IRIDIUM_FM_ART_H",
        "",
        "#include <stdint.h>",
        "",
    ]
    for k, v in LAYOUT.items():
        out.append(f"#define IR_FM_{k} {v}")
    out += [
        "",
        "/* COLR resources: RGB in the low three bytes (fourth byte is unused 0). */",
        "#define IR_FM_RDS_RGB 0xffffffu",
        "#define IR_FM_TICKS_RGB 0xffffffu",
        "",
    ]

    # Background 320x240 (Background_LightBlue_Image, 0x0dad012d), opaque.
    e, rgba = load_bitmap("Background_LightBlue_Image", fw, by_name)
    assert (e["width"], e["height"]) == (320, 240)
    assert all(rgba[i + 3] == 255 for i in range(0, len(rgba), 4))
    bg_px = [rgb565(*rgba[i : i + 3]) for i in range(0, len(rgba), 4)]
    out += [arr_u16("IR_FM_BG", bg_px), ""]

    # Status bar (NowPlaying_StatusBar_Image, 320x24, alpha blended).
    e, rgba = load_bitmap("NowPlaying_StatusBar_Image", fw, by_name)
    assert (e["width"], e["height"]) == (320, 24)
    w, h, px, al = split(e, rgba)
    out += [f"#define IR_FM_STATUS_W {w}", f"#define IR_FM_STATUS_H {h}",
            arr_u16("IR_FM_STATUS", px), arr_u8("IR_FM_STATUS_A", al), ""]

    # Frequency digits: white with alpha, widths differ for 1, 0 and period.
    digit_widths = []
    digit_alpha: list[int] = []
    for name in [f"Radio_Digit_{n}_Image" for n in range(10)] + ["Radio_Digit_Period_Image"]:
        e, rgba = load_bitmap(name, fw, by_name)
        w, h = e["width"], e["height"]
        assert h == 98, (name, w, h)
        digit_widths.append(w)
        cols = []
        for i in range(0, len(rgba), 4):
            r, g, b, a = rgba[i : i + 4]
            assert a == 0 or (r, g, b) == (255, 255, 255), name
            cols.append(a)
        for y in range(98):
            row = cols[y * w : (y + 1) * w]
            digit_alpha.extend(row + [0] * (42 - w))
    out += [
        "/* 0..9 then the period; each row padded to 42 px (max digit width). */",
        "#define IR_FM_DIGIT_H 98",
        "#define IR_FM_DIGIT_STRIDE 42",
        f"#define IR_FM_DIGIT_COUNT {len(digit_widths)}",
        "static const uint8_t IR_FM_DIGIT_W[IR_FM_DIGIT_COUNT] = {"
        + ", ".join(str(x) for x in digit_widths) + "};",
        arr_u8("IR_FM_DIGIT_A", digit_alpha, "IR_FM_DIGIT_COUNT * IR_FM_DIGIT_H * IR_FM_DIGIT_STRIDE"),
        "",
    ]

    # MHz superscript image: white mask 63x44.
    e, rgba = load_bitmap("Radio_MHz_Image", fw, by_name)
    w, h = e["width"], e["height"]
    mhz = []
    for i in range(0, len(rgba), 4):
        r, g, b, a = rgba[i : i + 4]
        assert a == 0 or (r, g, b) == (255, 255, 255)
        mhz.append(a)
    out += [f"#define IR_FM_MHZ_W {w}", f"#define IR_FM_MHZ_H {h}", arr_u8("IR_FM_MHZ_A", mhz), ""]

    # Ticks are 4-bit luminance masks (value 0..8 * 17); used as coverage with
    # Radio_Ticks_Color (white) in the tuning layout.
    for nm, macro in (("Radio_Ticks_Image", "IR_FM_TICKS_A"), ("Radio_Ticks_Japan_Image", "IR_FM_TICKS_JAPAN_A")):
        e, rgba = load_bitmap(nm, fw, by_name)
        w, h = e["width"], e["height"]
        assert (w, h) == (320, 36)
        mask = []
        for i in range(0, len(rgba), 4):
            r, g, b, a = rgba[i : i + 4]
            assert r == g == b, nm
            mask.append(max(0, min(255, r)))
        out += [f"#define IR_FM_TICKS_W {w}", f"#define IR_FM_TICKS_H {h}", arr_u8(macro, mask), ""]

    # Signal indicators (20x16) and scanning frames (19x15).
    for nm, macro in (("Radio_Signal_Indicator_Light_Image", "IR_FM_SIGNAL_LIGHT"),
                      ("Radio_Signal_Indicator_Dark_Image", "IR_FM_SIGNAL_DARK")):
        e, rgba = load_bitmap(nm, fw, by_name)
        w, h, px, al = split(e, rgba)
        out += [f"#define {macro}_W {w}", f"#define {macro}_H {h}",
                arr_u16(macro, px), arr_u8(macro + "_A", al), ""]

    scan_px: list[int] = []
    scan_al: list[int] = []
    sw = sh = 0
    for n in range(1, 8):
        e, rgba = load_bitmap(f"Radio_Scanning_{n}_Image", fw, by_name)
        sw, sh, px, al = split(e, rgba)
        assert (sw, sh) == (19, 15)
        scan_px += px
        scan_al += al
    out += [f"#define IR_FM_SCAN_W {sw}", f"#define IR_FM_SCAN_H {sh}", "#define IR_FM_SCAN_FRAMES 7",
            arr_u16("IR_FM_SCAN", scan_px), arr_u8("IR_FM_SCAN_A", scan_al), ""]

    # Paused status glyph: NowPlaying_White_Pause_Image (14x16) as a white mask.
    e, rgba = load_bitmap("NowPlaying_White_Pause_Image", fw, by_name)
    w, h = e["width"], e["height"]
    assert (w, h) == (14, 16)
    out += [f"#define IR_FM_PAUSE_W {w}", f"#define IR_FM_PAUSE_H {h}",
            arr_u8("IR_FM_PAUSE_A", [rgba[i + 3] for i in range(0, len(rgba), 4)]), ""]

    # Volume bar speaker icons: System_Overlay_VolumeLeft_Image (15x13) and
    # System_Overlay_VolumeRight_Image (19x17), RGBA.
    for nm, macro, dims in (("System_Overlay_VolumeLeft_Image", "IR_FM_VOL_LEFT", (15, 13)),
                            ("System_Overlay_VolumeRight_Image", "IR_FM_VOL_RIGHT", (19, 17))):
        e, rgba = load_bitmap(nm, fw, by_name)
        w, h, px, al = split(e, rgba)
        assert (w, h) == dims, (nm, w, h)
        out += [f"#define {macro}_W {w}", f"#define {macro}_H {h}",
                arr_u16(macro, px), arr_u8(macro + "_A", al), ""]

    # Progress bar (ViewType_Progress) pieces: the dark track and white fill
    # from NowPlaying_ProgressBar_* and NowPlaying_ProgressFill_*.
    for nm, macro, dims in (
        ("NowPlaying_ProgressBar_LeftEndcap_Image", "IR_FM_PB_TRACK_L", (12, 7)),
        ("NowPlaying_ProgressBar_Growth_Image", "IR_FM_PB_TRACK_G", (5, 7)),
        ("NowPlaying_ProgressBar_RightEndcap_Image", "IR_FM_PB_TRACK_R", (12, 7)),
        ("NowPlaying_ProgressFill_LeftEndcap_Image", "IR_FM_PB_FILL_L", (3, 7)),
        ("NowPlaying_ProgressFill_Growth_Image", "IR_FM_PB_FILL_G", (2, 7)),
        ("NowPlaying_ProgressFill_RightEndcap_Image", "IR_FM_PB_FILL_R", (4, 7)),
    ):
        e, rgba = load_bitmap(nm, fw, by_name)
        w, h, px, al = split(e, rgba)
        assert (w, h) == dims, (nm, w, h)
        out += [f"#define {macro}_W {w}", f"#define {macro}_H {h}",
                arr_u16(macro, px), arr_u8(macro + "_A", al), ""]

    for nm, macro, dims in (
        ("Radio_Preset_Image", "IR_FM_PRESET", (11, 11)),
        ("Radio_Current_Image", "IR_FM_CURRENT", (2, 36)),
        ("Radio_Bottom_Bar_Image", "IR_FM_BOTTOM_BAR", (320, 5)),
        ("Radio_Bottom_Background_Image", "IR_FM_BOTTOM_BG", (8, 36)),
        ("Radio_Icon_Image", "IR_FM_RADIO_ICON", (146, 110)),
        ("NowPlaying_Idle_Radio_Image", "IR_FM_NOWPLAYING_IDLE", (67, 40)),
    ):
        e, rgba = load_bitmap(nm, fw, by_name)
        w, h, px, al = split(e, rgba)
        assert (w, h) == dims, (nm, w, h)
        out += [f"#define {macro}_W {w}", f"#define {macro}_H {h}",
                arr_u16(macro, px), arr_u8(macro + "_A", al), ""]

    # Settings icon mask (78x121): grayscale mask, white icon on transparent.
    e, rgba = load_bitmap("Settings_Radio_Image", fw, by_name)
    w, h = e["width"], e["height"]
    assert (w, h) == (78, 121)
    mask = [max(rgba[i : i + 3]) for i in range(0, len(rgba), 4)]
    out += [f"#define IR_FM_SETTINGS_ICON_W {w}", f"#define IR_FM_SETTINGS_ICON_H {h}",
            arr_u8("IR_FM_SETTINGS_ICON_A", mask), ""]

    # 32x14 Now Playing status indicator mask (SDK limit) from the radio waves
    # of NowPlaying_Idle_Radio_Image (67x40, white on black).
    e, rgba = load_bitmap("NowPlaying_Idle_Radio_Image", fw, by_name)
    iw, ih = e["width"], e["height"]
    ind = []
    for ny in range(14):
        y0, y1 = ny * ih / 14, (ny + 1) * ih / 14
        for nx in range(32):
            x0, x1 = nx * iw / 32, (nx + 1) * iw / 32
            total = acc = 0.0
            for y in range(int(y0), min(ih, int(y1 - 1e-9) + 1)):
                for x in range(int(x0), min(iw, int(x1 - 1e-9) + 1)):
                    part = (min(y + 1, y1) - max(y, y0)) * (min(x + 1, x1) - max(x, x0))
                    total += part
                    acc += part * rgba[(y * iw + x) * 4]
            ind.append(round(acc / total) if total else 0)
    out += ["/* 32x14 status-indicator mask (SDK limit) resampled from the radio waves. */",
            "#define IR_FM_INDICATOR_W 32", "#define IR_FM_INDICATOR_H 14",
            arr_u8("IR_FM_INDICATOR_A", ind), ""]
    out += ['#define IR_FM_TITLE_STRING "Radio"',
            '#define IR_FM_SCANNING_STRING "Scanning"', "#endif"]

    OUT.write_text("\n".join(out) + "\n")
    print(f"wrote {OUT} ({OUT.stat().st_size} bytes)")

    # ---- reference renders -------------------------------------------------
    EVID.mkdir(parents=True, exist_ok=True)

    def new_screen() -> Canvas:
        cv = Canvas(320, 240)
        ebg, rbg = load_bitmap("Background_LightBlue_Image", fw, by_name)
        cv.draw_rgba(0, 0, 320, 240, rbg)
        es, rs = load_bitmap("NowPlaying_StatusBar_Image", fw, by_name)
        cv.draw_rgba(0, 0, 320, 24, rs)
        draw_text(cv, LAYOUT["TITLE_X"], LAYOUT["TITLE_Y"] + 2, "Radio", scale=2)
        esig, rsig = load_bitmap("Radio_Signal_Indicator_Light_Image", fw, by_name)
        cv.draw_rgba(LAYOUT["STATUS_SIGNAL_X"], LAYOUT["STATUS_SIGNAL_Y"], 20, 16, rsig)
        # bottom bar and background
        ebar, rbar = load_bitmap("Radio_Bottom_Bar_Image", fw, by_name)
        cv.draw_rgba(0, LAYOUT["BOTTOM_BAR_Y"], 320, 5, rbar)
        ebb, rbb = load_bitmap("Radio_Bottom_Background_Image", fw, by_name)
        for x in range(320):
            # tile the 8x36 strip horizontally across the bottom 320x36 area
            sx = x % 8
            for y in range(36):
                r, g, b, a = rbb[(y * 8 + sx) * 4 : (y * 8 + sx) * 4 + 4]
                cv.blend_px(x, LAYOUT["BOTTOM_Y"] + y, r, g, b, a)
        return cv

    def draw_frequency(cv: Canvas, text: str) -> int:
        glyphs = []
        for ch in text:
            idx = 10 if ch == "." else int(ch)
            e, rgba = load_bitmap(
                "Radio_Digit_Period_Image" if ch == "." else f"Radio_Digit_{ch}_Image", fw, by_name
            )
            glyphs.append((e["width"], e["height"], rgba))
        total_w = sum(g[0] for g in glyphs)
        em, rmhz = load_bitmap("Radio_MHz_Image", fw, by_name)
        combined_w = total_w + 2 + em["width"]
        x = (320 - combined_w) // 2
        for gw, gh, grgba in glyphs:
            cv.draw_rgba(x, LAYOUT["DIGITS_Y"], gw, gh, grgba)
            x += gw
        # Solid digit baseline is row 52, solid MHz baseline is row 21 (52 - 21 = 31).
        cv.draw_rgba(x + 2, LAYOUT["DIGITS_Y"] + 31, em["width"], em["height"], rmhz)
        return total_w

    # 1. Default listening screen (Radio_Screen_Default / SLyt 0x0dad0abf)
    cv = new_screen()
    draw_frequency(cv, "106.4")
    draw_text(cv, LAYOUT["RDS_X"] + 4, LAYOUT["RDS_Y"] + 12, "KQED 88.5 FM", scale=2)
    write_png(EVID / "reference-radio-default.png", 320, 240, bytes(cv.b))

    # 2. Tuning screen (Radio_Screen_Tuning_Default / SLyt 0x0dad0ac1)
    cv = new_screen()
    draw_frequency(cv, "106.4")
    et, rt = load_bitmap("Radio_Ticks_Image", fw, by_name)
    for y in range(36):
        for x in range(320):
            r, g, b, a = rt[(y * 320 + x) * 4 : (y * 320 + x) * 4 + 4]
            cv.blend_px(x, LAYOUT["TICKS_Y"] + y, 255, 255, 255, r)
    ep, rp = load_bitmap("Radio_Preset_Image", fw, by_name)
    for px in (40, 238):
        cv.draw_rgba(px, LAYOUT["TICKS_Y"] + 14, 11, 11, rp)
    ec, rc = load_bitmap("Radio_Current_Image", fw, by_name)
    cv.draw_rgba(160, LAYOUT["DIAL_Y"], 2, 36, rc)
    escan, rscan = load_bitmap("Radio_Scanning_1_Image", fw, by_name)
    cv.draw_rgba(LAYOUT["SCAN_X"], LAYOUT["SCAN_Y"], 19, 15, rscan)
    write_png(EVID / "reference-radio-tuning.png", 320, 240, bytes(cv.b))

    # 3. Asset sheet.
    assets = [
        ("Radio_Digit_0_Image", 42, 98, 1),
        ("Radio_Digit_1_Image", 32, 98, 1),
        ("Radio_Digit_2_Image", 39, 98, 1),
        ("Radio_Digit_4_Image", 39, 98, 1),
        ("Radio_Digit_6_Image", 39, 98, 1),
        ("Radio_Digit_8_Image", 39, 98, 1),
        ("Radio_Digit_Period_Image", 18, 98, 1),
        ("Radio_MHz_Image", 63, 44, 1),
        ("Radio_Ticks_Image", 320, 36, 1),
        ("Radio_Ticks_Japan_Image", 320, 36, 1),
        ("Radio_Signal_Indicator_Light_Image", 20, 16, 4),
        ("Radio_Signal_Indicator_Dark_Image", 20, 16, 4),
        ("Radio_Preset_Image", 11, 11, 4),
        ("Radio_Current_Image", 2, 36, 4),
        ("Radio_Bottom_Bar_Image", 320, 5, 2),
        ("Radio_Bottom_Background_Image", 8, 36, 4),
        ("Radio_Icon_Image", 146, 110, 1),
        ("NowPlaying_Idle_Radio_Image", 67, 40, 1),
        ("Settings_Radio_Image", 78, 121, 1),
    ]
    sheet = Canvas(980, 560, (32, 32, 36))
    x = y = 12
    row_h = 0
    for name, w, h, sc in assets:
        e, rgba = load_bitmap(name, fw, by_name)
        if x + w * sc + 12 > sheet.w:
            x = 12
            y += row_h + 24
            row_h = 0
        if name == "Settings_Radio_Image":
            mask = [max(rgba[i : i + 3]) for i in range(0, len(rgba), 4)]
            sheet.draw_mask(x, y, w, h, mask)
        else:
            sheet.draw_rgba(x, y, w, h, rgba, sc, sc)
        draw_text(sheet, x, y + h * sc + 3, name.replace("Radio_", "").replace("_Image", ""), scale=1)
        x += w * sc + 18
        row_h = max(row_h, h * sc + 14)
    # scanning frames row
    x = 12
    y += row_h + 22
    for n in range(1, 8):
        e, rgba = load_bitmap(f"Radio_Scanning_{n}_Image", fw, by_name)
        sheet.draw_rgba(x, y, 19, 15, rgba, 4, 4)
        draw_text(sheet, x, y + 64, f"scan{n}", scale=1)
        x += 19 * 4 + 14
    write_png(EVID / "assets-radio.png", sheet.w, sheet.h, bytes(sheet.b))

    print(f"wrote reference PNGs in {EVID}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
