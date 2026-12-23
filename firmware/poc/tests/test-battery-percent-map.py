#!/usr/bin/env python3
"""Host percent -> Classic ADC bucket, checked against the firmware gauge.

The Classic OS at 0x082b2f9c counts how many of the 15 little-endian ADC
thresholds at 0x089d34da are <= the battery reading. The runner's
pmu_cell_mv / pmu_adc_sample path must put every host percent 0..100 into
the bucket a real Classic would show for that charge. This test fails if a
percent maps to the wrong bucket, if 10/50/90 share a level, or if the
firmware table itself has moved.
"""
from __future__ import annotations

import re
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
BODY = ROOT / "firmware/guest/classic-2.0.5/reprise.bin"
OSOS = ROOT / "firmware/guest/classic-2.0.5/osos.bin"
SRC = ROOT / "firmware/runner/s5l8702.c"
# IMG1 container (0x800) then the loaded body at 0xAF98, linked at 0x08000000.
FILE_OFF = 0x800 + 0xAF98
THRESH_VA = 0x089D34DA
# Inclusive last host percent of each Classic level 0..15.
LAST_PCT = (2, 10, 16, 23, 30, 36, 43, 50, 56, 63, 70, 76, 83, 90, 96, 100)
# Fill picker 0x08193cbc forces child 22 on a cable; live fill is battery-only.
CABLE_FULL_WORD = 0x13A04016  # movne r4, #0x16 at 0x08193ce4


def fail(msg: str) -> None:
    raise SystemExit(f"FAIL: {msg}")


def body_bytes(path: Path) -> bytes:
    data = path.read_bytes()
    if len(data) < FILE_OFF + 16:
        fail(f"{path.name} is too small")
    return data


def word(data: bytes, va: int) -> int:
    return struct.unpack_from("<I", data, va - 0x08000000 + FILE_OFF)[0]


def thresholds(data: bytes) -> tuple[int, ...]:
    off = THRESH_VA - 0x08000000 + FILE_OFF
    return struct.unpack_from("<15H", data, off)


def parse_curve(src: str) -> list[tuple[int, int]]:
    block = re.search(
        r"static uint32_t pmu_cell_mv\(int pct\) \{.*?static const struct \{ int pct; int raw; \} curve\[\] = \{(.*?)\};",
        src,
        re.S,
    )
    if not block:
        fail("pmu_cell_mv curve[] not found in s5l8702.c")
    pairs = [(int(p), int(r)) for p, r in re.findall(r"\{(\d+),\s*(\d+)\}", block.group(1))]
    if len(pairs) < 2:
        fail("pmu_cell_mv curve[] is empty")
    return pairs


def cell_raw(pct: int, curve: list[tuple[int, int]]) -> int:
    if pct <= 0:
        return curve[0][1]
    raw = curve[-1][1]
    for i in range(1, len(curve)):
        if pct <= curve[i][0]:
            p0, r0 = curve[i - 1]
            p1, r1 = curve[i]
            raw = r0 + (r1 - r0) * (pct - p0) // (p1 - p0)
            break
    return raw


def adc_from_raw(raw: int) -> int:
    mv = 2250 + raw * 2000 // 1023
    adc = ((mv - 2250) * 1023 + 1999) // 2000 if mv > 2250 else 0
    return min(adc, 1023)


def level_of(adc: int, thresh: tuple[int, ...]) -> int:
    n = 0
    while n < 15 and thresh[n] <= adc:
        n += 1
    return n


def expect_level(pct: int) -> int:
    for i, last in enumerate(LAST_PCT):
        if pct <= last:
            return i
    return 15


def main() -> int:
    reprise = body_bytes(BODY)
    osos = body_bytes(OSOS)
    th = thresholds(reprise)
    if th != thresholds(osos):
        fail("osos and reprise battery thresholds differ")
    if th != (675, 721, 732, 750, 761, 769, 776, 784, 792, 801, 825, 847, 865, 877, 901):
        fail(f"threshold table moved: {th}")
    if word(reprise, 0x082B2F9C) != 0xE92D4070:
        fail("gauge function 0x082b2f9c is not the expected prologue")
    if word(reprise, 0x08193CE4) != CABLE_FULL_WORD:
        fail("status bar no longer forces a full cell on a cable")

    curve = parse_curve(SRC.read_text())
    rows = []
    prev_adc = -1
    for pct in range(0, 101):
        raw = cell_raw(pct, curve)
        adc = adc_from_raw(raw)
        if adc != raw:
            fail(f"host {pct}% curve raw {raw} round-trips to ADC {adc}")
        lvl = level_of(adc, th)
        want = expect_level(pct)
        if lvl != want:
            fail(f"host {pct}% ADC {adc} -> level {lvl}, want {want}")
        mv = 2250 + raw * 2000 // 1023
        if pct <= 2 and mv >= 3600:
            fail(f"host {pct}% is {mv} mV, Classic empty gate is 3600 mV")
        if pct >= 3 and mv < 3600:
            fail(f"host {pct}% is {mv} mV, under the 3600 mV empty gate")
        if adc < prev_adc:
            fail(f"host {pct}% ADC {adc} fell below the previous percent")
        prev_adc = adc
        fill = ((lvl * 256) // 15) * 22 // 256
        rows.append((pct, mv, adc, lvl, fill))

    levels = {p: lv for p, _, _, lv, _ in rows}
    if len({levels[10], levels[50], levels[90]}) != 3:
        fail("10%, 50% and 90% must be three Classic fill buckets")

    print("pct  mV   adc  lvl  fill_px")
    for pct, mv, adc, lvl, fill in rows:
        if pct in (0, 2, 3, 10, 40, 50, 90, 97, 100) or pct == LAST_PCT[lvl] or (
            lvl > 0 and pct == LAST_PCT[lvl - 1] + 1
        ):
            print(f"{pct:3d}  {mv:4d}  {adc:3d}  {lvl:2d}  {fill:2d}")
    print("battery percent map: PASS 0..100")
    return 0


if __name__ == "__main__":
    sys.exit(main())
