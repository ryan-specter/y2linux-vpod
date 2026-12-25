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
import os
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


def frame_from_rgb(rgb: bytes) -> bytes:
    """480x360 RGB888 to RGB565 little-endian."""
    out = bytearray(W * H * 2)
    for i in range(W * H):
        v = rgb565(rgb[i * 3], rgb[i * 3 + 1], rgb[i * 3 + 2])
        struct.pack_into("<H", out, i * 2, v)
    return bytes(out)


def load_font():
    sys.path.insert(0, str(HERE))
    import patch_reborn_splash as splash

    return splash._load_ui_title_font()


def draw_text(rgb: bytearray, text: str, cx: int, cy: int, scale: int, color):
    data, glyphs = load_font()
    sys.path.insert(0, str(HERE))
    import patch_reborn_splash as splash

    tw, th, buf = splash._render_text_alpha(text, data, glyphs)
    x0 = cx - (tw * scale) // 2
    y0 = cy - (th * scale) // 2
    for y in range(th):
        for x in range(tw):
            a = buf[y][x]
            if not a:
                continue
            for sy in range(scale):
                for sx in range(scale):
                    px, py = x0 + x * scale + sx, y0 + y * scale + sy
                    if 0 <= px < W and 0 <= py < H:
                        i = (py * W + px) * 3
                        for c in range(3):
                            rgb[i + c] = (rgb[i + c] * (255 - a) + color[c] * a) // 255


