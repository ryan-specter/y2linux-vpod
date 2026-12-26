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
      PreviewArea_Shadow_Image 26x240          the list's shadow on the pane
      System_Overlay/Input_Field               the search bar, for text entry
      Media_*Proxy_Image 55x55                 the picture of a search, song or
                                               playlist row
      Settings_MainMenu_Checkmark*_Image       the tick of a song that is here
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
SKY_OUT = ROOT / "firmware/poc/iridium-sky-art.h"
EXT = ROOT / "repriseOS-extensions/extensions"
DARK_THEME = ROOT / "repriseos-main/themes/dark"
TITLE_W, TITLE_H = 320, 20
PANE_GRID_W, PANE_GRID_H = 11, 25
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


def png_rgba(path: Path, want_w: int, want_h: int) -> tuple[list[int], list[int]]:
    w, h, rgba = bitmaps.read_png(path.read_bytes())
    if (w, h) != (want_w, want_h):
        raise ValueError(f"{path}: {w}x{h}, expected {want_w}x{want_h}")
    px = [rgb565(*rgba[i : i + 3]) for i in range(0, len(rgba), 4)]
    al = [rgba[i + 3] for i in range(0, len(rgba), 4)]
    return px, al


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


# What a message page can put on the disc, in the order of enum ir_sky_symbol
# after the sync arrows. The firmware has only its dock plug, so these are
# drawn: one solid black shape each, as that one is. A shape is a test of a
# point in the unit square.
def _near(x: float, y: float, line: list[tuple[float, float]], r: float) -> bool:
    """Whether (x, y) is within r of a line through these points."""
    for (ax, ay), (bx, by) in zip(line, line[1:]):
        dx, dy = bx - ax, by - ay
        t = max(0.0, min(1.0, ((x - ax) * dx + (y - ay) * dy) / (dx * dx + dy * dy)))
        if (x - ax - t * dx) ** 2 + (y - ay - t * dy) ** 2 <= r * r:
            return True
    return False


def _alert(x: float, y: float) -> bool:
    if y < 0.66:                                # the stroke narrows downwards
        return 0.04 <= y and abs(x - 0.5) <= 0.125 - 0.055 * (y - 0.04) / 0.62
    return (x - 0.5) ** 2 + (y - 0.86) ** 2 <= 0.105 ** 2


def _card(x: float, y: float) -> bool:
    if not (0.17 <= x <= 0.83 and 0.03 <= y <= 0.97):
        return False
    if x - 0.62 > y - 0.03 or (x > 0.76 and 0.42 < y < 0.52):      # cut corner, notch
        return False
    contact = 0.12 <= y <= 0.27 and 0.24 <= x <= 0.66 and (x - 0.24) % 0.105 <= 0.062
    return not contact


def _check(x: float, y: float) -> bool:
    return _near(x, y, [(0.13, 0.55), (0.39, 0.80), (0.87, 0.24)], 0.085)


def _wifi(x: float, y: float) -> bool:
    dx, dy = x - 0.5, 0.86 - y
    r = (dx * dx + dy * dy) ** 0.5
    if r <= 0.095:
        return True
    return dy >= abs(dx) and any(abs(r - at) <= 0.058 for at in (0.27, 0.48, 0.69))


def _info(x: float, y: float) -> bool:
    if y < 0.33:
        return (x - 0.5) ** 2 + (y - 0.15) ** 2 <= 0.11 ** 2
    return 0.36 <= y <= 0.95 and abs(x - 0.5) <= 0.095


def _power(x: float, y: float) -> bool:
    dx, dy = x - 0.5, y - 0.56
    ring = abs((dx * dx + dy * dy) ** 0.5 - 0.36) <= 0.062
    return (ring and not (dy < 0 and abs(dx) < 0.17)) or (abs(dx) <= 0.062 and 0.04 <= y <= 0.5)


SYMBOLS = (_alert, _card, _check, _wifi, _info)
SYMBOL_BIG, DISC_SMALL = 64, 64


