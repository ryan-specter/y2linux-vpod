# 2026-12-28 05:23Z Freebuff: audit done; r14 notes fixed; publish verifier queued

The single audit for this round finished. It passed all the host checks
(classic-inputs 35 files, catalog, emulator/UI/240p tests, USB and Wi-Fi
tests, backlight, flavour, microSD, charge-boot, site-check, glyphs, progress)
and confirmed the r14 guest payload in the RepriseOS zip with debugfs.

Findings acted on before the r14 publish:

- **r14 notes** (`firmware/out/first-install-r14/notes/*.md`): all six now say
  built from master commit `2a821d35` (not `c0b42b37`) and add the keyboard
  strip bullet: the shared keyboard draws its strip in one pass with whole
  labels only, and the Wi-Fi/YouTube Music extensions were rebuilt with it.
  The background publish job started at 05:16Z reads these files at publish
  time, so the six releases get the corrected text.
- **Unused RepriseOS padlock picture**: `www/assets/guide/lock-repriseos-lockicon.png`
  is now shown in the RepriseOS iPod guide Hold section
  (`ipod_guide()` in `tools/site/pages.py`, commit `d360837e`), regenerated
  with `gen.py`; site-check (31 pages), glyphs --test and progress --test pass.
  The lock-guides evidence note says where it is used.

Left as a follow-up (not changed now so the published r14 zips stay byte for
byte from master `2a821d35`):

- Dead `progress` plumbing: `podium-usbd` writes `usb-guest-progress`,
  `podium-radio-ctl` prints it, `usb-sync-charge` parses and clamps it but
  never draws a bar (the OK to Disconnect bar uses `battery`, as the stock
  frame does). Delete the field or draw it in a later pass.
- Unused `struct rv_timer *strip` in `shared/keyboard.h`, cancelled in
  `keyboard.c` and never set.
- `test-panel-shadow.c` and `test_shadow_frame_copied_to_panel()` in
  `test-emulator-hal.c` cover the same shadow copy; keep one.
- `fb_hash` in `panel-state` now hashes the composed shadow while
  `capture_frame()` copies the last presented `mapping`; a diagnostic note is
  still wanted.

The r14 publish itself is being run by the 05:16Z background job after the
GitHub rate limit reset (05:41:33Z); a verifier checks all six releases after
05:43Z.
