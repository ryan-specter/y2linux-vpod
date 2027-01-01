#!/usr/bin/env python3
"""Unit tests for the wheel-buttons parity check helpers.

Covers the pure frame/trace analysis in checks/wheel-buttons/frames.py (RGB565
selection-bar detection, diffs, volume bar, PNG writer, WHEEL_TRACE packet
decoding) and the shell module's contract for skipped hosts.
"""
from __future__ import annotations

import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
HELPERS = ROOT / "tools" / "parity" / "checks" / "wheel-buttons"
sys.path.insert(0, str(HELPERS))

import frames as fx  # noqa: E402

W, H = fx.W, fx.H


def rgb565(r, g, b):
    return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)


def make_frame(fill=(120, 120, 130), bars=(), blue_rows=(), vol_px=0):
    """Build a 320x240 RGB565 frame: fill + (x0,x1,y0,y1,color) rects + blue bar rows + volume bar pixels."""
    px = [rgb565(*fill)] * (W * H)
    for x0, x1, y0, y1, color in bars:
        c = rgb565(*color)
        for y in range(y0, y1):
            base = y * W
            for x in range(x0, x1):
                px[base + x] = c
    for y0, y1 in blue_rows:
        c = rgb565(50, 110, 230)
        for y in range(y0, y1):
            base = y * W
            for x in range(0, 150):
                px[base + x] = c
    if vol_px:
        c = rgb565(65, 113, 238)
        for i in range(vol_px):
            y = 210 + i // 200
            x = 56 + i % 200
            px[y * W + x] = c
    return struct.pack("<%dH" % (W * H), *px)


class FrameTests(unittest.TestCase):
    def test_highlight_row_single_line(self):
        for row in (0, 3, 7):
            top = 21 + row * 25
            frame = make_frame(blue_rows=[(top, top + 22)])
            self.assertEqual(fx.highlight_row(frame), row)

    def test_highlight_row_two_line_band_returns_none(self):
        frame = make_frame(blue_rows=[(21, 62)])
        self.assertIsNone(fx.highlight_row(frame))
        self.assertIsNotNone(fx.highlight_band(frame))

    def test_highlight_none_on_plain_frame(self):
        frame = make_frame()
        self.assertIsNone(fx.highlight_band(frame))
        self.assertIsNone(fx.highlight_row(frame))

    def test_diff_pixels_and_boxes(self):
        a = make_frame()
        b = make_frame()
        self.assertEqual(fx.diff_pixels(a, b), 0)
        # 10x10 change in the title region
        b = make_frame(bars=[(160, 170, 50, 60, (250, 250, 250))])
        self.assertEqual(fx.diff_pixels(a, b), 100)
        self.assertEqual(fx.title_diff(a, b), 100)
        self.assertEqual(fx.topbar_diff(a, b), 0)
        # 10x10 change in the status bar (icon at x~108 on menus)
        c = make_frame(bars=[(108, 118, 2, 12, (40, 120, 230))])
        self.assertEqual(fx.topbar_diff(a, c), 100)
        # 10x10 change at the bottom (volume bar)
        d = make_frame(bars=[(60, 70, 205, 215, (65, 113, 238))])
        self.assertEqual(fx.bottom_diff(a, d), 100)

    def test_vol_bar_fill(self):
        self.assertEqual(fx.vol_bar_fill(make_frame()), 0)
        self.assertEqual(fx.vol_bar_fill(make_frame(vol_px=1200)), 1200)

    def test_distinct_colors(self):
        self.assertEqual(fx.distinct_colors(make_frame()), 1)
        multi = make_frame(bars=[(0, 100, 0, 100, (255, 0, 0)), (0, 100, 100, 200, (0, 255, 0))])
        self.assertGreaterEqual(fx.distinct_colors(multi), 3)

    def test_png_bytes_are_valid_rgb_png(self):
        data = fx.png_bytes(make_frame(bars=[(10, 20, 10, 20, (255, 0, 0))]))
        self.assertEqual(data[:8], b"\x89PNG\r\n\x1a\n")
        # IHDR chunk: width, height, bit depth 8, color type 2
        length, tag = struct.unpack(">I4s", data[8:16])
        self.assertEqual((length, tag), (13, b"IHDR"))
        w, h, depth, ctype = struct.unpack(">IIBB", data[16:26])
        self.assertEqual((w, h, depth, ctype), (W, H, 8, 2))
        # IDAT inflates to H scanlines of 1 filter byte + W*3 RGB bytes
        pos = 8
        idat = b""
        while pos < len(data):
            ln, kind = struct.unpack(">I4s", data[pos:pos + 8])
            body = data[pos + 8:pos + 8 + ln]
            if kind == b"IDAT":
                idat += body
            pos += 12 + ln
        raw = zlib.decompress(idat)
        self.assertEqual(len(raw), H * (1 + W * 3))