def coverage(shape, size: int, sub: int = 6) -> list[int]:
    """How much of each pixel of a size x size square the shape covers."""
    n = size * sub
    return [255 * sum(shape((px * sub + i + 0.5) / n, (py * sub + j + 0.5) / n)
                      for j in range(sub) for i in range(sub)) // (sub * sub)
            for py in range(size) for px in range(size)]


def shrink(rgba, w: int, h: int, nw: int, nh: int) -> list[tuple[int, int, int, int]]:
    """Area-average an RGBA picture down to nw x nh, colour weighted by alpha."""
    out = []
    for ny in range(nh):
        for nx in range(nw):
            total, acc = 0.0, [0.0] * 4
            y0, y1, x0, x1 = ny * h / nh, (ny + 1) * h / nh, nx * w / nw, (nx + 1) * w / nw
            for y in range(int(y0), min(h, int(y1 - 1e-9) + 1)):
                for x in range(int(x0), min(w, int(x1 - 1e-9) + 1)):
                    part = (min(y + 1, y1) - max(y, y0)) * (min(x + 1, x1) - max(x, x0))
                    r, g, b, a = rgba[(y * w + x) * 4 : (y * w + x) * 4 + 4]
                    total += part
                    for k, v in enumerate((r * a, g * a, b * a, a)):
                        acc[k] += v * part
            a = acc[3]
            out.append((*(round(acc[k] / a) if a else 0 for k in range(3)), round(a / total)))
    return out


