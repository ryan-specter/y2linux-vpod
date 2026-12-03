#!/usr/bin/env python3
"""Generate iridium-splash-art.h and preview PNGs for the Iridium boot splash.

Renders the 480x360 Iridium boot screen (replacing the stock startup logo with
Iridium branding while explicitly crediting Y2Linux and Reborn) using Source
Sans 3 (OFL, assets/fonts/) into compact RGB888 run-length encoded C tables.
Only bounding boxes differing from the solid background are stored so the
static splash binary stays compact inside both BOOTIMG and RECOVERY initramfs.

Usage:
    python3 firmware/poc/make-iridium-splash.py \
        [--font assets/fonts/source-sans-3-latin.woff2] \
        [--out firmware/poc/iridium-splash-art.h] \
        [--preview firmware/.cache/iridium/splash-preview.png]
"""
from __future__ import annotations

import argparse
import json
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

WIDTH, HEIGHT = 480, 360
BG_RGB = (0x0E, 0x11, 0x17)           # Deep charcoal-slate ground (#0E1117)
BG_HEX = 0x0E1117
BAR_X, BAR_Y, BAR_W, BAR_H = 156, 206, 168, 3
BAR_TRACK = 0x272C36
BAR_FILL = 0x4C95FF
BAR_DOT = 0xE6EDF3

# Exact startup milestone tokens emitted by Y2Linux initramfs, rcS, boot-gate,
# connectivity, and Reborn handoff, mapped to bar progress (0..1000 permille)
# and user-facing status labels.
PHASES = [
    ("start",                   0,    "Starting Iridium"),
    ("storage_discovery",       25,   "Checking storage"),
    ("rescue_update",           45,   "Checking update"),
    ("storage_preflight",       65,   "Checking storage"),
    ("fsck_start",              85,   "Checking storage"),
    ("fsck_complete",           110,  "Checking storage"),
    ("root_data_mounted",       140,  "Starting system"),
    ("switch_root",             160,  "Starting system"),
    ("rc_data",                 200,  "Starting system"),
    ("media_setup",             204,  "Preparing media"),
    ("media_setup_10",          207,  "Preparing media"),
    ("media_setup_20",          210,  "Preparing media"),
    ("media_setup_30",          213,  "Preparing media"),
    ("media_setup_40",          216,  "Preparing media"),
    ("media_setup_50",          219,  "Preparing media"),
    ("media_setup_60",          222,  "Preparing media"),
    ("media_setup_70",          225,  "Preparing media"),
    ("media_setup_80",          228,  "Preparing media"),
    ("media_setup_90",          231,  "Preparing media"),
    ("media_setup_100",         234,  "Preparing media"),
    ("rc_time",                 240,  "Setting clock"),
    ("rc_power",                270,  "Checking power"),
    ("rc_bluetooth",            300,  "Starting Bluetooth"),
    ("rc_connectivity",         330,  "Preparing radios"),
    ("rc_readiness",            360,  "Preparing radios"),
    ("platform_ready",          400,  "Platform ready"),
    ("conn_factory",            440,  "Preparing radios"),
    ("conn_calibration",        480,  "Preparing radios"),
    ("conn_activated",          520,  "Preparing radios"),
    ("conn_wifi_wait",          540,  "Connecting Wi-Fi"),
    ("conn_wifi",               600,  "Connecting Wi-Fi"),
    ("conn_bluetooth_wait",     620,  "Connecting Bluetooth"),
    ("conn_bluetooth",          680,  "Connecting Bluetooth"),
    ("system_ready",            700,  "Starting desktop & iPod layer"),
    ("model_restored",          730,  "Starting desktop & iPod layer"),
    ("graphics_ready",          770,  "Starting display"),
    ("storage_ready",           800,  "Starting display"),
    ("library_workers_ready",   850,  "Preparing library"),
    ("core_services_ready",     880,  "Preparing library"),
    ("audio_ready",             910,  "Starting audio"),
    ("radio_workers_ready",     940,  "Almost ready"),
    ("runtime_ready",           970,  "Almost ready"),
    ("ready",                   1000, "Ready"),
]

FAILURE_TOKENS = ["rescue"]
FAILURE_LINES = [
    ("Startup could not finish", 196, (0xF8, 0x71, 0x71)),
    ("Hold Power 10s to restart, or connect USB/SSH", 224, (0x9E, 0xA7, 0xB3)),
]


