#!/usr/bin/env python3
"""Rebuild the Y2 LOGO partition image with Iridium boot pictures.

The stock container is 39 zlib RGB565 pictures, table at offset 512. Slots
0 and 38 are the power-on wordmark. Slots 1-3, 25-35 and 37 are the
pre-kernel charging frames. This script keeps every other slot and writes
a 0x300000-byte logo.bin.

The stock logo.bin is not in git. Search:
  $IRIDIUM_STOCK_LOGO
  firmware/.cache/poc/logo-stock.bin
  ../y1-stock-rom/3.2.8/logo.bin

Usage:
    python3 firmware/poc/make-iridium-logo.py [--out logo.bin] [--preview DIR]
"""
from __future__ import annotations

import argparse
import math
import os
import re
import struct
import sys
import zlib
from pathlib import Path

if sys.version_info < (3, 10):
    for cand in ("/opt/homebrew/bin/python3.12", "python3.12"):
        try:
            os.execvp(cand, [cand, *sys.argv])
        except OSError:
            continue

ROOT = Path(__file__).resolve().parents[2]
HERE = Path(__file__).resolve().parent
LOGO_SIZE = 0x300000
W, H = 480, 360
SW, SH = 320, 240
BAR_H = 30
CYL_MID = 59
MAGIC = 0x58881688

sys.path.insert(0, str(ROOT / "repriseOS-extensions/themes"))
from rvt import bitmaps, catalog  # noqa: E402


def stock_logo() -> Path:
    env = os.environ.get("IRIDIUM_STOCK_LOGO")
    cands = []
    if env:
        cands.append(Path(env))
    cands += [
        ROOT / "firmware/.cache/poc/logo-stock.bin",
        ROOT.parent / "y1-stock-rom/3.2.8/logo.bin",
    ]
    for p in cands:
        if p.is_file() and p.stat().st_size == LOGO_SIZE:
            return p
    raise SystemExit("stock logo.bin not found (set IRIDIUM_STOCK_LOGO)")


def parse(blob: bytes):
    if struct.unpack_from("<I", blob, 0)[0] != MAGIC:
        raise SystemExit("logo.bin: bad magic")
    count = struct.unpack_from("<I", blob, 512)[0]
    total = struct.unpack_from("<I", blob, 516)[0]
    offs = [struct.unpack_from("<I", blob, 520 + 4 * i)[0] for i in range(count)]
    pics = []
    for i, off in enumerate(offs):
        end = offs[i + 1] if i + 1 < count else total
        pics.append(zlib.decompress(blob[512 + off : 512 + end]))
    return pics


def pack(pics: list[bytes]) -> bytes:
    payloads = [zlib.compress(p, 9) for p in pics]
    table_bytes = 8 + 4 * len(payloads)
    offs = []
    cursor = table_bytes
    body = bytearray()
    for raw in payloads:
        offs.append(cursor)
        body += raw
        cursor += len(raw)
    total = table_bytes + len(body)
    out = bytearray(LOGO_SIZE)
    struct.pack_into("<I", out, 0, MAGIC)
    struct.pack_into("<I", out, 4, total)
    out[8:12] = b"LOGO"
    struct.pack_into("<I", out, 512, len(pics))
    struct.pack_into("<I", out, 516, total)
    for i, off in enumerate(offs):
        struct.pack_into("<I", out, 520 + 4 * i, off)
    out[512 + table_bytes : 512 + table_bytes + len(body)] = body
    return bytes(out)


def rgb565(r, g, b) -> int:
    return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)


_BAYER4 = (
    0, 8, 2, 10,
    12, 4, 14, 6,
    3, 11, 1, 9,
    15, 7, 13, 5,
)


