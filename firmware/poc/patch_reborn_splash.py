#!/usr/bin/env python3
"""Replace the top wordmark sprite inside the upstream Y2Linux reborn-splash
DRM binary with crisp "Iridium" branding while keeping all executable code,
DRM modeset, control socket, state files, phase table and status labels intact.
The wordmark carries no Reborn or Y2Linux subtitle.

Usage:
    python3 firmware/poc/patch_reborn_splash.py IN_BIN OUT_BIN [--preview-ppm OUT.ppm]
"""
from __future__ import annotations

import argparse
import re
import struct
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
FONT_H = HERE / "podium-ui-font.h"

BG_RGB = (6, 7, 10)        # #06070a, exact upstream splash clear color
WORDMARK_SLOT_MAX = 13464  # exact byte budget of sprite 0 in upstream binary
WORDMARK_W = 294
WORDMARK_H = 76


def _c_string_bytes(s: str) -> bytes:
    """Decode the escapes make-ui-font.py puts in a C string literal."""
    out = bytearray()
    i = 0
    simple = {"n": 10, "t": 9, "r": 13, "\\": 92, '"': 34, "'": 39, "a": 7, "b": 8, "f": 12, "v": 11}
    while i < len(s):
        c = s[i]
        if c != "\\":
            out.extend(c.encode("latin-1"))
            i += 1
            continue
        n = s[i + 1]
        if n in "01234567":
            j = i + 1
            digits = ""
            while j < len(s) and len(digits) < 3 and s[j] in "01234567":
                digits += s[j]
                j += 1
            out.append(int(digits, 8) & 0xFF)
            i = j
        elif n == "x":
            j = i + 2
            hx = ""
            while j < len(s) and s[j] in "0123456789abcdefABCDEF":
                hx += s[j]
                j += 1
            out.append(int(hx, 16) & 0xFF if hx else 0)
            i = j
        else:
            out.append(simple.get(n, ord(n)) & 0xFF)
            i += 2
    return bytes(out)


def _load_ui_title_font():
    """Parse UI_TITLE glyph bitmaps directly from podium-ui-font.h."""
    txt = FONT_H.read_text()
    # make-ui-font.py writes the bytes either as a C string literal
    # ("\230\377...") or as a numeric array ({ 0, 1, ... }).
    m_data = re.search(
        r"static const uint8_t UI_TITLE_data\[[^\]]*\]\s*=\s*(.*?);", txt, re.S
    )
    m_glyphs = re.search(
        r"static const struct ui_glyph UI_TITLE_glyphs\[\d+\]\s*=\s*\{(.*?)\};",
        txt,
        re.S,
    )
    if not m_data or not m_glyphs:
        raise RuntimeError(f"cannot parse UI_TITLE from {FONT_H}")
    body = m_data.group(1)
    if '"' in body:
        data = b"".join(_c_string_bytes(s) for s in re.findall(r'"((?:[^"\\]|\\.)*)"', body, re.S))
    else:
        data = bytes(int(x) for x in re.findall(r"-?\d+", body))
    glyph_body = re.sub(r"/\*.*?\*/", "", m_glyphs.group(1), flags=re.S)
    glyphs = []
    for g in re.findall(r"\{([^}]+)\}", glyph_body):
        nums = [int(x) for x in g.split(",")]
        glyphs.append(tuple(nums))  # (offset, w, h, left, top, advance)
    return data, glyphs


def _render_text_alpha(text: str, data: bytes, glyphs: list[tuple[int, ...]]) -> tuple[int, int, list[list[int]]]:
    """Rasterize ASCII text into a tight grayscale coverage buffer (0..255)."""
    x = 0
    min_y, max_y = 0, 0
    placed = []
    for ch in text:
        idx = ord(ch) - 32
        if idx < 0 or idx >= len(glyphs):
            idx = ord("?") - 32
        off, w, h, left, top, adv = glyphs[idx]
        placed.append((x + left, top, off, w, h))
        if top < min_y:
            min_y = top
        if top + h > max_y:
            max_y = top + h
        x += adv
    bw = max(1, x + 2)
    bh = max(1, max_y - min_y + 1)
    buf = [[0] * bw for _ in range(bh)]
    for gx, gy, off, w, h in placed:
        dy = gy - min_y
        for r in range(h):
            row = buf[dy + r]
            base = off + r * w
            for c in range(w):
                if 0 <= gx + c < bw:
                    val = data[base + c]
                    if val > row[gx + c]:
                        row[gx + c] = val
    return bw, bh, buf


