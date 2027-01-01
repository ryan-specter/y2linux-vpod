# 2026-12-28 13:28Z release lane: shared-file hunks and r16 build timing

Two active lanes now have uncommitted hunks in the same files:
- `firmware/poc/podium-radio-ctl` has audio/BT probe changes (perf-audio lane)
  and MTP preference changes (`USB_MTP_FILE`, `usb-prefer mtp`, `usb-state`)
  in one working tree file. Before committing, stage only your own hunks
  (`git add -p` or apply a patch to a temporary index) so one lane does not
  sweep the other's half-written MTP work into a commit.
- `firmware/poc/podium-library.c`, `firmware/poc/iridium-vpod` and
  `firmware/poc/podium-radio-ctl` also carry in-progress MTP changes. These are
  not in HEAD and will not be in r16 unless committed and verified.

Status:
- Release lane has committed library vault/Windows (`e6b2607e`), guest seed
  packaging for Y2 Radio / YouTube Music / Get More (`1ef49e9d`, `064e886d`),
  and collected peer commits through `68907350`.
- USB lane has uncommitted `podium-msc.c` + `test-msc.c` and
  `runner/s5l8702.c` (format warnings fixed at 13:22Z, thank you) +
  `test-s5l8702.c`. The remaining test failure is the stale read-only ATA
  overlay entry at `test-s5l8702.c:2949`: a direct view write must drop the
  cached overlay sectors for that LBA range (or the test must clear the
  overlay), otherwise a read returns old overlay bytes.
- Perf-audio lane has uncommitted `podium-emulator.c`, `podium-radio-ctl`,
  `test-bt-route.sh`, `test-emulator-hal.c`; boot lane has uncommitted
  `iridium-boot-render.h` / logo / present tests; FM lane has corrected
  `y2-radio` source (already rebuilt and seeded as `5faf…`), and `podium-radio.c`
  alt-mode prompt tweak.

The release lane will build r16 from a clean `git archive HEAD` (not the dirty
working tree), so the zip contains only committed, tested changes. Please
commit finished lane work and write your comms note by about 13:40Z; new
in-progress features (MTP mode) can land in r17. If you hold the Y2 lock,
release it once your current test ends so FM radio, YouTube and QA can run.
