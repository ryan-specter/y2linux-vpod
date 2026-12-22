#!/usr/bin/env python3
"""Generate iridium-osos-art.h from real OSOS 2.0.5 and RepriseOS UI art.

Sources:
  * osos.bin 2.0.5 bitmaps (catalog rvt/data/osos-2.0.5.json):
      StatusBarWhite_Background_Image 320x20   title bar gradient
      StatusBarWhite_Battery_Image_18 26x13    battery gauge
      Settings_BasePanel_Image 78x121          settings icon tile
      No_Content_Music_Video_Preview_Image     YouTube Music pane mask
      OptionBar_White_{Well,Thumb}_*_Image     volume/option bar 3-slice
      Background_LightBlue_Image 320x240       right-pane backdrop texture
  * RepriseOS extension icons (78x121 coverage masks):
      wifi/assets/settings-wifi.png, bluetooth/assets/settings-bluetooth.png
  * Radio icon: OSOS Settings_Radio_Image mask (78x121) if present, else
    settings icon mask fallback.

Run with the Python 3.12 that has the rvt package:
    PYTHONPATH=repriseOS-extensions/themes /opt/homebrew/bin/python3.12 \
        firmware/poc/make-iridium-osos-art.py
"""
from __future__ import annotations

import sys
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "repriseOS-extensions/themes"))
from rvt import bitmaps, catalog  # noqa: E402

OSOS = ROOT / "firmware/guest/classic-2.0.5/osos.bin"
OUT = ROOT / "firmware/poc/iridium-osos-art.h"
EXT = ROOT / "repriseOS-extensions/extensions"
TITLE_W, TITLE_H = 320, 20
PANE_GRID_W, PANE_GRID_H = 8, 24
ICON_W, ICON_H = 78, 121


def rgb565(r: int, g: int, b: int) -> int:
    return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)


def load_osos(cat, fw_bytes: bytes, name: str):
    for a in cat.assets:
        if a["name"] == name:
            data = fw_bytes[a["offset"] : a["offset"] + a["bytes"]]
            if len(data) != a["bytes"] or zlib.crc32(data) != a["crc32"]:
                raise ValueError(f"{name}: firmware bitmap checksum mismatch")
            return a, bitmaps.decode_pixels(a, data[a["data_offset"] :])
    raise KeyError(name)


def png_luma(path: Path, want_w: int, want_h: int) -> list[int]:
    w, h, rgba = bitmaps.read_png(path.read_bytes())
    if (w, h) != (want_w, want_h):
        raise ValueError(f"{path}: {w}x{h}, expected {want_w}x{want_h}")
    return [rgba[i] for i in range(0, len(rgba), 4)]


