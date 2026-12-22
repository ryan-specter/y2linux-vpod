#!/usr/bin/env python3
"""Flag presented frames that look like a garbled transition frame.

Reads a frame-capture directory of binary PPMs (P6) in name order. For each
frame it prints, when the frame is suspicious:
  - transient: mean absolute difference to the previous frame and to the next
    frame (per channel, 0-255), and between those two neighbours. A garbled
    frame is far from both neighbours while the neighbours are close.
  - noise: mean absolute difference between horizontally adjacent pixels.
    Menu art and text stay well under the level of random colour stripes.
Prints a summary line with the frame count and the largest values seen, so a
clean run is visible as such.

usage: frame-outliers.py DIR [--noise N] [--ratio R]
"""
import os
import sys

import numpy as np


def read_ppm(path):
    """Return an HxWx3 uint8 array from a binary PPM, or None if unreadable."""
    with open(path, 'rb') as f:
        data = f.read()
    parts = data.split(maxsplit=4)
    if len(parts) < 5 or parts[0] != b'P6':
        return None
    w, h = int(parts[1]), int(parts[2])
    px = parts[4][:w * h * 3]
    if len(px) != w * h * 3:
        return None
    return np.frombuffer(px, np.uint8).reshape(h, w, 3).astype(np.int16)


def main():
    args = sys.argv[1:]
    d = args[0]
    noise_lim = float(args[args.index('--noise') + 1]) if '--noise' in args else 40.0
    ratio_lim = float(args[args.index('--ratio') + 1]) if '--ratio' in args else 4.0
    names = sorted(n for n in os.listdir(d) if n.endswith('.ppm'))
    frames = [(n, read_ppm(os.path.join(d, n))) for n in names]
    frames = [(n, f) for n, f in frames if f is not None]
    flagged = 0
    max_noise = 0.0
    max_ratio = 0.0
    for i, (n, f) in enumerate(frames):
        noise = float(np.abs(np.diff(f, axis=1)).mean())
        max_noise = max(max_noise, noise)
        why = []
        if noise > noise_lim:
            why.append('noise %.1f' % noise)
        if 0 < i < len(frames) - 1:
            p, q = frames[i - 1][1], frames[i + 1][1]
            if p.shape == f.shape == q.shape:
                dp = float(np.abs(f - p).mean())
                dn = float(np.abs(f - q).mean())
                dpn = float(np.abs(p - q).mean())
                ratio = min(dp, dn) / max(dpn, 0.5)
                max_ratio = max(max_ratio, ratio)
                if ratio > ratio_lim and min(dp, dn) > 8:
                    why.append('transient prev %.1f next %.1f neighbours %.1f' % (dp, dn, dpn))
        if why:
            flagged += 1
            print('%s: %s' % (n, '; '.join(why)))
    print('frames %d, flagged %d, max noise %.1f, max transient ratio %.1f'
          % (len(frames), flagged, max_noise, max_ratio))


if __name__ == '__main__':
    main()
