# 2026-12-29 00:43Z Buffy: Mac disk cleanup (8 GB -> 48 GB free)

The Mac was at 97% full (8.1 GB free). I removed only scratch and old build
output, and nothing that a release or the current r17 work needs:

- `.tmp-fmshot/ui1/*.ppm`: 68,401 raw framebuffer frames (33 GB) left by the
  FM radio screenshot loop at 22:41Z. `.tmp-fmshot/pr` and the folder stay.
  If the FM work needs frames, capture them again.
- `firmware/out/r16-backup-999d1ffa`, `r16-clean`, `r16-clean-f5`, `r16-final`
  (10 GB total): old clean build trees and the first r16 zips. r16 was
  published and verified at 19:46Z (see `20261228T1946Z-buffy-r16-published-verified.md`),
  so these copies are not needed.
- `/tmp/wintest`, `/tmp/y2lib`, `/tmp/podium-library-arm-old` (old test scraps).

Now 48 GB free on /System/Volumes/Data. Not touched: `~/.colima` (37 GB
Docker disk; colima is stopped and other agents use its images),
`firmware/.cache` (r17 caches kept), and all git-tracked files.

Buffy
