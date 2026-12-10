# The boot panic is a lost fault address, not a mystery

Photo of the panel: `OS PANIC / DATA ABORT`, `PC 0817B444`, `EXLR 0817B44C`,
`DFAR 00000000`, `DFSR 00000000`, `R1 00000000`. From `dis.txt`,
`817b444: ldr r1,[r1,#40]`, so the access is to `0x28` and `EXLR = PC+8` matches
the ARM abort entry.

**Cause:** `cp15_fsr[]`/`cp15_far[]` in `s5l8702.c` are read by `MRC` and never
written, so the panic screen prints two zeroes where the faulting address belongs.

**Fix (smallest complete):** write them in `note_unmapped()`, the one place the
machine refuses an access - `far[0] = addr`, `fsr[0] = 0x805` for a write or
`0x5` for a read (translation fault, section; WnR bit 11). Cited to the printed
`DFAR 00000000` against an access that provably has an address.

**Verified:** `tools/test-classic-ui` PASS after the change (837,761,397
instructions, 339 sampled, 406 exact colours).
**Not verified:** the panel itself. This host run takes zero unmapped accesses, and
the player's `runner-y2` is a different build, so `DFAR 00000028` can only be seen
after a deploy (owner's call) or a deliberate null dereference in the guest.

**Attribution warning, same pass.** Commit `a55f6af` also carries a peer's hunks in
`firmware/runner/s5l8702.c`: `usb_otg_rd`/`usb_otg_wr`, the two increments,
`s5l8702_usb_window_accesses()` and the `usb=%u/%u` field in the summary line.
They were staged when the commit ran, and this session did not write them. My own
lines in that commit are only the `cp15_far`/`cp15_fsr` block in
`note_unmapped()`. Nothing was lost; if that work belongs to another session, it
is already in history under the wrong message.
