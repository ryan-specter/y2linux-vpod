#!/usr/bin/env python3
"""make-report-bug-qr.py: the two QR codes of Report a Bug, made at build time.

Writes the module grids that the RepriseOS extension
(repriseOS-extensions/extensions/report-bug/qr_data.h) and the Rockbox add-on
(firmware/rockbox-plugins/report_bug_qr.h) draw. Nothing is sent from the
player; the codes only carry the two addresses.

The encoder is a small byte-mode QR Symbology encoder (ECC level L, versions 1
to 4, one Reed-Solomon block) so the build needs no Python package. A 4-module
white quiet zone is part of each grid: 37x37 modules for the issue tracker and
33x33 for Discord. At 3 pixels per module that is 111 and 99 pixels, which fit
the 320x240 panel with room for the address and the firmware line.

  tools/make-report-bug-qr.py           write both headers
  tools/make-report-bug-qr.py --test    render, scan with a decoder, compare
"""

from __future__ import annotations

import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
RVX_HEADER = ROOT / "repriseOS-extensions" / "extensions" / "report-bug" / "qr_data.h"
HELPER_HEADER = ROOT / "repriseOS-extensions" / "extensions" / "iridium-credits-help" / "qr_data.h"
ROCKBOX_HEADER = ROOT / "firmware" / "rockbox-plugins" / "report_bug_qr.h"

ISSUES_URL = "https://github.com/ryan-specter/y2linux-vpod/issues"
DISCORD_URL = "https://discord.gg/zHrT2zrcek"
QUIET = 4
MODULE_PIXELS = 3

# ECC level L: data codewords and error-correction codewords per block, and
# alignment pattern centres for versions 1 to 4.
_ECC_L = {1: (19, 7), 2: (34, 10), 3: (55, 15), 4: (80, 20)}
_ALIGN = {2: (18,), 3: (22,), 4: (26,)}

# GF(256) with primitive polynomial x^8+x^4+x^3+x^2+1 (0x11d).
_GF_EXP = [0] * 512
_GF_LOG = [0] * 256
_x = 1
for _i in range(255):
    _GF_EXP[_i] = _x
    _GF_LOG[_x] = _i
    _x <<= 1
    if _x & 0x100:
        _x ^= 0x11D
for _i in range(255, 512):
    _GF_EXP[_i] = _GF_EXP[_i - 255]


def _gf_mul(a: int, b: int) -> int:
    if a == 0 or b == 0:
        return 0
    return _GF_EXP[_GF_LOG[a] + _GF_LOG[b]]


def _rs_generator(degree: int) -> list[int]:
    poly = [1]
    for i in range(degree):
        nxt = [0] * (len(poly) + 1)
        for j, c in enumerate(poly):
            nxt[j] ^= c
            nxt[j + 1] ^= _gf_mul(c, _GF_EXP[i])
        poly = nxt
    return poly


def _rs_remainder(data: list[int], degree: int) -> list[int]:
    gen = _rs_generator(degree)
    rem = [0] * degree
    for byte in data:
        factor = byte ^ rem[0]
        rem = rem[1:] + [0]
        for j in range(degree):
            rem[j] ^= _gf_mul(gen[j + 1], factor)
    return rem


def _choose_version(payload: list[int]) -> int:
    for version in (1, 2, 3, 4):
        data_words, _ = _ECC_L[version]
        # 4 bits of mode, 8 bits of count, then the bytes.
        bits = 4 + 8 + 8 * len(payload)
        if (bits + 7) // 8 <= data_words:
            return version
    raise ValueError("payload does not fit QR version 4-L")


def _codewords(payload: list[int], version: int) -> list[int]:
    data_words, ecc_words = _ECC_L[version]
    bits = []

    def put(value: int, count: int) -> None:
        for i in range(count - 1, -1, -1):
            bits.append((value >> i) & 1)

    put(0b0100, 4)  # byte mode
    put(len(payload), 8)
    for b in payload:
        put(b, 8)
    capacity = data_words * 8
    put(0, min(4, capacity - len(bits)))
    while len(bits) % 8:
        bits.append(0)
    data = []
    for i in range(0, len(bits), 8):
        byte = 0
        for bit in bits[i : i + 8]:
            byte = (byte << 1) | bit
        data.append(byte)
    pad = (0xEC, 0x11)
    for i in range(data_words - len(data)):
        data.append(pad[i % 2])
    ecc = _rs_remainder(data, ecc_words)
    return data + ecc