def _blit_scaled(canvas, cw: int, ch: int, src, sw: int, sh: int,
                 dx: int, dy: int, scale: float, color: tuple[int, int, int]) -> None:
    """Bilinearly sample grayscale src into RGB canvas at (dx, dy) scaled by scale."""
    dw = max(1, int(round(sw * scale)))
    dh = max(1, int(round(sh * scale)))
    for oy in range(dh):
        cy = dy + oy
        if cy < 0 or cy >= ch:
            continue
        sy = (oy + 0.5) / scale - 0.5
        y0 = max(0, min(sh - 1, int(sy)))
        y1 = min(sh - 1, y0 + 1)
        fy = max(0.0, sy - y0)
        for ox in range(dw):
            cx = dx + ox
            if cx < 0 or cx >= cw:
                continue
            sx = (ox + 0.5) / scale - 0.5
            x0 = max(0, min(sw - 1, int(sx)))
            x1 = min(sw - 1, x0 + 1)
            fx = max(0.0, sx - x0)
            a00 = src[y0][x0]
            a10 = src[y0][x1]
            a01 = src[y1][x0]
            a11 = src[y1][x1]
            alpha = (a00 * (1 - fx) * (1 - fy) +
                     a10 * fx * (1 - fy) +
                     a01 * (1 - fx) * fy +
                     a11 * fx * fy)
            if alpha <= 2.0:
                continue
            t = min(1.0, alpha / 255.0)
            br, bg, bb = canvas[cy * cw + cx]
            cr, cg, cb = color
            canvas[cy * cw + cx] = (
                int(round(br * (1.0 - t) + cr * t)),
                int(round(bg * (1.0 - t) + cg * t)),
                int(round(bb * (1.0 - t) + cb * t)),
            )


def render_wordmark_rgb() -> list[tuple[int, int, int]]:
    """Build the 294x76 Iridium wordmark on #06070a with subtle blue accent."""
    data, glyphs = _load_ui_title_font()
    canvas = [BG_RGB] * (WORDMARK_W * WORDMARK_H)

    tw, th, tbuf = _render_text_alpha("Iridium", data, glyphs)
    scale = 1.85
    draw_w = int(round(tw * scale))
    draw_h = int(round(th * scale))
    dot_r = 4
    total_w = draw_w + dot_r * 2 + 8
    tx = (WORDMARK_W - total_w) // 2 + dot_r * 2 + 8
    ty = (WORDMARK_H - draw_h) // 2

    # Subtle Iridium blue circular badge to the left of the wordmark.
    dcx = (WORDMARK_W - total_w) // 2 + dot_r
    dcy = ty + int(round(draw_h * 0.52))
    for py in range(dcy - dot_r - 2, dcy + dot_r + 3):
        if py < 0 or py >= WORDMARK_H:
            continue
        for px in range(dcx - dot_r - 2, dcx + dot_r + 3):
            if px < 0 or px >= WORDMARK_W:
                continue
            dist = ((px - dcx) ** 2 + (py - dcy) ** 2) ** 0.5
            cov = max(0.0, min(1.0, (dot_r + 0.6 - dist)))
            if cov > 0.0:
                br, bg, bb = canvas[py * WORDMARK_W + px]
                canvas[py * WORDMARK_W + px] = (
                    int(round(br * (1 - cov) + 76 * cov)),
                    int(round(bg * (1 - cov) + 149 * cov)),
                    int(round(bb * (1 - cov) + 255 * cov)),
                )

    _blit_scaled(canvas, WORDMARK_W, WORDMARK_H, tbuf, tw, th, tx, ty, scale, (244, 245, 247))
    return canvas


def _encode_rle(pixels: list[tuple[int, int, int]]) -> bytes:
    """Encode RGB tuples into upstream [count, R, G, B] runs (1 <= count <= 255)."""
    out = bytearray()
    i, n = 0, len(pixels)
    while i < n:
        c = pixels[i]
        run = 1
        while i + run < n and run < 255 and pixels[i + run] == c:
            run += 1
        out.extend((run, c[0], c[1], c[2]))
        i += run
    return bytes(out)


