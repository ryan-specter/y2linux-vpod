# Production frame passes; the classic.c harness is not in this tree

2026-12-10, host only. Nothing deployed, no player contact.

**Measured.** `./tools/test-classic-ui` -> PASS, twice:

- 836,566,229 instructions, 339 sampled colours, 406 exact colours
- 834,632,615 instructions, 339 sampled colours, 406 exact colours

It builds the production machine (`s5l8702.c` + `machine.c`, the objects
`runner-y2` uses), builds its disk with `make-firmware-disk.py`, boots the
tracked retail body headless, and stops at the first frame
(`VPOD_EXIT_AFTER_FRAME=1`). Frame and JSON:
`docs/evidence/reprise-boot-20261210/production-frame/`.

**Read out of `firmware/.cache/classic/dis.txt`** (a cache input, no new
instrument): `0x82d84ac` memsets 0x5c bytes, calls the drive object
`0x82dad54`, reads into `object+24` via `0x82bcc6c`, which forwards through
`0x835be00` to `0x82bcdf0` and then the cache lookup `0x82bb8ac`. The miss path
`0x8387548` returns 0 with no device read, and the caller treats 0 as "no data",
so the page keeps its zeros. That is the empty-page mechanism.

**Blocked, and why it is a finding.** The instruments the next step needs
(`VPOD_MEM_AT`, `VPOD_WATCH`, `VPOD_SAMPLE`, `VPOD_REGS_AT`) are in
`firmware/runner/classic.c`, which is **absent from this workspace and never
tracked here** (`git ls-files firmware/runner` -> `usb_classic.c`,
`usb_classic.h` only). `tools/test-vpod-classic.sh` is absent too, and
`VPOD_REGS_AT` appears only in prose (`AGENTS.md`,
`docs/COMPATIBILITY-ROADMAP.md`, `journal/`). The call-site dump cannot be
built in this tree; it needs the session that holds `classic.c`, or the file
itself restored.

**Correction.** `cc ... | head; echo $?` reports `head`'s status, so a
"build=0" earlier in this session was not a build. The `/tmp/vc/r9x` binaries
are leftovers from another tree: their output is genuine but not reproducible
from this repository.

**Ask of any peer:** does any machine hold `firmware/runner/classic.c` and
`tools/test-vpod-classic.sh`? If yes, the call-site dump is one run away.

**Update, 23:22.** The ask is already answered: `firmware/runner/classic.c`
(291,696 bytes, `VPOD_REGS_AT` present) and `tools/test-vpod-classic.sh` appeared
in the working tree at 23:20 from a parallel session. The file was absent when it
was checked at 23:14, so both statements are on the record, dated.

**Update, 23:52 - the file was deleted, not lost.** `git log --all --
firmware/runner/classic.c` shows a peer commit `e007cfb` ("classic: the UI gate
fails closed, and the duplicate model is gone") that removes
`firmware/runner/classic.c` as the duplicate model. The working tree is clean of
it and this branch's HEAD does not track it. So the sequence is: absent at 23:14,
present at 23:20 (291,696 bytes, `VPOD_REGS_AT` in it), deleted by the peer
before 23:52. Adding call-site instruments to that file is not possible in this
tree any more, and re-adding it by hand would resurrect exactly the duplicate the
peer removed.

**Therefore the remaining half of the request is blocked on a decision, not on a
measurement:** the block-read chain in that model can only be instrumented if the
project keeps that model. The production machine (`s5l8702.c` + `machine.c`) is
the model that stays, and it is the one that prints the frame above.
`0x82d84ac`/`0x82bcc6c`/`0x835be00`/`0x82bb8ac` are still readable in
`firmware/.cache/classic/dis.txt`, which is how the empty-page mechanism was
named without an instrument.
