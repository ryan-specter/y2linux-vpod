#!/usr/bin/env python3
"""Generate iridium-splash-art.h for the Iridium initramfs boot splash.

The normal boot screen is the OSOS Apple-logo backdrop rendered by
iridium-boot-render.h from make-classic-boot.py assets, so this header only
carries the boot phase tokens (for state files and failure detection) and the
two failure lines drawn over that screen. The phase labels use the current UI
font and stay low-key; normal boot draws no Iridium wordmark or progress bar.

Usage:
    python3 firmware/poc/make-iridium-splash.py \
        [--font assets/fonts/source-sans-3-latin.woff2] \
        [--out firmware/poc/iridium-splash-art.h] \
        [--preview firmware/.cache/iridium/splash-failure-preview.png]
"""
from __future__ import annotations

import argparse
import json
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

WIDTH, HEIGHT = 480, 360
BG_RGB = (0x46, 0x4D, 0x57)

# Exact startup milestone tokens emitted by the boot services, mapped to bar
# progress (0..1000 permille).
PHASES = [
    ("start",                   0),
    ("storage_discovery",       25),
    ("rescue_update",           45),
    ("storage_preflight",       65),
    ("fsck_start",              85),
    ("fsck_complete",           110),
    ("root_data_mounted",       140),
    ("switch_root",             160),
    ("rc_data",                 200),
    ("media_setup",             204),
    ("media_setup_10",          207),
    ("media_setup_20",          210),
    ("media_setup_30",          213),
    ("media_setup_40",          216),
    ("media_setup_50",          219),
    ("media_setup_60",          222),
    ("media_setup_70",          225),
    ("media_setup_80",          228),
    ("media_setup_90",          231),
    ("media_setup_100",         234),
    ("rc_time",                 240),
    ("rc_power",                270),
    ("rc_bluetooth",            300),
    ("rc_connectivity",         330),
    ("rc_readiness",            360),
    ("platform_ready",          400),
    ("conn_factory",            440),
    ("conn_calibration",        480),
    ("conn_activated",          520),
    ("conn_wifi_wait",          540),
    ("conn_wifi",               600),
    ("conn_bluetooth_wait",     620),
    ("conn_bluetooth",          680),
    ("system_ready",            700),
    ("model_restored",          730),
    ("graphics_ready",          770),
    ("storage_ready",           800),
    ("library_workers_ready",   850),
    ("core_services_ready",     880),
    ("audio_ready",             910),
    ("radio_workers_ready",     940),
    ("runtime_ready",           970),
    ("ready",                   1000),
]

FAILURE_TOKENS = ["rescue"]
FAILURE_LINES = [
    ("Startup could not finish", 250, (0xFF, 0xD5, 0xD5)),
    ("Hold Power 10s to restart, or connect USB/SSH", 278, (0xDD, 0xE3, 0xEA)),
]


def load_font(path: Path, size: int, weight: int) -> ImageFont.FreeTypeFont:
    f = ImageFont.truetype(str(path), size)
    try:
        f.set_variation_by_axes([weight])
    except (OSError, AttributeError):
        pass
    return f


