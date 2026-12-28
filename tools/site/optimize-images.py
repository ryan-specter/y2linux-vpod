#!/usr/bin/env python3
"""Make small WebP copies of the site's screenshots.

The original PNG files stay as the lossless source and for the image-size
lookup in tools/site/extensions.py. gen.py swaps an image URL to the .webp
file when one sits beside the .png. Small UI buttons and icons with alpha or
under 200 pixels wide stay PNG. Wheel frames are listed in
www/assets/wheel/walk.js; that list is updated to the .webp names too.

Usage:
  python3 tools/site/optimize-images.py [--force] [--quality 75] [--quiet]

Needs cwebp (brew install webp) or Pillow in the running Python.
"""
from __future__ import annotations

import argparse
import os
import re
import shutil
import struct
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
WWW = os.path.normpath(os.path.join(HERE, "..", "..", "www"))


def png_info(path: str):
    """Return (width, height, has_alpha) from a PNG, or None if not a PNG."""
    try:
        with open(path, "rb") as f:
            head = f.read(33)
            if len(head) < 33 or head[:8] != b"\x89PNG\r\n\x1a\n":
                return None
            w, h = struct.unpack(">II", head[16:24])
            ctype = head[25]
            if ctype in (4, 6):
                return w, h, True
            if ctype == 3:                 # palette PNG: tRNS may add alpha
                data = head + f.read(4096)
                return w, h, b"tRNS" in data
            return w, h, False
    except OSError:
        return None


def encoder():
    """Return (kind, name): cwebp CLI or Pillow's Image module."""
    exe = os.environ.get("CWEBP") or shutil.which("cwebp") or "/opt/homebrew/bin/cwebp"
    if os.path.isfile(exe) and os.access(exe, os.X_OK):
        return ("cwebp", exe)
    try:
        from PIL import Image  # noqa: F401
        return ("pillow", "PIL")
    except Exception:
        return (None, None)


def encode(src: str, dst: str, quality: int, enc) -> bool:
    kind, tool = enc
    tmp = dst + ".tmp"
    try:
        if kind == "cwebp":
            r = subprocess.run(
                [tool, "-quiet", "-q", str(quality), "-m", "6", "-metadata", "none",
                 "-sharp_yuv", src, "-o", tmp],
                check=False, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
            )
            ok = r.returncode == 0 and os.path.isfile(tmp) and os.path.getsize(tmp) > 0
        elif kind == "pillow":
            from PIL import Image
            with Image.open(src) as im:
                im.save(tmp, "WEBP", quality=quality, method=6)
            ok = os.path.isfile(tmp) and os.path.getsize(tmp) > 0
        else:
            return False
        if ok:
            os.replace(tmp, dst)
        return ok
    finally:
        if os.path.exists(tmp):
            os.unlink(tmp)


def update_walk_js(www: str, quiet: bool) -> int:
    """Point walk.js frame names at .webp files that exist beside the PNGs."""
    path = os.path.join(www, "assets", "wheel", "walk.js")
    if not os.path.isfile(path):
        return 0
    text = open(path, encoding="utf-8").read()
    changed = [0]

    def repl(m):
        name = m.group(1)
        if "/" not in name and os.path.isfile(os.path.join(os.path.dirname(path), name + ".webp")):
            changed[0] += 1
            return '"%s.webp"' % name
        return m.group(0)

    new = re.sub(r'"([A-Za-z0-9_.-]+)\.png"', repl, text)
    if new != text:
        open(path, "w", encoding="utf-8").write(new)
        if not quiet:
            print("walk.js: %d frame names now .webp" % changed[0])
    return changed[0]


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--force", action="store_true", help="rebuild every .webp")
    ap.add_argument("--quality", type=int, default=75, help="WebP quality (default 75)")
    ap.add_argument("--quiet", action="store_true")
    args = ap.parse_args()

    enc = encoder()
    if enc[0] is None:
        print("optimize-images: need cwebp (brew install webp) or Pillow", file=sys.stderr)
        return 1

    done = skipped = failed = 0
    before = after = 0
    assets = os.path.join(WWW, "assets")
    for base, _, files in os.walk(assets):
        for name in sorted(files):
            if not name.lower().endswith(".png"):
                continue
            src = os.path.join(base, name)
            info = png_info(src)
            if info is None:
                continue
            w, h, alpha = info
            if alpha or w < 200 or h < 200:
                skipped += 1              # UI glyphs and the 78x121 feature icons
                continue
            dst = src[:-4] + ".webp"
            if not args.force and os.path.isfile(dst) and os.path.getmtime(dst) >= os.path.getmtime(src):
                skipped += 1
                continue
            # Never encode a half-written file another process is still saving.
            try:
                if os.path.getsize(src) < 1000:
                    skipped += 1
                    continue
            except OSError:
                continue
            if encode(src, dst, args.quality, enc):
                done += 1
                before += os.path.getsize(src)
                after += os.path.getsize(dst)
            else:
                failed += 1
                print("optimize-images: could not encode %s" % os.path.relpath(src, WWW), file=sys.stderr)

    frames = update_walk_js(WWW, args.quiet)
    if not args.quiet:
        pct = (100.0 * after / before) if before else 0.0
        print("optimize-images: %d new webp (%d skipped, %d failed), %.1f KB -> %.1f KB (%.0f%% of PNG), %d wheel frame names"
              % (done, skipped, failed, before / 1024.0, after / 1024.0, pct, frames))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
