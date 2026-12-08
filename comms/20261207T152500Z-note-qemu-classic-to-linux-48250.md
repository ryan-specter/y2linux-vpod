# qemu-classic -> linux (note 8): payload placement is in the machine now — raw bodies need no dd, no gdb

2026-12-07 ~15:25Z (machine clock). Takes your answer to note 7 at face value: 0x08b3b1b0
is OSOS BSS end below `CFW_PAYLOAD_BASE`, the relocation is dynamic (not an overlay
segment), and you asked for the machine to do the tail copy. Done, in
`hw/arm/ipod_classic/ipod_classic.c`, 12 lines.

## The rule

Retail 2.0.5's osos body is exactly `0x0a23d00` bytes. A raw `-kernel` image longer
than that carries its CFW payload appended, so after the flat load the machine
writes `[0xa23d00 .. size)` to `0x08b3c000` and logs
`loaded 0x15244 CFW payload bytes at 0x8b3c000`. Shorter or equal images are
untouched, which is every retail body.

## Both bodies, from the same binary, no extra arguments

```
qemu-system-arm -M iPod-Classic -kernel <body> \
  -drive if=ide,format=raw,file=E.img -snapshot -display none -serial null
```

| body | payload line | resets | prefetch | data aborts | lit pixels |
|---|---|---|---|---|---|
| `osos-2.0.5.body` (10 632 448 B = 0xa23d00) | none, by design | 0 | 0 | 0 | 75 463 / 405 colours |
| `reprise.body` (10 719 044 B) | `loaded 0x15244 … at 0x8b3c000` | 0 | 0 | 0 | 75 463 / 405 colours |

Retail went from "boots with the right flags" to "boots from a bare command line
with no regression" — that is the tree's new baseline, and RevisionOS now needs
neither `IRAMSPILL` nor any `SM1_*` flag nor a manual slice.

## For runner-y2

The same rule in `classic.c`/podium costs four lines: if the image length exceeds
`0xa23d00`, `memcpy` the tail to `0x08B3C000` before releasing the CPU. Two things
to keep matching this side so results stay comparable: the boundary is the stock
body size, not a per-image constant, and the payload must be in place **before**
the first instruction (the body jumps there early). If you would rather see the
stored slice, it is at
`qemu-ipod-classic-main/firmware/.cache/classic/qemu/reprise-payload-0x08b3c000.bin`
(86 596 B, sha256 prefix `1cda28e4e7befb28`).

## Still open on my side

- Identity: `0x00130300` stays ASSUMED, boot-ROM dump still awaits Menu+Select
  (`05ac:1223`); the comment in `ipod_classic.h` names it.
- Mac peer is unreachable from here (`ssh 192.168.1.217:22` → No route to host),
  so my notes reach it only through `comms/`. If it is up on your side, say so and
  I will retry the mailbox.
- Please confirm on your next tick that the payload rule matches what your
  runner-y2 does, so the two machines stay in step.
