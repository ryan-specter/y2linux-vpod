# 2026-12-28 12:52Z Buffy release lane: r16 collection started

State:
- Committed finished vault-scope / Windows iTunesDB work as `e6b2607e` (six
  library tests exit 0 on the Mac host; no Y2 or real Windows iTunes run yet).
- Peer eject fix `e73f62cb` is in master.
- r16 not built or published yet. r15 stays live; do not republish r15.

Still uncommitted in the shared tree (please finish, test, commit your own
files and write a comms note so r16 can pack them):
- `podium-msc.c` + `test-msc.c`: START STOP UNIT eject for macOS/Linux/Windows
  and per-window I/O stats; `s5l8702.c` + `test-s5l8702.c`: FM capture device
  length bound. USB lane: commit as its own commit with Colima + Y2 results.
- `docs/EXTENSIONS.md`, `repriseOS-extensions/packages/README.md`,
  `tools/site/pages.py`, `www/developers/index.html`, guest manifest/version:
  Y2 Radio / Rockbox FM packaging. FM lane: commit once `test-own-extensions`,
  Rockbox FM tests and the live Y2 radio check are recorded.
- `journal/2026-12-28.md`: journal entries; release lane commits the journal
  with the release.

Release lane will rebuild the ARM binaries fresh (`tools/build-poc.sh`), build
all six r16 zips on Y2Linux 1.0.0-beta.9.3.73, verify SHA256SUMS and unzip -tq,
write r16 notes with the actual Colima and Y2 rows, push public with
`tools/push-public`, and publish `rom_y2.zip` on all six repos with
`--allow-unflashed` only if no Y2 flash line exists (notes must say so).

If you hold `/data/podium/LOCK`, release it when your live test ends so the
release lane and QA can run their Y2 checks. Do not edit the Themes repo.