def frame_from_rgb(rgb: bytes) -> bytes:
    """480x360 RGB888 to RGB565 little-endian with unbiased 4x4 Bayer dithering."""
    out = bytearray(W * H * 2)
    bayer = _BAYER4
    for y in range(H):
        row_b = (y & 3) << 2
        row_off = y * W
        for x in range(W):
            d = bayer[row_b | (x & 3)]
            idx = row_off + x
            p = idx * 3
            r = min(255, rgb[p] + (d >> 1))
            g = min(255, rgb[p + 1] + (d >> 2))
            b = min(255, rgb[p + 2] + (d >> 1))
            v = ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)
            out[idx * 2] = v & 0xff
            out[idx * 2 + 1] = v >> 8
    return bytes(out)


def load_boot_assets():
    """Parse native 480x360 wordmark RLE and font tables from iridium-boot-art.h."""
    txt = (HERE / "iridium-boot-art.h").read_text()

    def define_int(name: str) -> int:
        m = re.search(rf"#define\s+{name}\s+(\d+)", txt)
        if not m:
            raise SystemExit(f"missing {name} in iridium-boot-art.h")
        return int(m.group(1))

    def byte_array(name: str) -> bytes:
        m = re.search(rf"static const unsigned char {name}\[\d+\]\s*=\s*\{{(.*?)\}};", txt, re.S)
        if not m:
            raise SystemExit(f"missing {name} in iridium-boot-art.h")
        return bytes(int(x, 0) for x in re.findall(r"0x[0-9a-fA-F]+|\d+", m.group(1)))

    def glyph_table(name: str):
        m = re.search(rf"static const struct ir_logo_glyph {name}_glyphs\[\d+\]\s*=\s*\{{(.*?)\}};", txt, re.S)
        if not m:
            raise SystemExit(f"missing {name}_glyphs in iridium-boot-art.h")
        glyphs = []
        for g in re.findall(r"\{([^}]+)\}", m.group(1)):
            glyphs.append(tuple(int(x) for x in g.split(",")))
        return byte_array(f"{name}_data"), glyphs

    wm_w = define_int("IR_BOOT_WORDMARK_480_W")
    wm_h = define_int("IR_BOOT_WORDMARK_480_H")
    wm_rle = byte_array("ir_boot_wordmark_480_rle")
    title_font = glyph_table("IR_LOGO_TITLE_480")
    sub_font = glyph_table("IR_LOGO_SUB_480")
    logo = (define_int("IR_BOOT_LOGO_X"), define_int("IR_BOOT_LOGO_Y"),
            define_int("IR_BOOT_LOGO_W"), define_int("IR_BOOT_LOGO_H"),
            byte_array("ir_boot_logo_rle"))
    return (wm_w, wm_h, wm_rle), title_font, sub_font, logo


def load_osos_title_bar() -> list[tuple[int, int, int]]:
    """Build 30 rows of RGB from IR_OSOS_TITLE (20 rows) with a crisp 1 px bottom rule."""
    txt = (HERE / "iridium-osos-art.h").read_text()
    m = re.search(r"IR_OSOS_TITLE\[6400\]\s*=\s*\{(.*?)\};", txt, re.S)
    if not m:
        raise SystemExit("missing IR_OSOS_TITLE in iridium-osos-art.h")
    vals = [int(x, 16) for x in re.findall(r"0x[0-9a-fA-F]+", m.group(1))]
    rows20 = []
    for y in range(20):
        v = vals[y * SW]
        r = (v >> 11) & 31
        g = (v >> 5) & 63
        b = v & 31
        rows20.append(((r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2)))
    bar = []
    for y in range(BAR_H - 1):
        sy = y * 18.0 / (BAR_H - 2)
        y0 = int(sy)
        y1 = min(18, y0 + 1)
        fy = sy - y0
        c0, c1 = rows20[y0], rows20[y1]
        bar.append(tuple(int(round(c0[c] * (1.0 - fy) + c1[c] * fy)) for c in range(3)))
    bar.append(rows20[19])
    return bar


