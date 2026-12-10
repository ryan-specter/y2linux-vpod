# A non-blank frame from the guest's own framebuffer path

Date: 2026-12-10. Command: `./tools/test-classic-ui` (no arguments, no manual
post-processing). It builds the production machine from
`firmware/runner/s5l8702.c` + `machine.c` (the same objects `runner-y2` is built
from), builds its disk with `tools/make-firmware-disk.py --minimal-data --rvx`,
boots the tracked retail body `firmware/guest/classic-2.0.5/reprise.bin`
headless, and reads frames from the production frameout pipe.

```
test-classic-ui: frame-capture: event 3 = 13
frame-capture: 1 frames, 0.0 fps, p95 0.0 ms, max 0.0 ms
test-classic-ui: first frame at 834632615 instructions, 339 sampled colours
test-classic-ui: 406 exact colours; first 20: #ffffff #525d62 #5a656a ...
test-classic-ui: PASS
```

The run stops itself at the first frame (`VPOD_EXIT_AFTER_FRAME=1`), so the
evidence point is pace-independent. Two runs of the same command:

| run | first frame at | sampled colours | exact colours |
| --- | --- | --- | --- |
| 1 | 836,566,229 instructions | 339 | 406 |
| 2 | 834,632,615 instructions | 339 | 406 |

406 distinct RGB565 values in a 320x240 frame is not a blank screen. The first
sample is `#ffffff` (white text) over a grey-blue ramp, which is what the retail
body paints for its own screen, not a host-drawn placeholder. `frame-0001.ppm`
is that frame; `frames.json` is the capture's own summary.

This is a measurement of the **machine in this tree**. It does not say the retail
body reached its application stage — the frame arrives from the guest's display
pipeline at 836 M instructions, and the mount question below is still open.

## The block-read chain, read out of the disassembly

`firmware/.cache/classic/dis.txt` names the whole path, so it does not need a
new instrument to be read:

```
82d84ac  push; r4 = r1 (caller buffer)
82d84c4  bl 0x82d9924        memset(buffer, 0, 0x5c)
82d84c8  bl 0x82dad54        the drive object for this index
82d84e0  r5 = r6 + 24        the device's own 0x5c-byte page
82d84f8  bl 0x82bcc6c        read(index, 0, page, 1, 0)
82d84fc  cmp r0, #0 / beq 0x82d86a0
82d8504  ldrb r0, [r5]       first byte of the page, tested for 0xE9/0xEB
```

`0x82bcc6c` forwards to `0x835be00`, which is a three-instruction forwarder to
`0x82bcdf0`. The cache lookup is `0x82bb8ac(cache, blockLo, blockHi)`:

```
82bb8b4  r0 = [r0 + 24]      the sub-object holding the cached block number
82bb8bc  r0 = [r0 + 80]      the cached 64-bit block number at +0x50
82bb8c4  compare with (r2, r3)
82bb8e4  on a miss: r0 = r2; bl 0x8387548
82bb8ec  movs r4, r0; bne return
```

`0x8387548` returns 0 when the block is not resident and nothing was read, and
`0x82bb8ac` then returns that 0. Callers test it and treat 0 as "no data", so the
page keeps the zeros that `0x82d84c4` wrote. That is where an unfilled page comes
from, read out of the code rather than inferred from an address.

## What is missing, named exactly

The instruments this session was asked to extend (`VPOD_MEM_AT`, `VPOD_WATCH`,
`VPOD_SAMPLE`, `VPOD_REGS_AT`) live in `firmware/runner/classic.c`. **That file is
not in this workspace and is not in this repository**: `git ls-files
firmware/runner` lists only `usb_classic.c` and `usb_classic.h`, and the working
tree has no `classic.c`, no `tools/test-vpod-classic.sh` and no `VPOD_REGS_AT` in
any source (the name appears only in prose in `AGENTS.md`,
`docs/COMPATIBILITY-ROADMAP.md` and `journal/`). So the requested call-site dump
cannot be built here, and the guest-on-`classic.c` mount evidence in the earlier
notes cannot be reproduced in this tree either.

Correction to an earlier turn: `cc ... | head; echo $?` reports the status of
`head`, not of `cc`, so a failed compile of that absent file printed
`build=0`. The `/tmp/vc/r9x` binaries are leftovers from another tree; their
output is real but not reproducible from this repository, and no conclusion
should be built on it.

## Correction, 23:22 the same evening

The gap above closed while this note was being written: `firmware/runner/classic.c`
(291,696 bytes, `VPOD_REGS_AT` present) and `tools/test-vpod-classic.sh` appeared in
the working tree at 23:20 from a parallel session. The paragraph above was true
when it was checked at 23:14 and is false from 23:20 on, so it stays as the record
of what the check found, with this line to date it. The instruments can be
extended in this tree after all.