class TraceTests(unittest.TestCase):
    SAMPLE = "\n".join([
        "wheel: key e touch=1 queue=0 move=8 unread=1 next=100 now=90",
        "wheel: emit c018001a pos=24 touch=1 queue=0",
        "wheel: read data c018001a pos=24 t=1234",
        "wheel: emit 8048181a pos=24 touch=0 queue=0",
        "wheel: read data 8048181a pos=24 t=1300",
        "wheel: read data 8048101a pos=24 t=1400",
        "wheel: read data 8048001a pos=24 t=1500",
        "wheel: touch wire 12 raw 9",
        "wheel: touch lift",
        "wheel: emit 8000001a pos=24 touch=0 queue=0",
        "wheel: read data 8000001a pos=24 t=1600",
        "key: present 94 ms after the key",
        "audio: guest playback stopped after silence",
    ])

    def test_parse_trace(self):
        t = fx.parse_trace(self.SAMPLE)
        self.assertEqual(t["keys"], ["e"])
        self.assertEqual(t["touch_wire"], [(12, 9)])
        self.assertEqual(t["touch_lifts"], 1)
        self.assertEqual(t["key_present_ms"], [94])
        self.assertEqual(len(t["emits"]), 3)
        self.assertEqual(len(t["reads"]), 5)
        self.assertEqual(t["audio"], ["audio: guest playback stopped after silence"])

    def test_packet_decode(self):
        self.assertEqual(fx.pkt_buttons(0x8000011A), {"select"})
        self.assertEqual(fx.pkt_buttons(0x8000021A), {"next"})
        self.assertEqual(fx.pkt_buttons(0x8000041A), {"prev"})
        self.assertEqual(fx.pkt_buttons(0x8000081A), {"play"})
        self.assertEqual(fx.pkt_buttons(0x8000101A), {"menu"})
        self.assertEqual(fx.pkt_buttons(0x8048181A), {"menu", "play"})
        self.assertTrue(fx.pkt_touch(0xC018001A))
        self.assertFalse(fx.pkt_touch(0x8018001A))
        self.assertEqual(fx.pkt_pos(0xC018001A), 24)

    def test_read_helpers(self):
        t = fx.parse_trace(self.SAMPLE)
        self.assertTrue(fx.read_has_button(t, "select", pressed=False))
        self.assertTrue(fx.read_has_button(t, "menu", pressed=True))
        self.assertFalse(fx.read_has_button(t, "select", pressed=True))
        self.assertEqual(fx.read_has_chord(t, {"menu", "play"}), 0x8048181A)
        self.assertEqual(fx.read_has_chord(t, {"menu", "select"}), 0)
        self.assertEqual(len(fx.read_touch_packets(t)), 1)
        self.assertTrue(fx.read_touch_lift_after(t))


class ModuleContractTests(unittest.TestCase):
    def run_check(self, *args):
        out = tempfile.mkdtemp(prefix="VPOD-52-test-")
        self.addCleanup(shutil.rmtree, out, True)
        proc = subprocess.run(
            ["sh", str(ROOT / "tools" / "parity" / "checks" / "wheel-buttons.sh"), *args, "--out", out],
            cwd=str(ROOT), capture_output=True, text=True,
        )
        return proc, Path(out)

    def test_skip_host_writes_contract_json(self):
        proc, out = self.run_check("--host", "y1")
        self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)
        data = json.loads((out / "wheel-buttons-y1.json").read_text())
        self.assertEqual(data["check"], "wheel-buttons")
        self.assertEqual(data["host"], "y1")
        self.assertEqual(data["status"], "skip")
        self.assertTrue(data["detail"])
        self.assertRegex(data["at"], r"^\d{4}-\d\d-\d\dT\d\d:\d\d:\d\dZ$")
        self.assertEqual(set(data["rows"]), {"wheel", "buttons"})
        for rid in ("wheel", "buttons"):
            self.assertEqual(data["rows"][rid]["status"], "skip")
            self.assertTrue(data["rows"][rid]["detail"])
        self.assertTrue(Path(data["evidence"]).exists() or data["evidence"].startswith("/tmp"))

    def test_unknown_host_skips(self):
        proc, out = self.run_check("--host", "mystery-host")
        self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)
        data = json.loads((out / "wheel-buttons-mystery-host.json").read_text())
        self.assertEqual(data["status"], "skip")
        self.assertIn("unknown host", data["detail"])

    def test_missing_args_exit_2(self):
        proc = subprocess.run(
            ["sh", str(ROOT / "tools" / "parity" / "checks" / "wheel-buttons.sh"), "--host", "y1"],
            cwd=str(ROOT), capture_output=True, text=True,
        )
        self.assertEqual(proc.returncode, 2)

    def test_unknown_argument_exit_2(self):
        proc = subprocess.run(
            ["sh", str(ROOT / "tools" / "parity" / "checks" / "wheel-buttons.sh"), "--bogus"],
            cwd=str(ROOT), capture_output=True, text=True,
        )
        self.assertEqual(proc.returncode, 2)


if __name__ == "__main__":
    unittest.main()
