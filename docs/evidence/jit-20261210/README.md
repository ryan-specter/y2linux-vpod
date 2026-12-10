# JIT on against JIT off, on the player, 2026-12-10

`report.txt` holds the raw status lines from three runs of a test build of the
runner on the Y2, a copy of the disk image, and the field definitions.

What it proves:

- A run with `NOJIT=1` **completes** on the player with the fix in
  `firmware/runner/jit.c` (`jit_flush()` returns when `g_code` is null). Before
  the fix the same run died in its first second with
  `FATAL: fault inside the runner (sig=11 addr=00000000)`; the status line here
  is a full 25 s run ending `rc=0`.
- With the JIT on, the same 25 s of wall clock completes 212,446,921 guest
  instructions against 91,752,425 without it.
- Like for like: the first sample of a 62 s `NOJIT=1` run at or above
  212,446,921 instructions reads 215,693,615 at `gt=56019 ms`, against
  `gt=23772 ms` for the JIT run. That is the 2.35× this project quotes.

What it does not prove:

- Nothing was deployed. The player still runs
  `md5 c2bd412d0a3d105f57299c86a6df3b03` in `/data/podium/guest/`, which still
  dies with `NOJIT=1`.
- Only 25 s and 62 s of one boot each; no menu work, no playback, no frame rate.
- The two runs end in different phases of the boot (`ata=541` against `167`),
  which is why the like-for-like figure uses the same instruction count and not
  the same wall clock.
- `p0=` is a JIT-path counter; it reads zero with the JIT off, which does not
  mean page 0 costs nothing there.