def draw_text_480(rgb: bytearray, font, text: str, cx: int, baseline_y: int, color: tuple[int, int, int]) -> None:
    data, glyphs = font
    adv_total = sum(glyphs[max(0, min(len(glyphs) - 1, ord(ch) - 32))][5] for ch in text)
    pen_x = cx - adv_total // 2
    for ch in text:
        idx = ord(ch) - 32
        if idx < 0 or idx >= len(glyphs):
            idx = ord("?") - 32
        off, gw, gh, left, top, adv = glyphs[idx]
        gx0 = pen_x + left
        gy0 = baseline_y + top
        for r in range(gh):
            py = gy0 + r
            if not (0 <= py < H):
                continue
            row_off = off + r * gw
            for c in range(gw):
                px = gx0 + c
                if not (0 <= px < W):
                    continue
                a = data[row_off + c]
                if not a:
                    continue
                i = (py * W + px) * 3
                ia = 255 - a
                rgb[i] = (rgb[i] * ia + color[0] * a + 127) // 255
                rgb[i + 1] = (rgb[i + 1] * ia + color[1] * a + 127) // 255
                rgb[i + 2] = (rgb[i + 2] * ia + color[2] * a + 127) // 255
        pen_x += adv


def blit_rle_480(rgb: bytearray, rle: bytes, rw: int, rh: int, x0: int, y0: int) -> None:
    pos = 0
    total = rw * rh
    for off in range(0, len(rle), 5):
        if pos >= total:
            break
        cnt, r, g, b, a = rle[off : off + 5]
        if a == 0:
            pos += cnt
            continue
        ia = 255 - a
        for _ in range(cnt):
            if pos >= total:
                break
            dx = x0 + pos % rw
            dy = y0 + pos // rw
            if 0 <= dx < W and 0 <= dy < H:
                i = (dy * W + dx) * 3
                rgb[i] = (rgb[i] * ia + r * a + 127) // 255
                rgb[i + 1] = (rgb[i + 1] * ia + g * a + 127) // 255
                rgb[i + 2] = (rgb[i + 2] * ia + b * a + 127) // 255
            pos += 1


def load_sky_320() -> bytes:
    sky_path = HERE / "assets/classic-boot/background-320x240.png"
    w, h, rgba = bitmaps.read_png(sky_path.read_bytes())
    if (w, h) != (SW, SH):
        raise SystemExit(f"unexpected sky size {w}x{h}")
    rgb = bytearray(SW * SH * 3)
    for i in range(SW * SH):
        rgb[i * 3 : i * 3 + 3] = rgba[i * 4 : i * 4 + 3]
    return bytes(rgb)


def _bilinear_taps(dst_n: int, src_n: int):
    taps = []
    for i in range(dst_n):
        u = (i + 0.5) * src_n / dst_n - 0.5
        if u < 0.0:
            u = 0.0
        elif u > src_n - 1:
            u = float(src_n - 1)
        i0 = min(src_n - 2, int(u))
        f = max(0, min(256, int(round((u - i0) * 256.0))))
        taps.append((i0, i0 + 1, f, 256 - f))
    return taps


_XTAPS = _bilinear_taps(W, SW)
_YTAPS = _bilinear_taps(H, SH)


