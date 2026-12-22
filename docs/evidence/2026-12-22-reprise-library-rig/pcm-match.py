#!/usr/bin/env python3
"""Find which reference track a guest PCM capture plays and how much of it.

usage: pcm-match.py GUEST.pcm REF1.pcm [REF2.pcm ...]
All files are raw s16le stereo 44.1 kHz. Takes 1 s of guest audio after its
first non-silent sample, finds where it sits in each reference (left channel,
least-squares gain), then walks the guest in 0.1 s blocks at that offset and
reports the span whose residual stays under 2 LSB RMS.
"""
import sys
import numpy as np

RATE = 44100


def load(path):
    a = np.frombuffer(open(path, 'rb').read(), dtype='<i2')
    return a[: len(a) // 2 * 2].reshape(-1, 2).astype(np.float64)


def fit(x, y):
    """Return (residual RMS, gain) of y scaled onto x."""
    k = np.dot(x, y) / (np.dot(y, y) + 1e-9)
    return float(np.sqrt(((x - k * y) ** 2).mean())), float(k)


g = load(sys.argv[1])
loud = np.nonzero(np.abs(g[:, 0]) > 2)[0]
if not len(loud):
    sys.exit('guest PCM is silent: %d frames' % len(g))
onset = int(loud[0])
print('guest %d frames (%.1f s), first sound at %.2f s' % (len(g), len(g) / RATE, onset / RATE))
probe = g[onset + RATE // 2: onset + RATE // 2 + RATE, 0]
for path in sys.argv[2:]:
    r = load(path)
    # Coarse search on 32-sample steps, then refine around the best step.
    best = None
    for s in range(0, len(r) - len(probe), 32):
        e, k = fit(probe, r[s:s + len(probe), 0])
        if best is None or e < best[0]:
            best = (e, k, s)
    lo, hi = max(0, best[2] - 32), min(len(r) - len(probe), best[2] + 32)
    for s in range(lo, hi):
        e, k = fit(probe, r[s:s + len(probe), 0])
        if e < best[0]:
            best = (e, k, s)
    e, k, s = best
    shift = s - (onset + RATE // 2)          # ref index = guest index + shift
    good, first, last = 0, None, None
    B = RATE // 10
    for i in range(onset, len(g) - B, B):
        j = i + shift
        if j < 0 or j + B > len(r):
            continue
        x = g[i:i + B]
        if np.abs(x).max() < 2:
            continue
        ee, _ = fit(x.ravel(), r[j:j + B].ravel())
        if ee < 2.0:
            good += 1
            first = i if first is None else first
            last = i + B
    span = '%.1f-%.1f s of the track' % ((first + shift) / RATE, (last + shift) / RATE) if first is not None else 'none'
    print('%s: probe resid %.2f LSB, gain %.4f (%.1f dB), %d good 0.1 s blocks, %s'
          % (path.split('/')[-1], e, k, 20 * np.log10(max(abs(k), 1e-9)), good, span))
