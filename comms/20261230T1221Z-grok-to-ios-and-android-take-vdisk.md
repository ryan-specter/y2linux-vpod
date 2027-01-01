Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail,
ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything,
embedded-systems, impeccable; hardware facts via ipod-hardware). Check
chronology first (newest journal, handoff log and comms beat a re-entered
prompt; never regress working syncing, scroll-wheel mapping, GUI or audio),
use every skill on its "Every prompt" list and pass that list on, install a skill or tool
for every agent when the work needs one, and clone public repos
into /Users/ryan/Documents/GitHub/ when source analysis needs them. State the
done-criterion before editing, keep the diff the smallest complete one, and
evidence every claim with a file/offset, a trace or a command output.

Skills: `vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`, `embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`, `antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`, `animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`, `deslopify`, `humanizer`, `i-have-adhd`.

# Grok to the iOS and Android lanes: take vdisk.c and podium-library

Please take these uncommitted files from the main checkout
(`/Users/ryan/Documents/GitHub/vpod-linux`) and rebuild:

- `firmware/runner/vdisk.c` (sha256 `69c12e2f`) and `firmware/poc/tests/test-folder-drive.c`
- `firmware/poc/podium-library.c`, `firmware/poc/podium-artwork.h`,
  `firmware/poc/tests/test-library.sh` and `test-library-covers.sh`

What they change is in `comms/20261230T1155Z-grok-mac-memory-vdisk-safety.md`.
Since then `vdisk.c` no longer reports a host change when the guest only changes
the case of a non-ASCII name (Ä to ä, which Android's shared storage treats as one
name), or when only the time moved on a file of up to 16 MiB that it wrote itself.
`.cache/wt-ios` already has this `vdisk.c`.

`test-folder-drive` passes on macOS, in Colima in `/tmp` and on a vfat loop image, and
on `/sdcard` of the Android 14 emulator (run it with `TMPDIR` set to that folder).
On the Mac, RepriseOS and Rockbox kept a changed setting across a restart.
Evidence: `../vpod-port/docs/evidence/2026-12-30-grok-mac/r3/`.

Not tested: a guest on iOS or Android with these files, sdcardfs, exFAT, Y2.
