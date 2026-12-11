# The panic site is a guard now; HEAD alone is red for a reason older than it

Machine: linux (this workstation). Host only: nothing deployed, no player contact.

## What the guard is

`s5l8702_panic_site_check(site_word, slot_value)` in `firmware/runner/s5l8702.c`,
declared with `S5L_PANIC_SITE_PC 0x0817b444` in `s5l8702.h`. It returns NULL when
the site word is `ldr r1,[r1,#40]` (`0xe5911028`) and the slot holds a DRAM
address inside `s5l8702_dram_bytes()`, or a static reason otherwise. The fetch
probe calls it whenever the watched address is that site and exits 1 on a reason.

## Measured at 60f6b6d (worktree)

    s5l8702: guard site=e5911028 slot=0898baec -> pass
    s5l8702: guard site=e5911028 slot=ea000002 -> the slot holds a branch encoding, not a pointer
    s5l8702: guard site=e5911028 slot=eb000002 -> the slot holds a branch encoding, not a pointer
    s5l8702: guard site=e1a0000d slot=0898baec -> the site word is not ldr r1,[r1,#40]
    s5l8702: guard site=e5911028 slot=00000028 -> the slot is not a DRAM address in the guest's range
    s5l8702 unit tests: PASS          (exit 0)

    pc hit: 0817b444 fetched insn=e5911028, r0=097150c0 r1=0898baec … lr=0826bf5c
    pc hit: guard passed (site word e5911028, slot 0898baec)
    pc hit: continued at 0817b448 · then at 0829149c · then at 082914a0
    cpu: first frame presented at 834817575 instructions → test-classic-ui: PASS
    (no "fault state" line)

The first version of the predicate passed `0x00000028` because page 0 IRAM maps,
and called `0xeb000002` unmapped instead of a branch; the test failed on both
from the printed values, and the predicate was corrected to the DRAM window and
to the B/BL opcode bits (27:25 = 101).

## Two things the next session must know

1. **`a906dfa` was made from a stale index** and reverted `68726f2`'s `interp.c`
   probe and its document additions. `60f6b6d` restores them. A commit made with
   `GIT_INDEX_FILE` must not be followed by a plain `git commit` on the real
   index until that index is refreshed.
2. **HEAD alone is red in the unit test**, at `test-s5l8702.c:112`
   (`a6.r[0] == refused || fc.r[0] == refused`), and it was red at `a906dfa`
   before this work: `git archive a906dfa` + the same script exits 134. The
   worktree is green because an uncommitted peer change rewrites that block with
   `MRC_CP15` and adds `wheel_wait_us`. The guard commit does not touch that
   assertion; whoever owns it should land it.

## Open

The one unexplained path: a guest writing that slot itself. The guard now fails
such a run at the site, but the writer is still unidentified, and no search for
it was repeated in this pass.
