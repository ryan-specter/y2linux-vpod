#!/usr/bin/env python3
"""Align a guest PCM capture's music segment to the ffmpeg decode and check
every 0.1 s window. Prints the offset, gain (linear and dB), per-window worst
residual, and writes the trimmed capture from the first music sample."""
import sys
import numpy as np

R = 44100
B = R // 10
guest_path, ref_path, out_trim = sys.argv[1:4]
g = np.frombuffer(open(guest_path, "rb").read(), dtype="<i2").reshape(-1, 2).astype(np.float32)
r = np.frombuffer(open(ref_path, "rb").read(), dtype="<i2").reshape(-1, 2).astype(np.float32)
gl, rl = g[:, 0], r[:, 0]
n = len(gl)
rms = np.sqrt((gl[: n // B * B].reshape(-1, B) ** 2).mean(axis=1))
long = []
start = None
for i, v in enumerate(rms):
    if v > 2 and start is None:
        start = i
    if (v <= 2 or i == len(rms) - 1) and start is not None:
        end = i if v <= 2 else i + 1
        if end - start >= 100:
            long.append((start, end))
        start = None
print("long loud segments (s):", [(round(a * 0.1, 1), round(b * 0.1, 1)) for a, b in long])
if not long:
    sys.exit("no music segment found")
a, b = long[0]
s0 = max(0, a * B - R)
s1 = min(n, b * B + R)
gs = gl[s0:s1]
nfft = 1
while nfft < len(gs) + len(rl):
    nfft *= 2
cc = np.fft.irfft(np.fft.rfft(gs, nfft) * np.conj(np.fft.rfft(rl, nfft)), nfft)[: len(gs)]
off = s0 + int(np.argmax(cc[: max(1, len(gs) - len(rl) // 2)]))
# Refine on the clean first 10 s so 0.1 s windows start at lag 0.
best = None
for d in range(-20, 21):
    o = off + d
    xs = gl[o:o + 10 * R]; ys = rl[:10 * R]
    kk = float(np.dot(xs, ys) / (np.dot(ys, ys) + 1e-9))
    ee = float(np.sqrt(((xs - kk * ys) ** 2).mean()))
    if best is None or ee < best[0]:
        best = (ee, o)
off = best[1]
print("music segment %d..%d samples; ref[0] at guest sample %d (%.4f s), first-10s resid %.3f LSB" % (a * B, b * B, off, off / R, best[0]))
seg = gl[off:off + len(rl)]
m = min(len(seg), len(rl))
for s in range(0, 45):
    xs = seg[s * R:(s + 1) * R]; ys = rl[s * R:(s + 1) * R]
    if len(xs) < R: break
    kk = float(np.dot(xs, ys) / (np.dot(ys, ys) + 1e-9))
    ee = float(np.sqrt(((xs - kk * ys) ** 2).mean()))
    print("  sec %2d..%2d: resid %8.2f gain %+.3f" % (s, s + 1, ee, kk))
mask = np.abs(rl[:m]) > 0
k = float(np.dot(seg[:m][mask], rl[:m][mask]) / np.dot(rl[:m][mask], rl[:m][mask]))
print("gain %.5f linear = %.3f dB; residual %.3f LSB over %.2f s" % (
    k, 20 * np.log10(k) if k > 0 else -999, float(np.sqrt(((seg[:m] - k * rl[:m]) ** 2).mean())), m / R))
resids, gains, lags = [], [], []
W = 100
for i in range(0, m // B):
    xs = seg[i * B:(i + 1) * B]
    best = None
    # lag search around fixed alignment, at most +-100 samples
    for d in range(-W, W + 1):
        j0 = i * B + d
        if j0 < 0 or j0 + B > len(rl):
            continue
        ys = rl[j0:j0 + B]
        kk = float(np.dot(xs, ys) / (np.dot(ys, ys) + 1e-9))
        e = float(np.sqrt(((xs - kk * ys) ** 2).mean()))
        if best is None or e < best[0]:
            best = (e, kk, d)
    if best:
        resids.append(best[0]); gains.append(best[1]); lags.append(best[2])
print("windows %d: max resid %.3f mean %.3f LSB; gains %.4f..%.4f; lags %d..%d samples" % (
    len(resids), max(resids), float(np.mean(resids)), min(gains), max(gains), min(lags), max(lags)))
bad = [(round(i * 0.1, 1), round(e, 2)) for i, e in enumerate(resids) if e > 1.0]
print("windows over 1 LSB:", bad[:20], "..." if len(bad) > 20 else "")
# Trim capture at the aligned start of the track (ref[0]), so pcm-lag.py
# compares window i of guest with window i of ref at lag 0.
trim = g[off:off + len(r)]
trim.astype('<i2').tofile(out_trim)
print("trimmed from sample %d (%.4f s), %d frames (%.2f s) -> %s" % (
    off, off / R, len(trim), len(trim) / R, out_trim))