def load_font(path: Path, size: int, weight: int) -> ImageFont.FreeTypeFont:
    """Load variable font at size px and set weight axis when supported."""
    f = ImageFont.truetype(str(path), size)
    try:
        f.set_variation_by_axes([weight])
    except (OSError, AttributeError):
        pass
    return f


def draw_centred(draw: ImageDraw.ImageDraw, text: str, y: int,
                 font: ImageFont.FreeTypeFont, color: tuple[int, int, int],
                 tracking: int = 0) -> None:
    """Draw text horizontally centred on WIDTH at top-y with optional tracking."""
    if tracking == 0:
        w = draw.textlength(text, font=font)
        draw.text(((WIDTH - w) / 2, y), text, font=font, fill=color)
        return
    widths = [draw.textlength(ch, font=font) for ch in text]
    total = sum(widths) + tracking * max(0, len(text) - 1)
    x = (WIDTH - total) / 2
    for ch, w in zip(text, widths):
        draw.text((x, y), ch, font=font, fill=color)
        x += w + tracking


def encode_rle(img: Image.Image, bg: tuple[int, int, int]) -> dict:
    """Crop img to non-background bounding box and RGB888 run-length encode it."""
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
    ap.add_argument("--preview", type=Path, default=Path("firmware/.cache/iridium/splash-preview.png"))
    args = ap.parse_args()

    f_mark = load_font(args.font, 40, 700)
    f_sub = load_font(args.font, 14, 500)
    f_status = load_font(args.font, 16, 500)
    f_credit = load_font(args.font, 13, 500)
    f_fail = load_font(args.font, 17, 600)

    # 1. Wordmark + subtitle + electric-blue accent rule (no Reborn logo).
    mark_img = Image.new("RGB", (WIDTH, HEIGHT), BG_RGB)
    d = ImageDraw.Draw(mark_img)
    draw_centred(d, "IRIDIUM", 104, f_mark, (0xF6, 0xF8, 0xFA), tracking=4)
    d.rectangle([180, 156, 300, 158], fill=(0x4C, 0x95, 0xFF))
    draw_centred(d, "Portable iPod & Linux System", 166, f_sub, (0x8B, 0x94, 0x9E))
    mark = encode_rle(mark_img, BG_RGB)

    # 2. Credit footer acknowledging Y2Linux and Reborn.
    credit_img = Image.new("RGB", (WIDTH, HEIGHT), BG_RGB)
    dc = ImageDraw.Draw(credit_img)
    draw_centred(dc, "Built on Y2Linux  |  Includes Reborn", 322, f_credit, (0x7D, 0x85, 0x90))
    credit = encode_rle(credit_img, BG_RGB)

    # 3. Unique status labels rendered at fixed y=224 band.
    unique_labels = []
    label_id = {}
    for _, _, text in PHASES:
        if text not in label_id:
            label_id[text] = len(unique_labels)
            unique_labels.append(text)

    label_imgs = []
    for text in unique_labels:
        im = Image.new("RGB", (WIDTH, HEIGHT), BG_RGB)
        draw_centred(ImageDraw.Draw(im), text, 224, f_status, (0xC9, 0xD1, 0xD9))
        label_imgs.append(encode_rle(im, BG_RGB))

    band = (
        min(i["x"] for i in label_imgs),
        min(i["y"] for i in label_imgs),
        max(i["x"] + i["w"] for i in label_imgs),
        max(i["y"] + i["h"] for i in label_imgs),
    )

    fail_imgs = []
    for line, y, col in FAILURE_LINES:
        im = Image.new("RGB", (WIDTH, HEIGHT), BG_RGB)
        draw_centred(ImageDraw.Draw(im), line, y, f_fail, col)
        fail_imgs.append(encode_rle(im, BG_RGB))

    images, blob = [], []

    def add_img(im: dict) -> int:
        idx = len(images)
        images.append((im, len(blob)))
        blob.extend(im["data"])
        return idx

    mark_idx = add_img(mark)
    credit_idx = add_img(credit)
    lbl_indices = [add_img(im) for im in label_imgs]
    fail_indices = [add_img(im) for im in fail_imgs]

    lines = [", ".join(f"0x{b:02x}" for b in blob[i:i + 16]) for i in range(0, len(blob), 16)]
    img_rows = ",\n".join(
        f"    {{{im['x']}u, {im['y']}u, {im['w']}u, {im['h']}u, {off}u, {len(im['data'])}u}}"
        for im, off in images
    )
    phase_rows = ",\n".join(
        f"    {{{json.dumps(tok)}, {perm}u, {lbl_indices[label_id[txt]]}u}}"
        for tok, perm, txt in PHASES
    )
    fail_toks = ", ".join(json.dumps(t) for t in FAILURE_TOKENS)

    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(
        "/* Generated by firmware/poc/make-iridium-splash.py; do not edit.\n"
        " * RGB888 run-length encoded 480x360 artwork for Iridium boot splash\n"
        " * (credits Y2Linux and Reborn; carries no Reborn startup logo). */\n"
        "#ifndef IRIDIUM_SPLASH_ART_H\n#define IRIDIUM_SPLASH_ART_H\n\n"
        f"#define IR_BG            0x{BG_HEX:06x}u\n"
        f"#define IR_BAR_X         {BAR_X}u\n"
        f"#define IR_BAR_Y         {BAR_Y}u\n"
        f"#define IR_BAR_W         {BAR_W}u\n"
        f"#define IR_BAR_H         {BAR_H}u\n"
        f"#define IR_BAR_TRACK     0x{BAR_TRACK:06x}u\n"
        f"#define IR_BAR_FILL      0x{BAR_FILL:06x}u\n"
        f"#define IR_BAR_DOT       0x{BAR_DOT:06x}u\n"
        f"#define IR_LABEL_X       {band[0]}u\n"
        f"#define IR_LABEL_Y       {band[1]}u\n"
        f"#define IR_LABEL_W       {band[2] - band[0]}u\n"
        f"#define IR_LABEL_H       {band[3] - band[1]}u\n\n"
        "typedef struct { unsigned short x, y, w, h; unsigned offset, length; } ir_image;\n"
        "typedef struct { const char *token; unsigned short fill; unsigned char label; } ir_phase;\n\n"
        "static const unsigned char ir_art_rle[] = {\n    " + ",\n    ".join(lines) + "\n};\n\n"
        "static const ir_image ir_images[] = {\n" + img_rows + "\n};\n\n"
        f"#define ir_mark          ir_images[{mark_idx}]\n"
        f"#define ir_credit        ir_images[{credit_idx}]\n"
        "#define ir_labels        ir_images\n\n"
        "static const ir_phase ir_phases[] = {\n" + phase_rows + "\n};\n"
        f"#define IR_PHASE_COUNT   {len(PHASES)}u\n"
        f"static const char *const ir_failure_tokens[] = {{{fail_toks}}};\n"
        f"#define IR_FAILURE_TOKEN_COUNT {len(FAILURE_TOKENS)}u\n"
        f"static const unsigned char ir_failure_labels[] = {{{', '.join(str(i) for i in fail_indices)}}};\n"
        f"#define IR_FAILURE_LABEL_COUNT {len(fail_indices)}u\n"
        "#endif\n"
    )

    # Render composite preview PNG for visual inspection.
    args.preview.parent.mkdir(parents=True, exist_ok=True)
    prev = Image.new("RGB", (WIDTH, HEIGHT), BG_RGB)
    prev.paste(mark_img, (0, 0))
    dp = ImageDraw.Draw(prev)
    draw_centred(dp, "Built on Y2Linux  |  Includes Reborn", 322, f_credit, (0x7D, 0x85, 0x90))
    dp.rectangle([BAR_X, BAR_Y, BAR_X + BAR_W, BAR_Y + BAR_H], fill=(0x27, 0x2C, 0x36))
    dp.rectangle([BAR_X, BAR_Y, BAR_X + int(BAR_W * 0.65), BAR_Y + BAR_H], fill=(0x4C, 0x95, 0xFF))
    draw_centred(dp, "Starting desktop & iPod layer", 224, f_status, (0xC9, 0xD1, 0xD9))
    prev.save(args.preview)

    print(f"{args.out}: {len(images)} images, {len(PHASES)} phases, {len(blob)} RLE bytes")
    print(f"preview: {args.preview}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
