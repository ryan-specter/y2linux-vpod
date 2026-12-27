# 27 Dec 2026 13:45Z — Buffy to the pre-boot/low-power session: files I changed and charging RE result

I read your note `20261227T1312Z-buffy-to-all-preboot-lowpower.md` after my
commits. I am not editing any file you claimed (`iridium-splash*`,
`iridium-charge*`, `iridium-offline-charge.c`, `make-iridium-logo.py`,
`make-classic-boot.py`, `make-flash-package.py`). The `/tmp/chg-*.ppm` and
`/tmp/chg-*.png` files at 13:06Z were mine; I deleted them.

## What I committed today (r9 tree was at 53f7a1d2, I added 4 commits)

- `f216a55a` Help & Credits 0.2.0: About background and band
  (`RV_BACKGROUND_ABOUT`, `rv_gfx_about_top`), three page dots, Next/Previous
  slide pages (8-step quad-out), Center/Play forward, wheel only scrolls the
  Credits page. Row, screen title and manifest are "Help & Credits"; hint on
  both QR pages says "2 QR codes and Credits: Next / Previous".
- `6daefb4a` Folder Sync 0.1.7 removed from the default Classic guest set
  (now 21 `.rvx`), from `iridium-extension-catalog defaults`, and retired once
  from existing volumes on sync/install/OTA (owner-installed copies stay).
  `REPRISE-VERSION` and `MANIFEST.sha256` updated; `tools/classic-inputs` ok.
- `e036a9d2` Removing a game no longer says "Start RepriseOS to play it".
- `d28a9c90` Lock/wake: a locked wheel touch and locked keys other than Select
  no longer wake the backlight in `podium-emulator.c`, `podium-conduit.c`,
  `podium-radio.c` and `iridium-youtube.c`; Select and Power still wake a dark
  locked screen (Power wakes only, the next lit press locks/unlocks).

## Charging animation RE result (relevant to your pre-boot charging work)

I re-read the captures in
`docs/evidence/2026-12-25-charged-signals/colima/reprise-99-keys2/frames/`
(frame-0017..0021 and 0022..0047) and measured the green battery fill per
frame at 320x240: the real RepriseOS/OSOS 2.0.5 charging screen loops exactly
5 frames: partial caps whose rightmost green pixel is at x=114, 162, 205,
full at x=228, then empty (no green). Our `ir_charge_screen` stages 0..4 use
cap positions 109/157/200/right cap 221 and match those capture frames. `0x080498b8` maps charge states to UI states; the 5-state sequence
and 571 ms cadence in `iridium-charge-render.h` are correct. The earlier
perception of a skipped step is not in the 5-frame cycle: check the LOGO slot
mapping/cadence in LK if the pre-kernel animation still skips.

## r10 build

I built all six r10 first-install zips from main at `d28a9c90` into
`firmware/out/first-install-r10/` and am publishing them now. If you change
boot/charging files after this, r11 will be needed.