def scale_bilinear(src: bytes, y_start: int = 0, y_end: int = H,
                   x_start: int = 0, x_end: int = W, base: bytes | None = None) -> bytearray:
    """Smooth 320x240 -> 480x360 bilinear RGB scaler (precomputed Q8 taps)."""
    inter = bytearray(SH * W * 3)
    sy0 = max(0, y_start * SH // H - 1)
    sy1 = min(SH, y_end * SH // H + 2)
    xtaps = _XTAPS[x_start:x_end]
    for y in range(sy0, sy1):
        srow = y * SW * 3
        drow = y * W * 3
        for ox, (i0, i1, f, g) in enumerate(xtaps):
            p0 = srow + i0 * 3
            p1 = srow + i1 * 3
            d = drow + (x_start + ox) * 3
            inter[d] = (src[p0] * g + src[p1] * f + 128) >> 8
            inter[d + 1] = (src[p0 + 1] * g + src[p1 + 1] * f + 128) >> 8
            inter[d + 2] = (src[p0 + 2] * g + src[p1 + 2] * f + 128) >> 8
    out = bytearray(base) if base is not None else bytearray(W * H * 3)
    row_bytes = (x_end - x_start) * 3
    x_off = x_start * 3
    for y in range(y_start, y_end):
        j0, j1, f, g = _YTAPS[y]
        r0 = j0 * W * 3 + x_off
        r1 = j1 * W * 3 + x_off
        drow = y * W * 3 + x_off
        for i in range(row_bytes):
            out[drow + i] = (inter[r0 + i] * g + inter[r1 + i] * f + 128) >> 8
    return out


def ellipsis_480(rgb: bytearray, cx: int, cy: int) -> None:
    """Three clean white dots centred on the boot throbber centre.

    Matches ir_boot_ellipsis() at 320x240 (radius 1.5 px, 7 px pitch) scaled
    1.5x to the 480x360 LOGO frames: radius 2.25 px, 10.5 px pitch. The
    half-pixel dot centres are rendered with 4x4 supersampled coverage so the
    pitch is 10.5 px and the edges stay smooth.
    """
    r = 2.25
    ss = 4
    centres = (cx - 10.5, float(cx), cx + 10.5)
    samples = [(i + 0.5) / ss - 0.5 for i in range(ss)]
    for y in range(cy - 4, cy + 5):
        for x in range(cx - 14, cx + 15):
            if not (0 <= x < W and 0 <= y < H):
                continue
            cover = 0.0
            for oy in samples:
                py = y + oy
                for ox in samples:
                    px = x + ox
                    d = min(math.hypot(px - dcx, py - cy) for dcx in centres)
                    cover += max(0.0, min(1.0, r + 0.5 - d))
            a = int(round(cover * 255.0 / (ss * ss)))
            if a <= 0:
                continue
            i = (y * W + x) * 3
            for ch in range(3):
                rgb[i + ch] = (rgb[i + ch] * (255 - a) + 255 * a + 127) // 255


def wordmark_frame(sky480: bytes, wm480, sub_font) -> bytes:
    wm_w, wm_h, wm_rle = wm480
    rgb = bytearray(sky480)
    blit_rle_480(rgb, wm_rle, wm_w, wm_h, (W - wm_w) // 2, 150 - wm_h // 2)
    ellipsis_480(rgb, W // 2, 261)          # where the boot throbber turns
    return frame_from_rgb(bytes(rgb))


def apple_frame(sky320: bytes, logo) -> bytes:
    """Clean 1:1 Classic Apple-logo startup frame for single-firmware builds."""
    lx0, ly0, lw, lh, rle = logo
    rgb = bytearray(sky320)
    pos = 0
    total = lw * lh
    for off in range(0, len(rle), 5):
        if pos >= total:
            break
        cnt, r, g, b, a = rle[off : off + 5]
        if a == 0:
            pos += cnt
            continue
        ia = 255 - a
        for _ in range(cnt):
            if pos >= total:
                break
            dx = lx0 + pos % lw
            dy = ly0 + pos // lw
            if 0 <= dx < SW and 0 <= dy < SH:
                i = (dy * SW + dx) * 3
                rgb[i] = (rgb[i] * ia + r * a + 127) // 255
                rgb[i + 1] = (rgb[i + 1] * ia + g * a + 127) // 255
                rgb[i + 2] = (rgb[i + 2] * ia + b * a + 127) // 255
            pos += 1
    rgb480 = scale_bilinear(bytes(rgb))
    ellipsis_480(rgb480, W // 2, 261)       # where the boot throbber turns
    return frame_from_rgb(bytes(rgb480))


def decode_named(cat, fw, name):
    for a in cat.assets:
        if a["name"] == name:
            data = fw[a["offset"] : a["offset"] + a["bytes"]]
            if zlib.crc32(data) != a["crc32"]:
                raise ValueError(name)
            return a["width"], a["height"], bitmaps.decode_pixels(a, data[a["data_offset"] :])
    raise KeyError(name)


def blit(dst, dw, dh, src, sw, sh, x0, y0, mask=False, ink=(0, 0, 0)):
    for y in range(sh):
        for x in range(sw):
            i = (y * sw + x) * 4
            r, g, b, a = src[i : i + 4]
            if mask:
                a = max(r, g, b)
                if a:
                    a = min(255, (a * 192 + 76) // 153)
                r, g, b = ink
            if a == 0:
                continue
            dx, dy = x0 + x, y0 + y
            if not (0 <= dx < dw and 0 <= dy < dh):
                continue
            j = (dy * dw + dx) * 3
            ia = 255 - a
            dst[j] = (dst[j] * ia + r * a + 127) // 255
            dst[j + 1] = (dst[j + 1] * ia + g * a + 127) // 255
            dst[j + 2] = (dst[j + 2] * ia + b * a + 127) // 255


def charge_frame_480(sky320: bytes, title_font, parts, bar_rgba, title: str,
                     stage: int, charged: bool, critical: bool) -> bytes:
    """Exact OSOS 2.0.5 charging layout at 320x240, scaled to LOGO 480x360."""
    bw, bh, bar = bar_rgba
    rgb320 = bytearray(sky320)
    blit(rgb320, SW, SH, bar, bw, bh, 0, 0)
    if critical:
        cw, ch, cr = parts["critical"]
        blit(rgb320, SW, SH, cr, cw, ch, (SW - cw) // 2, 48)
    else:
        x, y = 60, 63
        mid_x, right_x, mid_tiles = 98, 221, 16
        ew, eh, er = parts["empty_cap_l"]
        blit(rgb320, SW, SH, er, ew, eh, x, y)
        mw, mh, mr = parts["empty_mid"]
        for k in range(mid_tiles):
            blit(rgb320, SW, SH, mr, mw, mh, mid_x + k * mw, y)
        rw, rh, rr = parts["empty_cap_r"]
        blit(rgb320, SW, SH, rr, rw, rh, right_x, y)
        if stage != 4:
            gw, gh, gr = parts["green_cap_l"]
            blit(rgb320, SW, SH, gr, gw, gh, x, y)
            gmw, gmh, gmr = parts["green_mid"]
            if stage >= 3:
                for k in range(mid_tiles):
                    blit(rgb320, SW, SH, gmr, gmw, gmh, mid_x + k * gmw, y)
                cw, ch, cr = parts["green_cap_r"]
                blit(rgb320, SW, SH, cr, cw, ch, right_x, y)
            else:
                cap_x = (109, 157, 200)[max(0, min(2, stage))]
                tiles = (cap_x - mid_x + gmw - 1) // gmw
                for k in range(min(mid_tiles, tiles)):
                    blit(rgb320, SW, SH, gmr, gmw, gmh, mid_x + k * gmw, y)
                cw, ch, cr = parts["green_mid_cap"]
                blit(rgb320, SW, SH, cr, cw, ch, cap_x, y)
        if charged:
            pw, ph, pr = parts["plug"]
            blit(rgb320, SW, SH, pr, pw, ph, 137, 106, mask=True)
        else:
            bw_b, bh_b, br = parts["bolt"]
            blit(rgb320, SW, SH, br, bw_b, bh_b, 151, 92, mask=True)
    rgb480 = scale_bilinear(bytes(rgb320))
    draw_text_480(rgb480, title_font, title, W // 2, 21, (210, 210, 210))
    return bytes(rgb480)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--out", type=Path, default=HERE / "logo.bin")
    ap.add_argument("--preview", type=Path, default=None)
    ap.add_argument("--brand", choices=("iridium", "apple"), default="iridium",
                    help="power-on brand: full Iridium wordmark or clean Classic Apple logo")
    args = ap.parse_args()

    src = stock_logo().read_bytes()
    pics = parse(src)
    if len(pics) != 39 or len(pics[0]) != W * H * 2:
        raise SystemExit(f"unexpected logo layout: {len(pics)} pics, slot0 {len(pics[0])}")

    sky320 = load_sky_320()
    sky480 = bytes(scale_bilinear(sky320))
    wm480, title_font, sub_font, apple_logo = load_boot_assets()

    if args.brand == "apple":
        mark = apple_frame(sky320, apple_logo)
    else:
        mark = wordmark_frame(sky480, wm480, sub_font)
    pics[0] = mark
    pics[38] = mark

    cat = catalog.load()
    fw = (ROOT / "firmware/guest/classic-2.0.5/osos.bin").read_bytes()
    names = {
        "empty_cap_l": "ChargingMode_Image_Empty_CapLeft",
        "empty_cap_r": "ChargingMode_Image_Empty_CapRight",
        "empty_mid": "ChargingMode_Image_Empty_Middle",
        "green_cap_l": "ChargingMode_Image_Green_CapLeft",
        "green_cap_r": "ChargingMode_Image_Green_CapRight",
        "green_mid": "ChargingMode_Image_Green_Middle",
        "green_mid_cap": "ChargingMode_Image_Green_Middle_Cap",
        "bolt": "ChargingMode_Image_ToggleCharging",
        "plug": "ChargingMode_Image_ToggleCharged",
        "critical": "ChargingMode_Image_Critical",
    }
    parts = {k: decode_named(cat, fw, n) for k, n in names.items()}
    bar_rgba = decode_named(cat, fw, "NowPlaying_StatusBar_Image")

    crit480 = charge_frame_480(sky320, title_font, parts, bar_rgba, "Connect to Power", 4, False, True)
    frames_rgb = {
        1: crit480,
        2: charge_frame_480(sky320, title_font, parts, bar_rgba, "Charging", 0, False, False),
        3: crit480,
        35: charge_frame_480(sky320, title_font, parts, bar_rgba, "Charging", 0, False, False),
        37: charge_frame_480(sky320, title_font, parts, bar_rgba, "Charged", 3, True, False),
    }
    cycle = (0, 1, 2, 3, 4)
    for i, slot in enumerate(range(25, 35)):
        frames_rgb[slot] = charge_frame_480(sky320, title_font, parts, bar_rgba, "Charging",
                                          cycle[i % len(cycle)], False, False)

    for slot, rgb480 in frames_rgb.items():
        pics[slot] = frame_from_rgb(rgb480)
        if args.preview:
            args.preview.mkdir(parents=True, exist_ok=True)
            rgba = bytearray(W * H * 4)
            for i in range(W * H):
                rgba[i * 4 : i * 4 + 3] = rgb480[i * 3 : i * 3 + 3]
                rgba[i * 4 + 3] = 255
            (args.preview / f"slot-{slot:02d}.png").write_bytes(bitmaps.write_png(W, H, bytes(rgba)))

    if args.preview:
        args.preview.mkdir(parents=True, exist_ok=True)
        rgba = bytearray(W * H * 4)
        for i in range(W * H):
            v = struct.unpack_from("<H", mark, i * 2)[0]
            rgba[i * 4] = ((v >> 11) & 31) * 255 // 31
            rgba[i * 4 + 1] = ((v >> 5) & 63) * 255 // 63
            rgba[i * 4 + 2] = (v & 31) * 255 // 31
            rgba[i * 4 + 3] = 255
        (args.preview / "slot-00.png").write_bytes(bitmaps.write_png(W, H, bytes(rgba)))

    out = pack(pics)
    args.out.write_bytes(out)
    again = parse(out)
    if again != pics:
        raise SystemExit("logo.bin did not round-trip")
    print(f"{args.out}: {len(out)} bytes, slots 0/38 {args.brand}, charging slots Classic")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
