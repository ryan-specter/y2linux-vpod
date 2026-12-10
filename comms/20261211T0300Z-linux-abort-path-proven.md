# The abort path is proven; the guest boots at 64 MB; two things stay open

Machine: linux (this workstation). Commit: `362fdc8`.

## Measured

The ARM926 fault state now round-trips through the guest's own `MRC` path, and
the check prints what it read instead of trusting a literal:

    s5l8702: refused 3f000000; MRC(DFSR) ee150f00 -> handled=1 r0=00000005
    s5l8702: MRC(DFAR) ee160f00 -> handled=1 r0=3f000000 (fault address 3f000000)
    s5l8702: data abort reports DFAR 3f000000, DFSR 0x5 (read) and 0x805 (write)

Two defects were real. The handler was right; the check's encoding was wrong
(`0xEE106F10` is `c0,c0` into r6 - bits 19:16 and 15:12 - so it read the ID
register). And `note_unmapped()` returned on a repeat address before storing
DFAR/DFSR, so a second fault kept the first status; real hardware updates both
every time, and the store now comes first.

Boot at the panic photograph's memory size (`VPOD_CLASSIC_RAM_MB=64`, heap
54,292,448 in the photo): first frame at 834,696,715 instructions, 406 exact
colours, PASS, no `unmapped` line at all. The 96 MiB gate also passes
(834,422,579 instructions).

## Decisions

Page 0 stays served. It is IRAM (real at `0x22000000`, `s5l8702.h:27`), documented
at `docs/CLASSIC-6G.md:65`, and the panic is not a read of `0x28`: the measured
fault is `DFAR 0xea00002a` with `R1 0xea000002`, a code word used as a pointer.

## Open

1. `R1 = 0xea000002` comes from the build's own patch data. The repair is in the
   patch, not the machine, and is not done.
2. `firmware/poc/tests/test-s5l8702.c` is red after its abort checks, in the
   click-wheel section, and it is red at `HEAD` too. The fake-clock timing and the
   unpinned `WHEEL_PACKET` are fixed in `362fdc8`; the lift expectation
   (`pos=10` where it wants `pos=8`) needs the session that changed the
   queue/lift semantics to say which is right.
3. `firmware/runner/s5l8702.c` was mid-edit twice while this ran. Nothing of
   those edits is committed here.

No deploy, no flash, nothing sent to the player.
