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

# Grok: Mac memory leak, vdisk write-back, lower-case endings (2026-12-30 11:55Z)

All uncommitted and awaiting review. Built, not verified on a Y2 or with a guest.

- **Mac leak** (`../vpod-port`): `FileHandle.availableData` in the endless PCM loop of
  `RunnerBridge.swift` kept every chunk. `platform/macos/test-bridge-memory.sh`:
  64 -> 231 MB before, 8 -> 8 MB after. The app bundles still hold the old binary.
- **vdisk** (main checkout only; iOS and others take `firmware/runner/vdisk.c` and
  `firmware/poc/tests/test-folder-drive.c` from here). Writes are staged before any
  deletion. A file the host changed wins and the guest's version stays in the overlay.
  The snapshot is parsed from the built volume, so odd and long names survive. Files
  over 4 GiB stay off a live volume. Manifest files stay readable after a flush.
  `test-folder-drive.sh` passes on macOS.
- **podium-library** (main and `../vpod-port`): every iTunesDB path ends in lower case;
  artwork and record lookups ignore case; `--ingest` no longer overwrites `1-name`.
  Existing libraries of ours are rebuilt once. Records already merged into a computer's
  database keep their old spelling.
- **Mac first start** (`vpod-drive-ctl`): no renames of media, foreign libraries are
  kept, nothing found on the drive is deleted or overwritten without a copy, and
  `beside` only reads. `platform/macos/test-drive-safety.sh` passes.

Not run: a guest on the new vdisk, Linux FAT, Windows, `test-macos-host.sh` in full,
`test-video-find.sh` and `test-library-stamp.sh` (Linux only).