def write_sky_art(cat, fw_bytes: bytes) -> None:
    """Write iridium-sky-art.h: the bitmaps of the iPod's full-screen pages
    (the black status bar, the orange disc and turning arrows of a sync, the
    symbols of a message, its progress bar, and the About page's band,
    capacity bar and page dots)."""
    out = ["/* Generated by firmware/poc/make-iridium-osos-art.py; do not edit.",
           " * Real OSOS 2.0.5 bitmaps for iridium-sky.h. */",
           "#ifndef IRIDIUM_SKY_ART_H", "#define IRIDIUM_SKY_ART_H", ""]
    images = [("DISC", "DiskModeImage_SyncIcon"), ("CONNECTED", "DiskModeImage_ConnectedIcon"),
              ("DISCONNECT", "DiskModeImage_DisconnectIcon"), ("BAND", "Settings_About_Band_Image"),
              ("DOT_ON", "Settings_About_Bubble_Selected_Image"),
              ("DOT_OFF", "Settings_About_Bubble_Deselected_Image"),
              ("LOCK_PAD", "LockScreen_Padlock_Image"),
              ("LOCK_TUMBLER", "LockScreen_TumblerBgnd_Image"),
              ("LOCK_FOCUS", "LockScreen_TumblerFocus_Image")]
    for part, key in (("LeftCap", "L"), ("Fill", "M"), ("RightCap", "R")):
        images.append((f"EMPTY_{key}", f"DiskModeImage_Progress_Empty_{part}"))
        images.append((f"FULL_{key}", f"DiskModeImage_Progress_Full_{part}"))
        images.append((f"CAP_{key}", f"Settings_About_Capacity_{part}_Image"))
    for part, key in (("Left", "L"), ("Center", "M"), ("Right", "R")):
        images.append((f"USED_{key}", f"CapacityView_Detailed_Audio{part}_Image"))
    for part, key in (("Left", "L"), ("Middle", "M"), ("Right", "R")):
        images.append((f"DIALOG_{key}", f"Lozenge_{part}_White_Image"))
    for name, asset in images:
        info, rgba = load_osos(cat, fw_bytes, asset)
        px, al = [], []
        for i in range(0, len(rgba), 4):
            a = rgba[i + 3]
            px.append(rgb565(*rgba[i : i + 3]))
            al.append(a)
        out += [f"#define IR_SKY_{name}_W {info['width']}", f"#define IR_SKY_{name}_H {info['height']}",
                arr_u16(f"IR_SKY_{name}", px), arr_u8(f"IR_SKY_{name}_A", al), ""]
    # The disc again, smaller, for a page that has more to say; and the symbols
    # at the size that suits each disc.
    info, rgba = load_osos(cat, fw_bytes, "DiskModeImage_SyncIcon")
    small = shrink(rgba, info["width"], info["height"], DISC_SMALL, DISC_SMALL)
    size = round(SYMBOL_BIG * DISC_SMALL / info["width"])
    out += [f"#define IR_SKY_SMALL_W {DISC_SMALL}", f"#define IR_SKY_SMALL_H {DISC_SMALL}",
            arr_u16("IR_SKY_SMALL", [rgb565(*c[:3]) for c in small]),
            arr_u8("IR_SKY_SMALL_A", [c[3] for c in small]), "",
            f"#define IR_SKY_SYMBOLS {len(SYMBOLS)}"]
    for name, n in (("BIG", SYMBOL_BIG), ("LITTLE", size)):
        out += [f"#define IR_SKY_{name} {n}",
                f"static const uint8_t IR_SKY_SYMBOL_{name}[IR_SKY_SYMBOLS][{n * n}] = {{",
                ",\n".join("{" + ",".join(map(str, coverage(f, n))) + "}" for f in SYMBOLS), "};", ""]
    info, rgba = load_osos(cat, fw_bytes, "DiskModeImage_SyncArrow1")
    arrow = shrink([v for i in range(0, len(rgba), 4) for v in (0, 0, 0, rgba[i])],
                   info["width"], info["height"], size, size)
    out += ["/* The sync arrows at rest, on the small disc. */",
            arr_u8("IR_SKY_ARROW_LITTLE", [c[3] for c in arrow]), ""]
    # The arrows turn half a round in 18 frames and look the same after it:
    # every second frame, as coverage.
    frames = []
    for n in range(1, 36, 4):
        info, rgba = load_osos(cat, fw_bytes, f"DiskModeImage_SyncArrow{n}")
        frames.append([rgba[i] for i in range(0, len(rgba), 4)])
    out += [f"#define IR_SKY_ARROW_W {info['width']}", f"#define IR_SKY_ARROW_H {info['height']}",
            f"#define IR_SKY_ARROWS {len(frames)}",
            "static const uint8_t IR_SKY_ARROW[IR_SKY_ARROWS][IR_SKY_ARROW_W * IR_SKY_ARROW_H] = {",
            ",\n".join("{" + ",".join(str(v) for v in f) + "}" for f in frames), "};", ""]
    # The black bar is the same in every column.
    info, rgba = load_osos(cat, fw_bytes, "StatusBarBlack_Background_Image")
    w, h = info["width"], info["height"]
    out += [f"#define IR_SKY_BAR_H {h}",
            arr_u16("IR_SKY_BAR", [rgb565(*rgba[y * w * 4 : y * w * 4 + 3]) for y in range(h)]),
            arr_u8("IR_SKY_BAR_A", [rgba[y * w * 4 + 3] for y in range(h)]), ""]
    levels_px, levels_a = [], []
    for level in [*range(23), "Plug", "Charge"]:
        info, rgba = load_osos(cat, fw_bytes, f"StatusBarBlack_Battery_Image_{level}")
        levels_px += [rgb565(*rgba[i : i + 3]) for i in range(0, len(rgba), 4)]
        levels_a += [rgba[i + 3] for i in range(0, len(rgba), 4)]
    out += ["/* 23 levels, then the plug and the bolt drawn over them. */",
            arr_u16("IR_SKY_BATT", levels_px), arr_u8("IR_SKY_BATT_A", levels_a), "", "#endif"]
    SKY_OUT.write_text("\n".join(out) + "\n")
    print(f"wrote {SKY_OUT} ({SKY_OUT.stat().st_size} bytes)")


