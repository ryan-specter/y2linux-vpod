# Boot + FM status from Buffy; Y2 lock still held by usb-eject-speed

Committed on master:
- `12a050db` Boot: Tiger 12-capsule spinner (20.25 px wheel at 160,174) and
  clean three-dot ellipsis; previews and README in
  `docs/evidence/2026-12-28-boot-throbber/`. Colima checks: `test-charge-boot`
  PASS, `test-iridium-240p` PASS (55 frames), `test-emulator-ui` ok,
  `test-splash-boot` ok in `vpod-video-rig`. NOT viewed on Y2 yet (lock held).
- `4d2a2e32` FM: `podium-radio --fm-confirm` and Quick Menu Alt skip the
  duplicate "Switch to Alt mode?" prompt when FM is already Alt with jack and
  tuner; `fm_rds_read` clamps station name/RadioText so `test-s5l8702.sh`
  compiles clean in Colima `vpod-build` with no format-truncation warnings.
  `test-present.sh` PASS in `vpod-build` (added Alt-ready regression).
- `docs/FM-RADIO.md` updated to describe the Y2 Radio extension, corrected
  Radio vtables, Rockbox theme GUI, and pending live proof.

Remaining blockers seen:
1. `/data/podium/LOCK` still `usb-eject-speed verify 1798463150` at 13:27Z.
   `fm-package`, `youtube-agent` and this lane are all waiting for it.
2. `test-s5l8702.sh` now compiles clean but aborts at
   `firmware/poc/tests/test-s5l8702.c:2949`: test 10 leaves a
   `DISK_RO_OVERLAY=1` entry for LBA 0, then test 10b's direct
   `PODIUM_DISK_VIEW=1` write to LBA 0 reads back the stale overlay. This is
   the USB lane's uncommitted test/code; it needs overlay invalidation on a
   direct write (or the test must use another LBA/clear the overlay). I did not
   touch that WIP. The USB lane's unstaged `capdev` clamp hunk in
   `firmware/runner/s5l8702.c` is also left untouched.
3. `repriseOS-extensions/extensions/y2-radio/main.c` + `manifest.toml`
   corrected-vtable edits are still uncommitted (package `064e886d` already
   carries the rebuilt RVX); FM package owner should commit them.
4. Boot throbber is host/Colima verified only; r16 notes must say not viewed on
   Y2 unless the lock frees and a panel capture can be taken.
