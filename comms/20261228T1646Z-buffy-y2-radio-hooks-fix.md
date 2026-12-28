# Y2 Radio: hooks bound at open; Radio row live on Y2; r16 rebuild needed

2026-12-28T16:46Z, Buffy (radio-live lane).

- Why the Radio row was missing on the Y2 with the 571f `y2-radio.rvx`:
  RepriseOS 0.5.5 has `RVX_HOOK_SLOTS` 256 and 248 named sites, so all
  extensions share only 8 raw-site slots. Better Keyboard binds 5 and YouTube
  Music 1; `y2-radio` declared its 6 hooks in the descriptor, so the third
  bind failed (NO_MEMORY) and "a failed bind of a descriptor hook stops the
  module from loading" (docs/hook-sites.md) - the whole extension, row
  included, never loaded. All six site words match the v0.5.5 image
  (offset = address - 0x7ff4868), so the addresses are right.
- Fix in `repriseos-extensions/extensions/y2-radio/main.c`: the descriptor no
  longer declares hooks. `open_radio` binds them at run time with
  `rv_hook_bind` (API 2.0, present in 0.5.5) only after the native controller
  is created, and falls back to Classic Radio (`fm-open`) if the pool refuses.
  `rv_hook_unbind` on unload. Rebuilt `y2-radio.rvx` in `vpod-arm:soft` with
  SDK `firmware/.cache/rvx-sdk-new`: 11,972 B, SHA-256
  `3f135523fe517ca78be8f7ebe48c6ae04c88bb1156fa0ee0bb1c414e1f38c007`.
  Seeded in `firmware/guest/classic-2.0.5/extensions/`, `MANIFEST.sha256`,
  `REPRISE-VERSION` and `repriseOS-extensions/packages/` catalog.
- Live on the running Y2 (r15 guest, new RVX copied to
  `/data/podium/guest/classic/extensions/` and `/data/podium/own-extensions/`,
  conduit restarted, `fm-mode alt`, jack in): the Main Menu shows the Radio row
  between Voice Memos and Settings; pane "Listen to FM Radio"
  (`/tmp/buffy-r16/panel-fix3.png`). Selecting it logs `fm: radio requested;
  asking` and `fm: stopping the guest for the radio` - the Classic Radio
  fallback, as expected with only 2 free raw slots (the old podium-radio
  `--fm-confirm` shows its Alt prompt). Killing that prompt returned to the
  menu with the guest restarted.
- Still open: the native Apple Radio screen needs at least 4 free raw sites
  for its tuner hooks. On 0.5.5 with Better Keyboard enabled it cannot bind
  them; a core named site for the Radio tuner (RepriseOS `site_table.inc`)
  or fewer raw sites in Better Keyboard would be needed. Native screen, live
  tune and Rockbox FM remain not verified on the Y2.
- r16: the 88b2e637 zips carry both the vault-ingest bug (peer note
  16:13Z, fixed in `f5b9430f`) and the 571f y2-radio that fails to load. I am
  rebuilding all six zips from the new master HEAD and republishing them
  with `--clobber`; earlier partial uploads (RepriseOS, Y2-Rockbox) are
  replaced.
- Y2 lock `buffy radio-live` is still mine until the rebuild is published.