def main() -> int:
    cat = catalog.load()
    fw_bytes = OSOS.read_bytes()

    info, rgba = load_osos(cat, fw_bytes, "StatusBarWhite_Background_Image")
    assert (info["width"], info["height"]) == (TITLE_W, TITLE_H)
    title = [rgb565(*rgba[i : i + 3]) for i in range(0, len(rgba), 4)]
    title_dark, _ = png_rgba(DARK_THEME / "status-bar-background.png", TITLE_W, TITLE_H)

    # OSOS battery gauge: 23 charge levels plus the charging symbols (Light and Dark sets).
    batt_px, batt_a = [], []
    batt_dark_px, batt_dark_a = [], []
    bw = bh = 0
    for level in range(23):
        info, brgba = load_osos(cat, fw_bytes, f"StatusBarWhite_Battery_Image_{level}")
        bw, bh = info["width"], info["height"]
        batt_px += [rgb565(*brgba[i : i + 3]) for i in range(0, len(brgba), 4)]
        batt_a += [brgba[i + 3] for i in range(0, len(brgba), 4)]
        dpx, da = png_rgba(DARK_THEME / f"status-bar-battery-{level}.png", bw, bh)
        batt_dark_px += dpx
        batt_dark_a += da
    extra = {}
    extra_dark = {}
    for name in ("Plug", "Charge"):
        info, ergba = load_osos(cat, fw_bytes, f"StatusBarWhite_Battery_Image_{name}")
        extra[name] = ([rgb565(*ergba[i : i + 3]) for i in range(0, len(ergba), 4)],
                       [ergba[i + 3] for i in range(0, len(ergba), 4)])
        info_d, drgba = load_osos(cat, fw_bytes, f"StatusBarBlack_Battery_Image_{name}")
        extra_dark[name] = ([rgb565(*drgba[i : i + 3]) for i in range(0, len(drgba), 4)],
                            [drgba[i + 3] for i in range(0, len(drgba), 4)])

    info, prgba = load_osos(cat, fw_bytes, "Settings_BasePanel_Image")
    assert (info["width"], info["height"]) == (ICON_W, ICON_H)
    # Keep the tile's coverage mask: its rounded corners, score line and faded
    # reflection are alpha edges, and the RGB under alpha 0 holds stray white
    # and grey pixels (source assets) that must not be drawn.
    panel = [rgb565(*prgba[i : i + 3]) for i in range(0, len(prgba), 4)]
    panel_a = [prgba[i + 3] for i in range(0, len(prgba), 4)]

    # The settings glyphs, in the order of enum ir_osos_icon: the firmware's
    # own where it has one, else the RepriseOS extension's.
    glyphs = [png_luma(EXT / "wifi/assets/settings-wifi.png", ICON_W, ICON_H),
              png_luma(EXT / "bluetooth/assets/settings-bluetooth.png", ICON_W, ICON_H)]
    for name in ("Radio", "ClickerOff", "SoundCheckOn", "MainMenu", "Reset"):
        info, grgba = load_osos(cat, fw_bytes, f"Settings_{name}_Image")
        assert (info["width"], info["height"]) == (ICON_W, ICON_H)
        glyphs.append([grgba[i] * grgba[i + 3] // 255 for i in range(0, len(grgba), 4)])
    glyphs.append(png_luma(EXT / "extension-info/assets/extensions.png", ICON_W, ICON_H))
    glyphs.append(png_luma(ROOT / "repriseos-main/payload/rvx/assets/settings-info.png", ICON_W, ICON_H))
    # The firmware has no icon for turning off, so the usual sign for it is
    # drawn on the tile, with the reflection the other glyphs have: each row
    # below the tile is the mirrored row, weakened as it is in the radio's.
    radio, power = glyphs[2], [0] * (ICON_W * ICON_H)
    mark = coverage(_power, 44)
    for y in range(44):
        for x in range(44):
            power[(y + 17) * ICON_W + x + 17] = mark[y * 44 + x] * 224 // 255
    for k in range(ICON_H - 78):
        whole = sum(radio[(77 - k) * ICON_W : (78 - k) * ICON_W])
        part = sum(radio[(78 + k) * ICON_W : (79 + k) * ICON_W]) / whole if whole > 255 else 0
        for x in range(ICON_W):
            power[(78 + k) * ICON_W + x] = round(power[(77 - k) * ICON_W + x] * min(part, 0.5))
    glyphs.append(power)

    info, yrgba = load_osos(cat, fw_bytes, "No_Content_Music_Video_Preview_Image")
    ytm_full = [yrgba[i] for i in range(0, len(yrgba), 4)]
    ytm = resample_mask(ytm_full, info["width"], info["height"], 58, 58)

    # Right pane backdrop: the right half (x 160-319, full height) of the real
    # OSOS sky, as the guest shows it beside a 160 px list. Measured on guest
    # frames 2026-12-22. The grid's outer samples sit on the pane's edges.
    info, bg = load_osos(cat, fw_bytes, "Background_LightBlue_Image")
    bg_w, bg_h = info["width"], info["height"]
    pane = []
    dw, dh, dbg = bitmaps.read_png((DARK_THEME / "background-dark-image.png").read_bytes())
    assert (dw, dh) == (bg_w, bg_h)
    pane_dark = []
    for gy in range(PANE_GRID_H):
        sy = round(gy * (bg_h - 1) / (PANE_GRID_H - 1))
        for gx in range(PANE_GRID_W):
            sx = bg_w // 2 + round(gx * (bg_w // 2 - 1) / (PANE_GRID_W - 1))
            i = (sy * bg_w + sx) * 4
            pane.append(rgb565(*bg[i : i + 3]))
            pane_dark.append(rgb565(*dbg[i : i + 3]))
    # The shadow the list casts on the pane: black, by column. The bitmap's
    # rows differ by one level at most, so one row stands for all of them.
    info, srgba = load_osos(cat, fw_bytes, "PreviewArea_Shadow_Image")
    shadow = [srgba[(120 * info["width"] + x) * 4 + 3] for x in range(info["width"])]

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

    # Text entry, the guest's own search bar: the glossy overlay it floats on and
    # the white field, each a 3-slice (its strip of letters and the blue chosen key
    # are the black option bar above); and the pictures of its Search page's rows.
    entry = []
    for base, names in (
        ("OVERLAY", ("Overlay_Left", "Overlay_Middle", "Overlay_Right")),
        ("FIELD", ("Input_Field_Left", "Input_Field_Middle", "Input_Field_Right")),
    ):
        for part, name in zip(("L", "M", "R"), names):
            info, rgba = load_osos(cat, fw_bytes, f"System_{name}_Image")
            w, h = info["width"], info["height"]
            col = range(w) if part != "M" else (w // 2,)        # one column is the whole middle
            at = [(y * w + x) * 4 for y in range(h) for x in col]
            if part == "L":
                entry += [f"#define IR_OSOS_{base}_CAP {w}", f"#define IR_OSOS_{base}_H {h}"]
            entry.append(arr_u16(f"IR_OSOS_{base}_{part}", [rgb565(*rgba[i : i + 3]) for i in at]))
            entry.append(arr_u8(f"IR_OSOS_{base}_{part}_A", [rgba[i + 3] for i in at]))
    for kind, name, dark_name in (("SEARCH", "Media_SearchProxy_Image", "media-search-proxy.png"),
                                  ("SONG", "Media_AudioProxy_Image", "media-audio-proxy.png"),
                                  ("PLAYLIST", "Media_PlaylistsProxy_Image", "media-playlists-proxy.png")):
        info, rgba = load_osos(cat, fw_bytes, name)
        size = info["width"]
        dark_px, _ = png_rgba(DARK_THEME / dark_name, size, size)
        if kind == "SEARCH":
            entry.append(f"#define IR_OSOS_TILE {size}")
        entry += [arr_u16(f"IR_OSOS_{kind}", [rgb565(*rgba[i : i + 3]) for i in range(0, len(rgba), 4)]),
                  arr_u16(f"IR_OSOS_{kind}_DARK", dark_px)]
    # The black tick and the white one have one shape.
    info, black = load_osos(cat, fw_bytes, "Settings_MainMenu_CheckmarkBlack_Image")
    _, white = load_osos(cat, fw_bytes, "Settings_MainMenu_CheckmarkWhite_Image")
    if black[3::4] != white[3::4]:
        raise ValueError("the black and the white tick differ in shape")
    entry += [f"#define IR_OSOS_TICK_W {info['width']}", f"#define IR_OSOS_TICK_H {info['height']}",
              arr_u8("IR_OSOS_TICK_A", list(black[3::4])), ""]

    # Real OSOS scrollbar 3-part bitmaps (Light from osos.bin, Dark from dark theme set).
    scroll_defs = []
    for part, osos_name, dark_name in (
        ("TOP", "System_ScrollbarTop_Image", "system-scrollbar-top.png"),
        ("CENTER", "System_ScrollbarCenter_Image", "system-scrollbar-center.png"),
        ("BOTTOM", "System_ScrollbarBottom_Image", "system-scrollbar-bottom.png"),
    ):
        info, srgba = load_osos(cat, fw_bytes, osos_name)
        sw, sh = info["width"], info["height"]
        lpx = [rgb565(*srgba[i : i + 3]) for i in range(0, len(srgba), 4)]
        la = [srgba[i + 3] for i in range(0, len(srgba), 4)]
        dpx, da = png_rgba(DARK_THEME / dark_name, sw, sh)
        scroll_defs += [
            f"#define IR_OSOS_SCROLL_{part}_W {sw}",
            f"#define IR_OSOS_SCROLL_{part}_H {sh}",
            arr_u16(f"IR_OSOS_SCROLL_{part}", lpx),
            arr_u8(f"IR_OSOS_SCROLL_{part}_A", la),
            arr_u16(f"IR_OSOS_SCROLL_DARK_{part}", dpx),
            arr_u8(f"IR_OSOS_SCROLL_DARK_{part}_A", da),
            "",
        ]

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
        arr_u16("IR_OSOS_TITLE_DARK", title_dark),
        "",
        f"#define IR_OSOS_BATT_W {bw}",
        f"#define IR_OSOS_BATT_H {bh}",
        "#define IR_OSOS_BATT_LEVELS_N 23",
        arr_u16("IR_OSOS_BATT_LEVELS", batt_px),
        arr_u8("IR_OSOS_BATT_LEVELS_A", batt_a),
        arr_u16("IR_OSOS_BATT_DARK_LEVELS", batt_dark_px),
        arr_u8("IR_OSOS_BATT_DARK_LEVELS_A", batt_dark_a),
        arr_u16("IR_OSOS_BATT_PLUG", extra["Plug"][0]),
        arr_u8("IR_OSOS_BATT_PLUG_A", extra["Plug"][1]),
        arr_u16("IR_OSOS_BATT_CHARGE", extra["Charge"][0]),
        arr_u8("IR_OSOS_BATT_CHARGE_A", extra["Charge"][1]),
        arr_u16("IR_OSOS_BATT_DARK_PLUG", extra_dark["Plug"][0]),
        arr_u8("IR_OSOS_BATT_DARK_PLUG_A", extra_dark["Plug"][1]),
        arr_u16("IR_OSOS_BATT_DARK_CHARGE", extra_dark["Charge"][0]),
        arr_u8("IR_OSOS_BATT_DARK_CHARGE_A", extra_dark["Charge"][1]),
        "",
        f"#define IR_OSOS_ICON_W {ICON_W}",
        f"#define IR_OSOS_ICON_H {ICON_H}",
        arr_u16("IR_OSOS_PANEL", panel),
        arr_u8("IR_OSOS_PANEL_A", panel_a),
        f"#define IR_OSOS_GLYPHS {len(glyphs)}",
        "static const uint8_t IR_OSOS_GLYPH[IR_OSOS_GLYPHS][IR_OSOS_ICON_W * IR_OSOS_ICON_H] = {",
        ",\n".join("{" + ",".join(str(v) for v in g) + "}" for g in glyphs),
        "};",
        "#define IR_OSOS_YTM_W 58",
        "#define IR_OSOS_YTM_H 58",
        arr_u8("IR_OSOS_YTM", ytm),
        "",
        f"#define IR_OSOS_PANE_W {PANE_GRID_W}",
        f"#define IR_OSOS_PANE_H {PANE_GRID_H}",
        arr_u16("IR_OSOS_PANE", pane),
        arr_u16("IR_OSOS_PANE_DARK", pane_dark),
        f"#define IR_OSOS_SHADOW_W {len(shadow)}",
        arr_u8("IR_OSOS_SHADOW", shadow),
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
    out += entry
    out += scroll_defs
    out.append("#endif")
    OUT.write_text("\n".join(out) + "\n")
    print(f"wrote {OUT} ({OUT.stat().st_size} bytes)")
    write_sky_art(cat, fw_bytes)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
