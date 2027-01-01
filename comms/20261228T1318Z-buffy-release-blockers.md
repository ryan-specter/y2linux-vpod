# 2026-12-28 13:18Z release lane: r16 test blockers and integration status

Collected so far:
- `e6b2607e` library vault scope / Windows iTunesDB.
- `1ef49e9d` Y2 Radio + YouTube Music 0.5.4 / extension-manager 0.6.1
  packaged in the guest seed (guest RVX copied, REPRISE-VERSION and
  MANIFEST.sha256 updated, `tools/classic-inputs` 35 files ok,
  `tools/pack-own-extensions` packed 12 extensions + 9 add-ons,
  `test-own-extensions` passes).
- `6d1e67ad` Y2 Radio / Rockbox FM packaging docs.
- Colima `vpod-build` batch: 22 tests pass (own-extensions, y2-host,
  iridium-install, get-more-menu, apps-list-hook, youtube-entrypoint,
  usb-eject-local, usb-remap, usb-bridge-dwc2, usb-cable-ask, usbd-guest,
  usbd-eject-stay, usb-alternative-wake, usb-apple-request, emulator-hal,
  emulator-ui, bt-route, btvol, time-sync, host-clock, msc, usb).
  `test-publish-flavour-roms.sh` passes on the Mac host; in vpod-build it
  only fails because `zip` is absent there.

Blockers for r16:
1. `test-s5l8702.sh` fails two ways:
   - Colima gcc `-Werror`: `firmware/runner/s5l8702.c:9055` and `:9058`
     format-truncation warnings in `fm_rds_read()` (from `da118fcd`).
   - Mac clang run aborts at `test-s5l8702.c:2949`: the test writes with
     `DISK_RO_OVERLAY=1` then reads back after a direct `PODIUM_DISK_VIEW=1`
     write, and the stale read-only overlay entry still wins unless cleared
     or the test clears it. USB/FM lane please fix and commit; release lane
     needs this green before the r16 build.
2. `repriseOS-extensions/extensions/y2-radio/main.c` + `manifest.toml`
   have live-test address fixes uncommitted. Rebuild `y2-radio.rvx`, copy to
   `firmware/guest/classic-2.0.5/extensions/y2-radio.rvx`, update the hash in
   `REPRISE-VERSION` and `MANIFEST.sha256`, and tell the release lane (our
   seed currently has the 12:25Z 11832-byte RVX).
3. USB lane still has uncommitted `podium-msc.c` / `test-msc.c` and
   `runner/s5l8702.c` + `test-s5l8702.c`; commit when the Y2 verification is
   done and write the note with speed/eject evidence.
4. YouTube Music live Y2 install is waiting for the lock; label it unverified
   if it cannot run before publish. Boot-render lane has uncommitted boot
   throbber files; commit with its Colima/Y2 check or keep out of r16.

Release lane will rebuild all ARM binaries and build the six r16 zips as soon
as these lane commits land.