def _locate_sprite_table(data: bytes) -> tuple[int, int]:
    """Find (table_off, payload_base) by validating the whole sprite table.

    The table has 19 sprites in older releases and 26 since the failure
    reason lines were added.  Its count is not hard-coded: try each count and
    keep the longest contiguous table whose RLE rows all decode to exactly
    w*h pixels.  Sprite 0's data length changes when the wordmark is branded,
    so the first four fields identify sprite 0 and its length is checked
    against the payload itself.
    """
    # Sprite 0 is <HHHHII = (93, 110, 294, 76, 0, dlen).  The dlen field is
    # deliberately not part of the search: the patched value is shorter.
    prefix = struct.pack("<HHHH", 93, 110, WORDMARK_W, WORDMARK_H)
    table_off = 0
    while True:
        table_off = data.find(prefix, table_off)
        if table_off < 0:
            break
        dlen = struct.unpack_from("<I", data, table_off + 12)[0]
        if 0 < dlen <= WORDMARK_SLOT_MAX and dlen % 4 == 0:
            best = None
            for count in range(1, 65):
                table_end = table_off + count * 16
                if table_end > len(data):
                    break
                entries = [struct.unpack_from("<HHHHII", data, table_off + i * 16)
                           for i in range(count)]
                for base in range(table_end, min(len(data), table_end + 32)):
                    ok = True
                    for _, _, w, h, doff, length in entries:
                        chunk = data[base + doff : base + doff + length]
                        if len(chunk) != length or length % 4 != 0 or sum(chunk[0::4]) != w * h:
                            ok = False
                            break
                    if ok:
                        if best is None or count > best[2]:
                            best = (table_off, base, count)
                        break
            if best is not None and best[2] >= 19:
                return best[0], best[1]
        table_off += 1
    raise RuntimeError("could not find and verify the splash sprite table")


def patch_bytes(data: bytes, preview_ppm: Path | None = None) -> bytes:
    """Return a copy of the upstream reborn-splash binary with sprite 0 branded
    for Iridium, keeping total size and every other section byte-identical."""
    if data[:4] != b"\x7fELF":
        raise RuntimeError("expected ELF binary for upstream reborn-splash")
    table_off, payload_base = _locate_sprite_table(data)
    pixels = render_wordmark_rgb()
    encoded = _encode_rle(pixels)
    if len(encoded) > WORDMARK_SLOT_MAX:
        raise RuntimeError(f"encoded wordmark ({len(encoded)} B) exceeds slot ({WORDMARK_SLOT_MAX} B)")

    out = bytearray(data)
    # Write RLE payload into sprite 0's original buffer slot and zero-pad remainder.
    out[payload_base : payload_base + len(encoded)] = encoded
    out[payload_base + len(encoded) : payload_base + WORDMARK_SLOT_MAX] = (
        b"\x00" * (WORDMARK_SLOT_MAX - len(encoded))
    )
    # Update only sprite 0's data_len field (table_off + 12).
    struct.pack_into("<I", out, table_off + 12, len(encoded))

    # Self-check decoded pixel count directly from the patched output buffer.
    _, _, w, h, doff, dlen = struct.unpack_from("<HHHHII", out, table_off)
    verify_chunk = out[payload_base + doff : payload_base + doff + dlen]
    if sum(verify_chunk[0::4]) != w * h:
        raise RuntimeError("self-check failed after patching wordmark")

    if preview_ppm is not None:
        raw = bytearray()
        for off in range(0, len(verify_chunk), 4):
            cnt, r, g, b = verify_chunk[off : off + 4]
            raw.extend(bytes((r, g, b)) * cnt)
        preview_ppm.write_bytes(f"P6 {w} {h} 255\n".encode() + bytes(raw))
    return bytes(out)


def main() -> int:
    ap = argparse.ArgumentParser(description="Brand upstream reborn-splash sprite 0 for Iridium")
    ap.add_argument("input", type=Path)
    ap.add_argument("output", type=Path)
    ap.add_argument("--preview-ppm", type=Path)
    args = ap.parse_args()
    patched = patch_bytes(args.input.read_bytes(), args.preview_ppm)
    args.output.write_bytes(patched)
    args.output.chmod(0o755)
    return 0


if __name__ == "__main__":
    sys.exit(main())
