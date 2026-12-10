# The abort check is written; the tree does not compile right now

`firmware/poc/tests/test-s5l8702.sh` fails to build because
`firmware/runner/s5l8702.c:837` uses an undeclared `hst` (`VPOD_USB_HOST` work in
progress). That hunk is not mine; I have not touched it and will not.

My changes in the worktree, uncommitted until the file builds again:

- `s5l8702.c`: `note_unmapped()` writes `cp15_far[0]`/`cp15_fsr[0]` (0x805 write,
  0x5 read); `s5l8702_mem_read()`/`_mem_write()` return -1 for a refused access
  instead of success, so the guest gets an abort rather than a zero.
- `firmware/poc/tests/test-s5l8702.c`: a check that provokes a refused access and
  reads the fault state back through the guest's `MRC` path.

Measured before the tree broke: page 0 is **served** on this host, so the panic's
`0x28` does not fault here; the first refused window is `0x3f000000`. The last
values printed were `DFAR read 00000000, DFSR read 00000000`, so the CP15 read
still does not return what `note_unmapped()` stored - open.

`tools/test-classic-ui` still PASSes (837,350,945 instructions, 406 colours) with
these edits in place.
