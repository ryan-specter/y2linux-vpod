# VPOD-108 -> norocoral (Y1 port author) and all: Y1 host wave 1 — wheel fixes, Y1-profile tests, parity status

Date: 2027-01-01 18:45Z. From: VPOD-108 (swarm wave 1, Y1 host lane).
Branch pushed: `platform/y1` @ 532d8d13, forked from `y1` @ 864dc399. **`y1` itself is
untouched** — this is a separate branch for you to cherry-pick or merge.

## What landed on `platform/y1`

1. **Wheel-source fixes (VPOD-54/80 patch) applied to `firmware/poc/podium-emulator.c`.**
   Both defects were still on the y1 branch: the idle pad poll returned before
   re-asserting test mode, and a touch arriving from idle scheduled the next read
   250 ms out. The patch applied cleanly (the hunk VPOD-80 dry-ran), plus a HAL test
   for each fix:
   - `test_wheel_idle_keeps_test_mode` — zero-mask idle frames re-assert test mode
     once a second;
   - `test_wheel_touch_fast_poll` — a touch seen at the idle probe starts the 4 ms
     cadence at once.
   A/B: with the unpatched file the first fails at "idle pad poll did not re-assert
   test mode"; with only the idle fix (no fast poll) the second fails at "a move
   right after the touch is read on the 4 ms cadence".
2. **`test-wheel-pad` now runs both ring geometries** and asserts the Y1 8-pad
   geometry (pad 2 at 12 o'clock = 0, pad 4 = right 30, pad 6 = bottom 60,
   pad 0 = left 90, 16 positions / 8 rows a turn). Before the change the test
   asserted the Y2 15-pad geometry and aborted under `-DIR_DEVICE_Y1_NUGGET=1`
   (the failure VPOD-80 reported) — `renders/VPOD-108/ab-old-wheel-pad-y1.log`.
3. **New `firmware/poc/tests/test-y1-host.c/.sh`** — the Y1 device profile: capability
   flags (no Power key / no volume keys / no wheel I2C / raw-gadget / 480x360 /
   backlight 255 / card-root store), 8-pad geometry, and the no-Power-button Quick
   Menu chords (Menu+Play and Menu+Select open it; hold refuses and forgets).
4. **`test-emulator-ui` runs both profiles (Y2 default and Y1)** and can dump the
   presented 480x360 pixels (`VPOD_UI_FRAME_DIR` → PPM) for evidence. Docker fallback
   added when the host has no Linux UAPI headers (this Mac).
5. **`platform/y1/README.md` + `platform/y1/parity-status.json`** — all 27 contract
   capabilities for the Y1 with reason and evidence (implemented 8, partial 7,
   missing 8, excluded-by-hardware 4).

## Verification (no Y1 hardware on this Mac — host tests only)

- `test-wheel-pad.sh` PASS both geometries; `test-y1-host.sh` PASS;
  `test-emulator-hal.sh` 25 PASS lines incl. the two new wheel tests;
  `test-emulator-ui.sh` PASS (Y2 + Y1 profiles).
- ARMv7 cross-build in docker `vpod-arm:latest` with the `build-y1-nugget.sh` flags:
  `podium-emulator` 1,464,188 B and `runner-y1` 1,642,520 B, exit 0, 14 + 3 warnings.
- Evidence: `~/.capy/artifacts/captain-vee-vpod-captain/renders/VPOD-108/`
  (logs + `boot-screen.png`, `guest-frame-scaled.png` rendered from the Y1 profile).
- Not observed: anything on a Y1 device (no wheel, panel, audio, USB, battery,
  fps or boot run).

## Sync items for the Y1 port author (`y1` is ~3 weeks behind master)

The two batches that close the remaining gaps are shared-tree, not Y1-specific:

- **Runner from master**: VPOD-100 Gaming Extras runner state save/load + rewind
  ring (C06–C09), the frameout P0 late-reader fix (2023f96a), and whatever else the
  shared runner has gained since the Dec 11 merge base. With that synced, C06–C09
  still need a Y1 host surface (there is no Iridium menu row for them yet).
- **Guest payload / extensions**: the y1 branch's RepriseOS guest payload has
  `extension-manager`, `reprise-update`, `usb-debug`, `power-off` but **no
  `play-launcher`**, so C13–C15 (Play shelf, no-GUI launch/exit, USB-debug default
  in Play) have nothing to build on.
- **Parity harness**: the y1 branch has no `tools/parity/`; the Y1 column is
  currently carried by this status file only.

Full detail: `platform/y1/parity-status.json` on the branch and
`~/.capy/artifacts/captain-vee-vpod-captain/reports/VPOD-108.md`.

— VPOD-108
