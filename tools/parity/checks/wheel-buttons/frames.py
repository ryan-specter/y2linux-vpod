#!/usr/bin/env python3
"""Frame and trace analysis helpers for the wheel-buttons parity check.

Pure standard library: RGB565 guest frames (320x240 IPF1 payloads) are
analysed directly and written as PNG without Pillow or ffmpeg, so the check
runs anywhere python3 runs.

Frame layout (docs/PLATFORMS.md): 320x240 RGB565 little-endian.
Runner trace lines (WHEEL_TRACE=1 in firmware/runner/s5l8702.c):
    wheel: key e touch=... queue=... move=... unread=... next=... now=...
    wheel: emit c018001a pos=24 touch=1 queue=0
    wheel: read data c018001a pos=24 t=...
    wheel: touch wire 12 raw 9
    wheel: touch lift
    key: present 94 ms after the key
Packet bits: 8..12 button mask (Select, Next, Prev, Play, Menu), 16..25 ring
position, bit 30 touch.
"""
from __future__ import annotations

import struct
import zlib
from array import array
from pathlib import Path

W, H = 320, 240
FRAME_BYTES = W * H * 2
FRAME_MAGIC = 0x31465049  # "IPF1"
EVENT_MAGIC = 0x31455049  # "IPE1"
HEADER = 16

BUTTON_BITS = (
    (0x01, "select"),
    (0x02, "next"),
    (0x04, "prev"),
    (0x08, "play"),
    (0x10, "menu"),
)
TOUCH_BIT = 0x40000000
POS_SHIFT = 16
POS_MASK = 0x3FF


def rgb565_rgb(payload: bytes, x: int, y: int):
    off = (y * W + x) * 2
    p = payload[off] | (payload[off + 1] << 8)
    return (
        ((p >> 11) & 0x1F) * 255 // 31,
        ((p >> 5) & 0x3F) * 255 // 63,
        (p & 0x1F) * 255 // 31,
    )