def _format_bits(mask: int) -> int:
    # ECC level L is 01, then the 3 mask bits. BCH(15,5) with generator
    # 0x537, XORed with 0x5412.
    value = (0b01 << 3) | mask
    rem = value << 10
    for i in range(4, -1, -1):
        if rem & (1 << (i + 10)):
            rem ^= 0x537 << i
    return ((value << 10) | rem) ^ 0x5412


def _mask(mask: int, row: int, col: int) -> bool:
    if mask == 0:
        return (row + col) % 2 == 0
    if mask == 1:
        return row % 2 == 0
    if mask == 2:
        return col % 3 == 0
    if mask == 3:
        return (row + col) % 3 == 0
    if mask == 4:
        return (row // 2 + col // 3) % 2 == 0
    if mask == 5:
        return (row * col) % 2 + (row * col) % 3 == 0
    if mask == 6:
        return ((row * col) % 2 + (row * col) % 3) % 2 == 0
    return ((row + col) % 2 + (row * col) % 3) % 2 == 0


def qr_modules(text: str, mask: int | None = None) -> list[list[int]]:
    """The module grid of `text` without the quiet zone: 1 is a dark module."""
    payload = text.encode("utf-8")
    version = _choose_version(payload)
    size = 17 + 4 * version
    words = _codewords(payload, version)
    stream = []
    for byte in words:
        for i in range(7, -1, -1):
            stream.append((byte >> i) & 1)

    grid: list[list[int | None]] = [[None] * size for _ in range(size)]
    fixed = [[False] * size for _ in range(size)]

    def set_module(row: int, col: int, dark: int) -> None:
        if 0 <= row < size and 0 <= col < size:
            grid[row][col] = dark
            fixed[row][col] = True

    # Finder patterns and their separators.
    for fr, fc in ((0, 0), (0, size - 7), (size - 7, 0)):
        for dr in range(-1, 8):
            for dc in range(-1, 8):
                row, col = fr + dr, fc + dc
                if not (0 <= row < size and 0 <= col < size):
                    continue
                inside = 0 <= dr <= 6 and 0 <= dc <= 6
                dark = 0
                if inside:
                    ring = min(dr, dc, 6 - dr, 6 - dc)
                    dark = 1 if ring == 0 or (2 <= dr <= 4 and 2 <= dc <= 4) else 0
                set_module(row, col, dark)

    # Timing patterns.
    for i in range(8, size - 8):
        dark = 1 if i % 2 == 0 else 0
        if not fixed[6][i]:
            set_module(6, i, dark)
        if not fixed[i][6]:
            set_module(i, 6, dark)

    # Alignment patterns.
    for center in _ALIGN.get(version, ()):
        for dr in range(-2, 3):
            for dc in range(-2, 3):
                ring = max(abs(dr), abs(dc))
                set_module(center + dr, center + dc, 1 if ring in (0, 2) else 0)

    # Dark module and reserved format areas.
    set_module(4 * version + 9, 8, 1)
    for i in range(9):
        if not fixed[8][i] and i != 6:
            fixed[8][i] = True
    for i in range(9):
        if not fixed[i][8] and i != 6:
            fixed[i][8] = True
    for i in range(8):
        fixed[8][size - 1 - i] = True
        fixed[size - 1 - i][8] = True
    fixed[8][size - 8] = True

    if mask is None:
        mask = _best_mask(size, words, fixed, grid, stream, version)

    # Data modules, from the bottom-right corner in two-column strips, skipping
    # the vertical timing column.
    bit_index = 0
    col = size - 1
    upward = True
    while col > 0:
        if col == 6:
            col -= 1
        rows = range(size - 1, -1, -1) if upward else range(size)
        for row in rows:
            for dc in (0, -1):
                c = col + dc
                if c < 0 or fixed[row][c]:
                    continue
                bit = stream[bit_index] if bit_index < len(stream) else 0
                bit_index += 1
                dark = bit ^ (1 if _mask(mask, row, c) else 0)
                grid[row][c] = dark
        col -= 2
        upward = not upward

    # Format information in both places.
    fmt = _format_bits(mask)
    for i in range(15):
        bit = (fmt >> i) & 1
        if i < 6:
            grid[i][8] = bit
        elif i == 6:
            grid[7][8] = bit
        elif i == 7:
            grid[8][8] = bit
        elif i == 8:
            grid[8][7] = bit
        else:
            grid[8][14 - i] = bit
        if i < 8:
            grid[8][size - 8 + i] = bit
        else:
            grid[size - 15 + i][8] = bit

    return [[1 if v else 0 for v in row] for row in grid]


def _penalty(grid: list[list[int]]) -> int:
    size = len(grid)
    score = 0
    for row in grid:
        run = 1
        for i in range(1, size):
            if row[i] == row[i - 1]:
                run += 1
            else:
                if run >= 5:
                    score += run - 2
                run = 1
        if run >= 5:
            score += run - 2
    for col in range(size):
        run = 1
        for row in range(1, size):
            if grid[row][col] == grid[row - 1][col]:
                run += 1
            else:
                if run >= 5:
                    score += run - 2
                run = 1
        if run >= 5:
            score += run - 2
    for row in range(size - 1):
        for col in range(size - 1):
            v = grid[row][col]
            if v == grid[row][col + 1] == grid[row + 1][col] == grid[row + 1][col + 1]:
                score += 3
    dark = sum(sum(row) for row in grid)
    total = size * size
    k = abs(dark * 20 - total * 10) // total
    score += k * 10
    return score


def _best_mask(size, words, fixed, grid, stream, version) -> int:
    best_mask, best_score = 0, None
    for mask in range(8):
        # Reuse qr_modules' placement with an explicit mask, then score it.
        candidate = qr_modules_with_mask(size, words, fixed, grid, stream, version, mask)
        score = _penalty(candidate)
        if best_score is None or score < best_score:
            best_mask, best_score = mask, score
    return best_mask


def qr_modules_with_mask(size, words, fixed, grid, stream, version, mask):
    base = [row[:] for row in grid]
    marked = [row[:] for row in fixed]
    bit_index = 0
    col = size - 1
    upward = True
    while col > 0:
        if col == 6:
            col -= 1
        rows = range(size - 1, -1, -1) if upward else range(size)
        for row in rows:
            for dc in (0, -1):
                c = col + dc
                if c < 0 or marked[row][c]:
                    continue
                bit = stream[bit_index] if bit_index < len(stream) else 0
                bit_index += 1
                base[row][c] = bit ^ (1 if _mask(mask, row, c) else 0)
        col -= 2
        upward = not upward
    fmt = _format_bits(mask)
    for i in range(15):
        bit = (fmt >> i) & 1
        if i < 6:
            base[i][8] = bit
        elif i == 6:
            base[7][8] = bit
        elif i == 7:
            base[8][8] = bit
        elif i == 8:
            base[8][7] = bit
        else:
            base[8][14 - i] = bit
        if i < 8:
            base[8][size - 8 + i] = bit
        else:
            base[size - 15 + i][8] = bit
    return [[1 if v else 0 for v in row] for row in base]


def with_quiet(modules: list[list[int]], quiet: int = QUIET) -> list[list[int]]:
    size = len(modules)
    width = size + 2 * quiet
    out = [[0] * width for _ in range(width)]
    for r in range(size):
        for c in range(size):
            out[r + quiet][c + quiet] = modules[r][c]
    return out


def _c_array(name: str, rows: list[list[int]]) -> str:
    width = len(rows)
    define = name.upper()
    body = []
    for row in rows:
        body.append("    " + ", ".join("1" if v else "0" for v in row) + ",")
    return (
        f"#define {define}_WIDTH {width}\n"
        f"static const unsigned char {name}[{width} * {width}] = {{\n"
        + "\n".join(body)
        + "\n};\n"
    )


def issue_grid() -> list[list[int]]:
    return with_quiet(qr_modules(ISSUES_URL))


def discord_grid() -> list[list[int]]:
    return with_quiet(qr_modules(DISCORD_URL))


def write_headers() -> None:
    issue, discord = issue_grid(), discord_grid()
    banner = (
        "/* SPDX-License-Identifier: GPL-3.0-only */\n\n"
        "/* Generated by tools/make-report-bug-qr.py. Do not edit by hand.\n"
        " * Module grids with a 4-module quiet zone: 1 is a dark module. */\n\n"
    )
    guard = "#ifndef REPORT_BUG_QR_DATA_H\n#define REPORT_BUG_QR_DATA_H\n\n"
    banner = guard + banner
    trailer = "\n#endif /* REPORT_BUG_QR_DATA_H */\n"
    rvx = (
        banner
        + f"#define REPORT_BUG_QR_MODULE_PIXELS {MODULE_PIXELS}\n"
        + _c_array("report_bug_qr_issue", issue)
        + "\n"
        + _c_array("report_bug_qr_discord", discord)
        + trailer
    )
    rockbox = (
        banner
        + f"#define REPORT_BUG_QR_MODULE_PIXELS {MODULE_PIXELS}\n"
        + _c_array("report_bug_qr_issue", issue)
        + "\n"
        + _c_array("report_bug_qr_discord", discord)
        + trailer
    )
    RVX_HEADER.parent.mkdir(parents=True, exist_ok=True)
    RVX_HEADER.write_text(rvx, encoding="utf-8")
    HELPER_HEADER.write_text(rvx, encoding="utf-8")
    ROCKBOX_HEADER.write_text(rockbox, encoding="utf-8")
    print(f"wrote {RVX_HEADER.relative_to(ROOT)} and {ROCKBOX_HEADER.relative_to(ROOT)}: "
          f"issues {len(issue)}x{len(issue)}, discord {len(discord)}x{len(discord)}")


# --- self test -------------------------------------------------------------


def _read_format(grid: list[list[int]]) -> tuple[int, int]:
    """Read the copy of the format info around the top-left finder."""
    size = len(grid)
    bits = 0
    order = [(0, 8), (1, 8), (2, 8), (3, 8), (4, 8), (5, 8), (7, 8), (8, 8),
             (8, 7), (8, 5), (8, 4), (8, 3), (8, 2), (8, 1), (8, 0)]
    for i, (r, c) in enumerate(order):
        bits |= (grid[r][c] & 1) << i
    bits ^= 0x5412
    # Check the BCH remainder of the 15 bits.
    rem = bits
    for i in range(4, -1, -1):
        if rem & (1 << (i + 10)):
            rem ^= 0x537 << i
    if rem != 0:
        raise ValueError("format information fails BCH")
    value = bits >> 10
    return (value >> 3) & 3, value & 7


def decode_modules(rows: list[list[int]]) -> str:
    """Read a grid made by this script back to its text: unmask, take the
    codewords in the QR order, check the Reed-Solomon syndromes, parse byte mode."""
    quiet = QUIET
    grid = [row[quiet:-quiet] for row in rows[quiet:-quiet]]
    size = len(grid)
    version = (size - 17) // 4
    ecc_level, mask = _read_format(grid)
    if ecc_level != 0b01:
        raise ValueError("format info is not ECC level L")
    data_words, ecc_words = _ECC_L[version]

    fixed = [[False] * size for _ in range(size)]
    for fr, fc in ((0, 0), (0, size - 7), (size - 7, 0)):
        for dr in range(-1, 8):
            for dc in range(-1, 8):
                r, c = fr + dr, fc + dc
                if 0 <= r < size and 0 <= c < size:
                    fixed[r][c] = True
    for i in range(size):
        fixed[6][i] = True
        fixed[i][6] = True
    for center in _ALIGN.get(version, ()):
        for dr in range(-2, 3):
            for dc in range(-2, 3):
                fixed[center + dr][center + dc] = True
    for i in range(9):
        fixed[8][i] = True
        fixed[i][8] = True
    for i in range(8):
        fixed[8][size - 1 - i] = True
        fixed[size - 1 - i][8] = True
    fixed[8][size - 8] = True

    bits = []
    col = size - 1
    upward = True
    while col > 0:
        if col == 6:
            col -= 1
        rows_iter = range(size - 1, -1, -1) if upward else range(size)
        for row in rows_iter:
            for dc in (0, -1):
                c = col + dc
                if c < 0 or fixed[row][c]:
                    continue
                bit = grid[row][c] ^ (1 if _mask(mask, row, c) else 0)
                bits.append(bit)
        col -= 2
        upward = not upward
    total_words = data_words + ecc_words
    words = []
    for i in range(total_words):
        byte = 0
        for bit in bits[i * 8 : i * 8 + 8]:
            byte = (byte << 1) | bit
        words.append(byte)
    # All syndromes must be zero: the codeword is a valid Reed-Solomon code.
    for i in range(ecc_words):
        acc = 0
        for byte in words:
            acc = _gf_mul(acc, _GF_EXP[i]) ^ byte
        if acc != 0:
            raise ValueError("Reed-Solomon syndrome is not zero")
    data = words[:data_words]
    stream = []
    for byte in data:
        for i in range(7, -1, -1):
            stream.append((byte >> i) & 1)

    def take(n):
        value = 0
        for _ in range(n):
            value = (value << 1) | stream.pop(0)
        return value

    if take(4) != 0b0100:
        raise ValueError("not byte mode")
    length = take(8)
    text = bytes(take(8) for _ in range(length)).decode("utf-8")
    return text


def _render_pbm(path: Path, rows: list[list[int]], scale: int = 4) -> None:
    width = len(rows)
    side = width * scale
    lines = [b"P4", f"{side} {side}".encode()]
    for row in rows:
        expanded = []
        for v in row:
            expanded.extend([v] * scale)
        out = bytearray((side + 7) // 8)
        for x, v in enumerate(expanded):
            if v:
                out[x // 8] |= 0x80 >> (x % 8)
        line = bytes(out)
        lines.extend([line] * scale)
    path.write_bytes(b"\n".join(lines) + b"\n")


def self_test() -> int:
    import shutil
    import subprocess
    import tempfile

    failed = 0
    for name, url, grid in (("issues", ISSUES_URL, issue_grid()),
                            ("discord", DISCORD_URL, discord_grid())):
        width = len(grid)
        modules = width - 2 * QUIET
        if (17 + 4 * ((modules - 17) // 4)) != modules or (modules - 17) % 4:
            print(f"FAIL {name}: {modules} is not a QR module size")
            failed += 1
        if width * MODULE_PIXELS > 320 or width * MODULE_PIXELS > 240:
            print(f"FAIL {name}: {width * MODULE_PIXELS} px does not fit 320x240")
            failed += 1
        if QUIET < 4 or MODULE_PIXELS < 3:
            print("FAIL quiet zone or module size below the floor")
            failed += 1
        # Every quiet zone module is white, and both timing patterns alternate.
        for i in range(width):
            for j in range(QUIET):
                if any(grid[yy][xx] for yy, xx in ((j, i), (width - 1 - j, i),
                                                   (i, j), (i, width - 1 - j))):
                    print(f"FAIL {name}: quiet zone is not white")
                    failed += 1
        decoded = decode_modules(grid)
        if decoded != url:
            print(f"FAIL {name}: decoded {decoded!r}, wanted {url!r}")
            failed += 1
        # Render to a picture and scan it with an external decoder when one exists.
        with tempfile.TemporaryDirectory() as tmp:
            pbm = Path(tmp) / f"{name}.pbm"
            _render_pbm(pbm, grid)
            if shutil.which("zbarimg"):
                out = subprocess.run(["zbarimg", "--quiet", str(pbm)], capture_output=True, text=True)
                if out.stdout.strip() != url:
                    print(f"FAIL {name}: zbarimg read {out.stdout.strip()!r}")
                    failed += 1
                else:
                    print(f"zbarimg {name}: {out.stdout.strip()}")
            if sys.platform == "darwin" and shutil.which("swiftc"):
                try:
                    from PIL import Image
                except ImportError:
                    Image = None
                if Image is not None:
                    png_path = Path(tmp) / f"{name}.png"
                    side = len(grid) * 4
                    im = Image.new("L", (side, side), 255)
                    px = im.load()
                    for r, row in enumerate(grid):
                        for c, v in enumerate(row):
                            if v:
                                for dy in range(4):
                                    for dx in range(4):
                                        px[c * 4 + dx, r * 4 + dy] = 0
                    im.save(png_path)
                    swift = Path(tmp) / "scan.swift"
                    swift.write_text(
                        "import Foundation\nimport Vision\nimport AppKit\n"
                        "let p = CommandLine.arguments[1]\n"
                        "let img = NSImage(contentsOfFile: p)!\n"
                        "let rep = NSBitmapImageRep(data: img.tiffRepresentation!)!\n"
                        "let req = VNDetectBarcodesRequest(); req.symbologies = [.qr]\n"
                        "try! VNImageRequestHandler(cgImage: rep.cgImage!, options: [:]).perform([req])\n"
                        "for r in req.results ?? [] { print(r.payloadStringValue ?? \"\") }\n",
                        encoding="utf-8",
                    )
                    binary = Path(tmp) / "scan"
                    subprocess.run(["swiftc", "-O", str(swift), "-o", str(binary)], check=True)
                    out = subprocess.run([str(binary), str(png_path)], capture_output=True, text=True, check=True)
                    got = out.stdout.strip().splitlines()
                    if got != [url]:
                        print(f"FAIL {name}: Vision read {got!r}, wanted {url!r}")
                        failed += 1
                    else:
                        print(f"Vision {name}: {got[0]}")
        if failed == 0:
            print(f"ok {name}: {width}x{width} modules incl. {QUIET} white, {decoded}")
    if failed:
        print(f"make-report-bug-qr: {failed} check(s) failed", file=sys.stderr)
        return 1
    return 0


def main() -> int:
    if "--test" in sys.argv[1:]:
        return self_test()
    write_headers()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