def resample_mask(mask: list[int], w: int, h: int, nw: int, nh: int) -> list[int]:
    out = []
    for y in range(nh):
        sy = min(h - 1, y * h // nh)
        for x in range(nw):
            sx = min(w - 1, x * w // nw)
            out.append(mask[sy * w + sx])
    return out


def arr_u16(name: str, vals: list[int]) -> str:
    lines = [f"static const uint16_t {name}[{len(vals)}] = {{"]
    for i in range(0, len(vals), 16):
        lines.append("    " + ", ".join(f"0x{v:04x}" for v in vals[i : i + 16]) + ",")
    lines.append("};")
    return "\n".join(lines)


def arr_u8(name: str, vals: list[int]) -> str:
    lines = [f"static const uint8_t {name}[{len(vals)}] = {{"]
    for i in range(0, len(vals), 20):
        lines.append("    " + ", ".join(f"0x{v:02x}" for v in vals[i : i + 20]) + ",")
    lines.append("};")
    return "\n".join(lines)


def main() -> int:
    cat = catalog.load()
    fw_bytes = OSOS.read_bytes()

    info, rgba = load_osos(cat, fw_bytes, "StatusBarWhite_Background_Image")
    assert (info["width"], info["height"]) == (TITLE_W, TITLE_H)
    title = [rgb565(*rgba[i : i + 3]) for i in range(0, len(rgba), 4)]

    # OSOS battery gauge: 23 charge levels plus the charging symbols.
    batt_px, batt_a = [], []
    bw = bh = 0
    for level in range(23):
        info, brgba = load_osos(cat, fw_bytes, f"StatusBarWhite_Battery_Image_{level}")
        bw, bh = info["width"], info["height"]
        batt_px += [rgb565(*brgba[i : i + 3]) for i in range(0, len(brgba), 4)]
        batt_a += [brgba[i + 3] for i in range(0, len(brgba), 4)]
    extra = {}
    for name in ("Plug", "Charge"):
        info, ergba = load_osos(cat, fw_bytes, f"StatusBarWhite_Battery_Image_{name}")
        extra[name] = ([rgb565(*ergba[i : i + 3]) for i in range(0, len(ergba), 4)],
                       [ergba[i + 3] for i in range(0, len(ergba), 4)])

    info, prgba = load_osos(cat, fw_bytes, "Settings_BasePanel_Image")
    assert (info["width"], info["height"]) == (ICON_W, ICON_H)
    # Keep the tile's coverage mask: its rounded corners, score line and faded
    # reflection are alpha edges, and the RGB under alpha 0 holds stray white
    # and grey pixels (source assets) that must not be drawn.
    panel = [rgb565(*prgba[i : i + 3]) for i in range(0, len(prgba), 4)]
    panel_a = [prgba[i + 3] for i in range(0, len(prgba), 4)]

    wifi = png_luma(EXT / "wifi/assets/settings-wifi.png", ICON_W, ICON_H)
    bt = png_luma(EXT / "bluetooth/assets/settings-bluetooth.png", ICON_W, ICON_H)
    try:
        info, rrgba = load_osos(cat, fw_bytes, "Settings_Radio_Image")
        assert (info["width"], info["height"]) == (ICON_W, ICON_H)
        radio = [rrgba[i] for i in range(0, len(rrgba), 4)]
    except KeyError:
        radio = [min(255, v * 3 // 4) for v in bt]

    info, yrgba = load_osos(cat, fw_bytes, "No_Content_Music_Video_Preview_Image")
    ytm_full = [yrgba[i] for i in range(0, len(yrgba), 4)]
    ytm = resample_mask(ytm_full, info["width"], info["height"], 58, 58)

    # Right pane backdrop: real OSOS sky (Background_LightBlue_Image), the
    # same gradient family RepriseOS uses behind its settings preview pane.
    info, bg = load_osos(cat, fw_bytes, "Background_LightBlue_Image")
    bg_w, bg_h = info["width"], info["height"]
    pane = []
    for gy in range(PANE_GRID_H):
        sy = 20 + min(bg_h - 21, int((gy + 0.5) * (bg_h - 20) / PANE_GRID_H))
        for gx in range(PANE_GRID_W):
            sx = 213 + min(bg_w - 214, int((gx + 0.5) * (bg_w - 213) / PANE_GRID_W))
            i = (sy * bg_w + sx) * 4
            pane.append(rgb565(*bg[i : i + 3]))

    # OptionBar (volume) 3-slice: well (track) and thumb (fill). The White
    # slice is drawn on the light ground; the Black slice is the real OSOS
    # dark-theme bar with its own alpha edges.
    bars = {}
    for theme in ("White", "Black"):
        for part in ("Well", "Thumb"):
            for cap in ("LeftCap", "Center", "RightCap"):
                info, rgba = load_osos(cat, fw_bytes, f"OptionBar_{theme}_{part}_{cap}_Image")
                w, h = info["width"], info["height"]
                px = [rgb565(*rgba[i : i + 3]) for i in range(0, len(rgba), 4)]
                al = [rgba[i + 3] for i in range(0, len(rgba), 4)]
                bars[(theme, part, cap)] = (w, h, px, al)

    out = [
        "/* Generated by firmware/poc/make-iridium-osos-art.py; do not edit.",
        " * Real OSOS 2.0.5 bitmaps, RepriseOS extension icons and the OSOS sky,",
        " * kept at 240p and drawn by iridium-osos.h. */",
        "#ifndef IRIDIUM_OSOS_ART_H",
        "#define IRIDIUM_OSOS_ART_H",
        "",
        f"#define IR_OSOS_TITLE_W {TITLE_W}",
        f"#define IR_OSOS_TITLE_H {TITLE_H}",
        arr_u16("IR_OSOS_TITLE", title),
        "",
        f"#define IR_OSOS_BATT_W {bw}",
        f"#define IR_OSOS_BATT_H {bh}",
        "#define IR_OSOS_BATT_LEVELS_N 23",
        arr_u16("IR_OSOS_BATT_LEVELS", batt_px),
        arr_u8("IR_OSOS_BATT_LEVELS_A", batt_a),
        arr_u16("IR_OSOS_BATT_PLUG", extra["Plug"][0]),
        arr_u8("IR_OSOS_BATT_PLUG_A", extra["Plug"][1]),
        arr_u16("IR_OSOS_BATT_CHARGE", extra["Charge"][0]),
        arr_u8("IR_OSOS_BATT_CHARGE_A", extra["Charge"][1]),
        "",
        f"#define IR_OSOS_ICON_W {ICON_W}",
        f"#define IR_OSOS_ICON_H {ICON_H}",
        arr_u16("IR_OSOS_PANEL", panel),
        arr_u8("IR_OSOS_PANEL_A", panel_a),
        arr_u8("IR_OSOS_WIFI", wifi),
        arr_u8("IR_OSOS_BT", bt),
        arr_u8("IR_OSOS_RADIO", radio),
        "#define IR_OSOS_YTM_W 58",
        "#define IR_OSOS_YTM_H 58",
        arr_u8("IR_OSOS_YTM", ytm),
        "",
        f"#define IR_OSOS_PANE_W {PANE_GRID_W}",
        f"#define IR_OSOS_PANE_H {PANE_GRID_H}",
        arr_u16("IR_OSOS_PANE", pane),
        "",
    ]
    for theme in ("White", "Black"):
        for part in ("Well", "Thumb"):
            for cap in ("LeftCap", "Center", "RightCap"):
                w, h, px, al = bars[(theme, part, cap)]
                base = f"IR_OSOS_BAR_{theme.upper()}_{part.upper()}_{cap.upper()}"
                out.append(f"#define {base}_W {w}")
                out.append(f"#define {base}_H {h}")
                out.append(arr_u16(base, px))
                out.append(arr_u8(base + "_A", al))
                out.append("")
    out.append("#endif")
    OUT.write_text("\n".join(out) + "\n")
    print(f"wrote {OUT} ({OUT.stat().st_size} bytes)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