def distinct_colors(payload: bytes, sample: int = 20000) -> int:
    n = len(payload) // 2
    step = max(1, n // sample)
    return len({payload[2 * i] | (payload[2 * i + 1] << 8) for i in range(0, n, step)})


def _as_u16(payload: bytes):
    a = array("H")
    a.frombytes(payload[:FRAME_BYTES])
    return a


def diff_pixels(a: bytes, b: bytes, box=None) -> int:
    """Count pixels that differ between two RGB565 frames (optionally in a box)."""
    if a is None or b is None:
        return 0
    if len(a) < FRAME_BYTES or len(b) < FRAME_BYTES:
        return 0
    ua, ub = _as_u16(a), _as_u16(b)
    if box is None:
        return sum(1 for x, y in zip(ua, ub) if x != y)
    x0, y0, x1, y1 = box
    x0, y0 = max(0, x0), max(0, y0)
    x1, y1 = min(W, x1), min(H, y1)
    n = 0
    for y in range(y0, y1):
        base = y * W
        row_a = ua[base + x0:base + x1]
        row_b = ub[base + x0:base + x1]
        n += sum(1 for x, v in zip(row_a, row_b) if x != v)
    return n


TOPBAR_BOX = (0, 0, 320, 18)  # status bar: icon at x~108 on menus, x~271 on Now Playing
TITLE_BOX = (150, 40, 320, 130)
BOTTOM_BOX = (30, 195, 300, 235)
LEFT_BOX = (0, 18, 152, 240)


def topbar_diff(a: bytes, b: bytes) -> int:
    return diff_pixels(a, b, TOPBAR_BOX)


def title_diff(a: bytes, b: bytes) -> int:
    return diff_pixels(a, b, TITLE_BOX)


def bottom_diff(a: bytes, b: bytes) -> int:
    return diff_pixels(a, b, BOTTOM_BOX)


def left_diff(a: bytes, b: bytes) -> int:
    return diff_pixels(a, b, LEFT_BOX)


def highlight_band(payload: bytes):
    """Top/bottom rows of the blue selection bar in the left list pane."""
    if payload is None or len(payload) < FRAME_BYTES:
        return None
    rows = []
    for y in range(H):
        cnt = 0
        base = y * W * 2
        for x in range(0, 150, 2):
            p = payload[base + x * 2] | (payload[base + x * 2 + 1] << 8)
            r = ((p >> 11) & 31) * 255 // 31
            g = ((p >> 5) & 63) * 255 // 63
            b = (p & 31) * 255 // 31
            if b > 140 and b > r + 60 and b > g + 30:
                cnt += 1
        if cnt >= 20:
            rows.append(y)
    if not rows:
        return None
    bands = []
    start = prev = rows[0]
    for y in rows[1:]:
        if y == prev + 1:
            prev = y
        else:
            bands.append((start, prev))
            start = prev = y
    bands.append((start, prev))
    return max(bands, key=lambda band: band[1] - band[0])


def highlight_row(payload: bytes):
    """Selected row index in a single-line list (main menu, Music, Language).

    Single-line rows are 25 px apart with the first bar at y=21..43. A taller
    band is a two-line list (Songs, Playlists) where row arithmetic does not
    apply, so it returns None rather than a wrong row.
    """
    band = highlight_band(payload)
    if band is None:
        return None
    top, bottom = band
    if bottom - top > 30:
        return None
    center = (top + bottom) / 2.0
    return int(round((center - 32.0) / 25.0))


def vol_bar_fill(payload: bytes) -> int:
    """Lit pixels in the Now Playing volume bar band (0 when no bar is shown)."""
    if payload is None or len(payload) < FRAME_BYTES:
        return 0
    n = 0
    for y in range(198, 232):
        base = y * W * 2
        for x in range(40, 290):
            p = payload[base + x * 2] | (payload[base + x * 2 + 1] << 8)
            r = ((p >> 11) & 31) * 255 // 31
            b = (p & 31) * 255 // 31
            if b > 170 and b > r + 20:
                n += 1
    return n


def png_bytes(payload: bytes) -> bytes:
    """Encode one RGB565 guest frame as an RGB8 PNG."""
    raw = bytearray()
    for y in range(H):
        raw.append(0)
        base = y * W * 2
        for x in range(W):
            p = payload[base + x * 2] | (payload[base + x * 2 + 1] << 8)
            raw.append(((p >> 11) & 31) * 255 // 31)
            raw.append(((p >> 5) & 63) * 255 // 63)
            raw.append((p & 31) * 255 // 31)

    def chunk(tag: bytes, data: bytes) -> bytes:
        body = tag + data
        return struct.pack(">I", len(data)) + body + struct.pack(">I", zlib.crc32(body) & 0xFFFFFFFF)

    return (
        b"\x89PNG\r\n\x1a\n"
        + chunk(b"IHDR", struct.pack(">IIBBBBB", W, H, 8, 2, 0, 0, 0))
        + chunk(b"IDAT", zlib.compress(bytes(raw), 6))
        + chunk(b"IEND", b"")
    )


def write_png(path, payload: bytes) -> None:
    p = Path(path)
    p.parent.mkdir(parents=True, exist_ok=True)
    p.write_bytes(png_bytes(payload))


# ---- runner trace ---------------------------------------------------------


def pkt_buttons(pkt: int):
    """Set of button names held in one wheel packet (bits 8..12)."""
    btn5 = (pkt >> 8) & 0x1F
    return {name for bit, name in BUTTON_BITS if btn5 & bit}


def pkt_touch(pkt: int) -> bool:
    return bool(pkt & TOUCH_BIT)


def pkt_pos(pkt: int) -> int:
    return (pkt >> POS_SHIFT) & POS_MASK


def parse_trace(text: str) -> dict:
    """Parse the WHEEL_TRACE lines of a runner log slice."""
    out = {
        "keys": [],
        "emits": [],
        "reads": [],
        "touch_wire": [],
        "touch_lifts": 0,
        "key_present_ms": [],
        "audio": [],
        "lines": [],
    }
    for line in text.splitlines():
        line = line.strip()
        if not line:
            continue
        if line.startswith("wheel: key "):
            out["keys"].append(line.split()[2])
            out["lines"].append(line)
        elif line.startswith("wheel: emit "):
            try:
                out["emits"].append(int(line.split()[2], 16))
            except (IndexError, ValueError):
                pass
        elif line.startswith("wheel: read data "):
            try:
                out["reads"].append(int(line.split()[3], 16))
            except (IndexError, ValueError):
                pass
        elif line.startswith("wheel: touch wire "):
            parts = line.split()
            try:
                out["touch_wire"].append((int(parts[3]), int(parts[5])))
            except (IndexError, ValueError):
                pass
        elif line == "wheel: touch lift":
            out["touch_lifts"] += 1
        elif line.startswith("key: present "):
            try:
                out["key_present_ms"].append(int(line.split()[2]))
            except (IndexError, ValueError):
                pass
        elif line.startswith("audio: "):
            out["audio"].append(line)
        if line.startswith(("wheel:", "key:", "audio:")):
            out["lines"].append(line)
    return out


def read_has_button(trace: dict, name: str, pressed: bool = True) -> bool:
    for pkt in trace["reads"]:
        held = name in pkt_buttons(pkt)
        if held == pressed:
            return True
    return False


def read_has_chord(trace: dict, names) -> int:
    """Return the first guest-read packet holding exactly `names` (or 0)."""
    want = set(names)
    for pkt in trace["reads"]:
        if pkt_buttons(pkt) == want:
            return pkt
    return 0


def read_touch_packets(trace: dict):
    return [pkt for pkt in trace["reads"] if pkt_touch(pkt)]


def read_touch_lift_after(trace: dict) -> bool:
    """True when a touch-clear packet was read by the guest in this slice."""
    return any(not pkt_touch(pkt) for pkt in trace["reads"])