def encode_rle(img: Image.Image, bg: tuple[int, int, int]) -> dict:
    px = img.load()
    box = None
    for y in range(img.height):
        for x in range(img.width):
            if px[x, y] != bg:
                box = (min(box[0], x), min(box[1], y), max(box[2], x), max(box[3], y)) if box else (x, y, x, y)
    if box is None:
        raise ValueError("Rendered splash image is empty")
    x0, y0, x1, y1 = box
    runs, prev, count = [], None, 0
    for y in range(y0, y1 + 1):
        for x in range(x0, x1 + 1):
            c = px[x, y]
            if c == prev and count < 255:
                count += 1
            else:
                if prev is not None:
                    runs.append((count, *prev))
                prev, count = c, 1
    runs.append((count, *prev))
    return {"x": x0, "y": y0, "w": x1 - x0 + 1, "h": y1 - y0 + 1,
            "data": [v for r in runs for v in r]}


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--font", type=Path, default=Path("assets/fonts/source-sans-3-latin.woff2"))
    ap.add_argument("--out", type=Path, default=Path("firmware/poc/iridium-splash-art.h"))
    ap.add_argument("--preview", type=Path, default=Path("firmware/.cache/iridium/splash-failure-preview.png"))
    args = ap.parse_args()

    f_fail = load_font(args.font, 15, 500)
    fail_imgs = []
    for line, y, col in FAILURE_LINES:
        im = Image.new("RGB", (WIDTH, HEIGHT), BG_RGB)
        d = ImageDraw.Draw(im)
        w = d.textlength(line, font=f_fail)
        d.text(((WIDTH - w) / 2, y), line, font=f_fail, fill=col)
        fail_imgs.append(encode_rle(im, BG_RGB))

    images, blob = [], []

    def add_img(im: dict) -> int:
        idx = len(images)
        images.append((im, len(blob)))
        blob.extend(im["data"])
        return idx

    fail_indices = [add_img(im) for im in fail_imgs]

    lines = [", ".join(f"0x{b:02x}" for b in blob[i:i + 16]) for i in range(0, len(blob), 16)]
    img_rows = ",\n".join(
        f"    {{{im['x']}u, {im['y']}u, {im['w']}u, {im['h']}u, {off}u, {len(im['data'])}u}}"
        for im, off in images
    )
    phase_rows = ",\n".join(
        f"    {{{json.dumps(tok)}, {perm}u, 0u}}"
        for tok, perm in PHASES
    )
    fail_toks = ", ".join(json.dumps(t) for t in FAILURE_TOKENS)

    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(
        "/* Generated by firmware/poc/make-iridium-splash.py; do not edit.\n"
        " * Failure text and phase tokens for the Iridium initramfs splash.\n"
        " * Normal boot shows the OSOS Apple-logo screen from iridium-boot-render.h. */\n"
        "#ifndef IRIDIUM_SPLASH_ART_H\n#define IRIDIUM_SPLASH_ART_H\n\n"
        f"#define IR_BG            0x{BG_RGB[0]:02x}{BG_RGB[1]:02x}{BG_RGB[2]:02x}u\n\n"
        "typedef struct { unsigned short x, y, w, h; unsigned offset, length; } ir_image;\n"
        "typedef struct { const char *token; unsigned short fill; unsigned char label; } ir_phase;\n\n"
        "static const unsigned char ir_art_rle[] = {\n    " + ",\n    ".join(lines) + "\n};\n\n"
        "static const ir_image ir_images[] = {\n" + img_rows + "\n};\n\n"
        "static const ir_phase ir_phases[] = {\n" + phase_rows + "\n};\n"
        f"#define IR_PHASE_COUNT   {len(PHASES)}u\n"
        f"static const char *const ir_failure_tokens[] = {{{fail_toks}}};\n"
        f"#define IR_FAILURE_TOKEN_COUNT {len(FAILURE_TOKENS)}u\n"
        f"static const unsigned char ir_failure_labels[] = {{{', '.join(str(i) for i in fail_indices)}}};\n"
        f"#define IR_FAILURE_LABEL_COUNT {len(fail_indices)}u\n"
        "#endif\n"
    )

    args.preview.parent.mkdir(parents=True, exist_ok=True)
    prev = Image.new("RGB", (WIDTH, HEIGHT), BG_RGB)
    dp = ImageDraw.Draw(prev)
    for line, y, col in FAILURE_LINES:
        w = dp.textlength(line, font=f_fail)
        dp.text(((WIDTH - w) / 2, y), line, font=f_fail, fill=col)
    prev.save(args.preview)

    print(f"{args.out}: {len(images)} failure images, {len(PHASES)} phases, {len(blob)} RLE bytes")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