def wordmark_frame(navy: tuple[int, int, int]) -> bytes:
    rgb = bytearray(bytes(navy) * (W * H))
    draw_text(rgb, "Iridium", W // 2, H // 2 - 18, 3, (255, 255, 255))
    draw_text(rgb, "Powered by Y2Linux", W // 2, H // 2 + 36, 1, (180, 190, 210))
    return frame_from_rgb(bytes(rgb))


def decode_named(cat, fw, name):
    for a in cat.assets:
        if a["name"] == name:
            data = fw[a["offset"] : a["offset"] + a["bytes"]]
            if zlib.crc32(data) != a["crc32"]:
                raise ValueError(name)
            return a["width"], a["height"], bitmaps.decode_pixels(a, data[a["data_offset"] :])
    raise KeyError(name)


def blit(dst, dw, dh, src, sw, sh, x0, y0, mask=False, ink=(42, 42, 42)):
    for y in range(sh):
        for x in range(sw):
            i = (y * sw + x) * 4
            r, g, b, a = src[i : i + 4]
            if mask:
                a = max(r, g, b)
                r, g, b = ink
            if a == 0:
                continue
            dx, dy = x0 + x, y0 + y
            if not (0 <= dx < dw and 0 <= dy < dh):
                continue
            j = (dy * dw + dx) * 3
            for c, fv in enumerate((r, g, b)):
                dst[j + c] = (dst[j + c] * (255 - a) + fv * a) // 255


def scale_nn(src, sw, sh, dw, dh) -> bytes:
    out = bytearray(dw * dh * 3)
    for y in range(dh):
        sy = y * sh // dh
        for x in range(dw):
            sx = x * sw // dw
            out[(y * dw + x) * 3 : (y * dw + x) * 3 + 3] = src[(sy * sw + sx) * 3 : (sy * sw + sx) * 3 + 3]
    return bytes(out)


def charge_frame_320(parts, title: str, fill: int, charged: bool, critical: bool) -> bytes:
    sky_path = HERE / "assets/classic-boot/background-320x240.png"
    # background PNG is RGB; read with rvt if possible, else raw zlib PNG.
    w, h, rgba = bitmaps.read_png(sky_path.read_bytes())
    rgb = bytearray(w * h * 3)
    for i in range(w * h):
        rgb[i * 3 : i * 3 + 3] = rgba[i * 4 : i * 4 + 3]
    # title bar: dark strip
    for y in range(20):
        for x in range(320):
            i = (y * 320 + x) * 3
            rgb[i : i + 3] = bytes((236, 236, 236))
    # title text at 240p scale 1
    # reuse wordmark drawer on a 320 canvas by temporarily... keep simple ASCII via font
    data, glyphs = load_font()
    import patch_reborn_splash as splash

    tw, th, buf = splash._render_text_alpha(title, data, glyphs)
    x0 = 160 - tw // 2
    y0 = 3
    for y in range(th):
        for x in range(tw):
            a = buf[y][x]
            if not a:
                continue
            px, py = x0 + x, y0 + y
            if 0 <= px < 320 and 0 <= py < 20:
                i = (py * 320 + px) * 3
                for c in range(3):
                    rgb[i + c] = (rgb[i + c] * (255 - a)) // 255

    if critical:
        cw, ch, cr = parts["critical"]
        blit(rgb, 320, 240, cr, cw, ch, (320 - cw) // 2, 48)
        return bytes(rgb)

    bat_w = parts["empty_cap_l"][0] + 96 + parts["empty_cap_r"][0]
    x = (320 - bat_w) // 2
    y = 72
    ew, eh, er = parts["empty_cap_l"]
    blit(rgb, 320, 240, er, ew, eh, x, y)
    mw, mh, mr = parts["empty_mid"]
    for dx in range(0, 96, mw):
        blit(rgb, 320, 240, mr, mw, mh, x + ew + dx, y)
    rw, rh, rr = parts["empty_cap_r"]
    blit(rgb, 320, 240, rr, rw, rh, x + ew + 96, y)
    if fill > 0:
        gw, gh, gr = parts["green_cap_l"]
        blit(rgb, 320, 240, gr, gw, gh, x, y)
        inner = min(96, max(0, fill - gw))
        gmw, gmh, gmr = parts["green_mid"]
        for dx in range(0, inner, gmw):
            blit(rgb, 320, 240, gmr, gmw, gmh, x + gw + dx, y)
        if fill >= bat_w:
            cw, ch, cr = parts["green_cap_r"]
            blit(rgb, 320, 240, cr, cw, ch, x + gw + 96, y)
        else:
            cw, ch, cr = parts["green_mid_cap"]
            blit(rgb, 320, 240, cr, cw, ch, x + gw + inner, y)
    if charged:
        pw, ph, pr = parts["plug"]
        blit(rgb, 320, 240, pr, pw, ph, x + (bat_w - pw) // 2, y + (eh - ph) // 2, mask=True)
    else:
        bw, bh, br = parts["bolt"]
        blit(rgb, 320, 240, br, bw, bh, x + (bat_w - bw) // 2, y + (eh - bh) // 2, mask=True)
    return bytes(rgb)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--out", type=Path, default=HERE / "logo.bin")
    ap.add_argument("--preview", type=Path, default=None)
    args = ap.parse_args()

    src = stock_logo().read_bytes()
    pics = parse(src)
    if len(pics) != 39 or len(pics[0]) != W * H * 2:
        raise SystemExit(f"unexpected logo layout: {len(pics)} pics, slot0 {len(pics[0])}")

    # Navy from the stock wordmark's corner.
    navy565 = struct.unpack_from("<H", pics[0], 0)[0]
    navy = (((navy565 >> 11) & 31) * 255 // 31,
            ((navy565 >> 5) & 63) * 255 // 63,
            (navy565 & 31) * 255 // 31)
    mark = wordmark_frame(navy)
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

    bat_w = parts["empty_cap_l"][0] + 96 + parts["empty_cap_r"][0]
    frames = {
        1: charge_frame_320(parts, "Connect to Power", 0, False, True),
        2: charge_frame_320(parts, "Charging", parts["green_cap_l"][0] + 8, False, False),
        3: charge_frame_320(parts, "Connect to Power", 0, False, True),
        35: charge_frame_320(parts, "Charging", parts["green_cap_l"][0] + 16, False, False),
        37: charge_frame_320(parts, "Charged", bat_w, True, False),
    }
    for i, slot in enumerate(range(25, 35)):
        fill = parts["green_cap_l"][0] + 8 + i * 8
        frames[slot] = charge_frame_320(parts, "Charging", fill, False, False)

    for slot, rgb320 in frames.items():
        pics[slot] = frame_from_rgb(scale_nn(rgb320, 320, 240, W, H))
        if args.preview:
            args.preview.mkdir(parents=True, exist_ok=True)
            rgba = bytearray(W * H * 4)
            scaled = scale_nn(rgb320, 320, 240, W, H)
            for i in range(W * H):
                rgba[i * 4 : i * 4 + 3] = scaled[i * 3 : i * 3 + 3]
                rgba[i * 4 + 3] = 255
            (args.preview / f"slot-{slot:02d}.png").write_bytes(bitmaps.write_png(W, H, bytes(rgba)))

    if args.preview:
        args.preview.mkdir(parents=True, exist_ok=True)
        rgba = bytearray(W * H * 4)
        # decode wordmark back to RGB for preview
        for i in range(W * H):
            v = struct.unpack_from("<H", mark, i * 2)[0]
            rgba[i * 4] = ((v >> 11) & 31) * 255 // 31
            rgba[i * 4 + 1] = ((v >> 5) & 63) * 255 // 63
            rgba[i * 4 + 2] = (v & 31) * 255 // 31
            rgba[i * 4 + 3] = 255
        (args.preview / "slot-00.png").write_bytes(bitmaps.write_png(W, H, bytes(rgba)))

    out = pack(pics)
    args.out.write_bytes(out)
    # Round-trip: every slot decompresses to the picture we packed.
    again = parse(out)
    if again != pics:
        raise SystemExit("logo.bin did not round-trip")
    print(f"{args.out}: {len(out)} bytes, slots 0/38 Iridium, charging slots Classic")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
