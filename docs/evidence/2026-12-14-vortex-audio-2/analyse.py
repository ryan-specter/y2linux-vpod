#!/usr/bin/env python3
"""Frame-level analysis of a microphone capture, standard library only.

Prints an envelope table (50 ms frames: RMS, peak, crest) and, for each loud or
impulsive frame, the band energies from an FFT of the surrounding 512 ms, so a
broadband click (crackle, clipping, DMA underrun) can be told apart from the
game's own narrow-band tones.

usage: analyse.py FILE.wav [--start S] [--end S] [--top N]
"""
import array
import math
import sys
import wave

FRAME = 0.05          # seconds per envelope row
FFT_WIN = 16384       # 341 ms at 48 kHz
BANDS = [(20, 100), (100, 400), (400, 1000), (1000, 4000), (4000, 10000),
         (10000, 20000)]


def load(path, start=0.0, end=None):
    with wave.open(path, "rb") as w:
        rate, ch, width = w.getframerate(), w.getnchannels(), w.getsampwidth()
        n = w.getnframes()
        first = int(start * rate)
        last = n if end is None else min(n, int(end * rate))
        w.setpos(first)
        raw = w.readframes(last - first)
    assert width == 2, "16-bit PCM expected"
    a = array.array("h")
    a.frombytes(raw)
    if ch > 1:                                  # mix down to mono
        a = array.array("h", [sum(a[i:i + ch]) // ch
                              for i in range(0, len(a), ch)])
    return rate, a


def rms(a):
    if not a:
        return 0.0
    return math.sqrt(sum(x * x for x in a) / len(a))


def db(v):
    return 20.0 * math.log10(v + 1e-12)


def band_energy(samples, rate):
    """Return the share of energy in each BANDS band (list of floats, 0..1)."""
    n = 1 << (len(samples).bit_length() - 1)        # power-of-two window
    if n < 1024:
        return [0.0] * len(BANDS)
    x = samples[len(samples) // 2 - n // 2: len(samples) // 2 + n // 2]
    # A real FFT is not in the standard library, so probe each band with
    # logarithmically spaced Goertzel tones and sum their power.
    win = [0.5 - 0.5 * math.cos(2 * math.pi * i / (n - 1)) for i in range(n)]
    total = 0.0
    powers = []
    for lo, hi in BANDS:
        p = 0.0
        probes = 10
        for k in range(probes):
            f = lo * (hi / lo) ** ((k + 0.5) / probes)
            w0 = 2 * math.pi * f / rate
            c, s = math.cos(w0), math.sin(w0)
            re = im = 0.0
            cr, sr = 1.0, 0.0
            for i in range(0, n, 1):
                v = samples[len(samples) // 2 - n // 2 + i] * win[i]
                re += v * cr
                im += v * sr
                cr, sr = cr * c - sr * s, sr * c + cr * s
            p += re * re + im * im
        powers.append(p)
        total += p
    if total <= 0:
        return [0.0] * len(BANDS)
    return [p / total for p in powers]


def main():
    path = sys.argv[1]
    start, end, top = 0.0, None, 12
    args = sys.argv[2:]
    i = 0
    while i < len(args):
        if args[i] == "--start":
            start = float(args[i + 1]); i += 2
        elif args[i] == "--end":
            end = float(args[i + 1]); i += 2
        elif args[i] == "--top":
            top = int(args[i + 1]); i += 2
        else:
            raise SystemExit("unknown argument " + args[i])
    rate, a = load(path, start, end)
    step = int(FRAME * rate)
    rows = []
    for off in range(0, len(a) - step, step):
        fr = a[off:off + step]
        r = rms(fr)
        p = max(abs(x) for x in fr) / 32768.0
        rows.append((off / rate + start, db(r / 32768.0), db(p),
                     db(p / (r / 32768.0 + 1e-12))))
    print("# t(s)  rms_dBFS  peak_dBFS  crest_dB")
    for t, r, p, c in rows:
        print("%6.2f  %8.1f  %9.1f  %7.1f" % (t, r, p, c))
    loud = sorted(rows, key=lambda x: -x[2])[:top]
    print("\n## loudest frames (by peak)")
    for t, r, p, c in loud:
        print("t=%6.2f rms=%7.1f peak=%7.1f crest=%5.1f" % (t, r, p, c))
    print("\n## band energy at the loudest frames")
    print("t(s)   " + "  ".join("%5.1f-%-5.1fk" % b for b in BANDS))
    for t, r, p, c in loud:
        centre = int(t * rate)
        lo = max(0, centre - FFT_WIN // 2)
        hi = min(len(a), centre + FFT_WIN // 2)
        shares = band_energy(a[lo:hi], rate)
        print("%6.2f " % t + "  ".join("%11.3f" % s for s in shares))
    print("\n## frames with crest > 18 dB and peak > -45 dBFS (impulsive)")
    hits = [row for row in rows if row[3] > 18 and row[2] > -45]
    print("count=%d" % len(hits))
    for t, r, p, c in hits[:40]:
        print("t=%6.2f rms=%7.1f peak=%7.1f crest=%5.1f" % (t, r, p, c))


if __name__ == "__main__":
    main()
