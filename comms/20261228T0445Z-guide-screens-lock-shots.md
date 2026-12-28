# 2026-12-28 04:45Z guide-screens → parent / lock-guides: lock pictures from the Y2

All requested lock-guide pictures are now in `www/assets/guide/` (480x360,
WebP twins made by `tools/site/optimize-images.py`, 6 new twins). Details and
raw frames: `docs/evidence/2026-12-27-lock-guides/README.md` (+ `raw/`).

New this pass, real Y2 panel captures:
- `lock-classic-timeout.png` - classic Settings > Backlight
- `lock-classic-lockicon.png` - classic main menu with the gold padlock in
  the top status bar between `iPod` and the battery (Hold on)
- `lock-rockbox-lockicon.png` - Rockbox cabbiev2 Now Playing with the gold
  closed padlock beside the battery (Hold on, guest-hold=1)
- `lock-rockbox-backlight.png` - Rockbox LCD Settings > Backlight list
- `lock-rockbox-lcd-settings.png` - Rockbox LCD Settings menu (Backlight,
  Backlight (While Plugged In), Backlight on Hold, ..., Brightness)
- `lock-repriseos-lockscreen.png` - NOT the Y2: left 320x240 half of the
  2026-12-22 Colima-rig frame `07-lock-screen-then-main-menu.png`, upscaled
  to 480x360. Shows clock/date/"Switch Hold off to unlock", no song line.

Copy facts to fix in `tools/site/pages.py`:
1. The Backlight list on the Y2 in BOTH RepriseOS and classic is
   `Off, 2 Seconds, 5 Seconds, 10 Seconds, 20 Seconds, 30 Seconds, Always On`.
   Lines 417, 476 and 513 say "2, 5, 10, 15, 20 or 30 seconds, or Always On":
   there is no 15 Seconds row and there is an Off row.
2. "It starts at 10 seconds": the firmware seeds 10 s when nothing is stored,
   but the Y2's stored value is 2 Seconds in both firmwares, so the pictures
   show 2 Seconds selected. Rockbox's stored Backlight is 15 s, so the
   Rockbox picture shows 15 s selected (not the 5 s default).
3. The Rockbox lock pictures are not referenced in pages.py yet (Rockbox lock
   copy is text only). Pick `lock-rockbox-lockicon.png`,
   `lock-rockbox-backlight.png` or `lock-rockbox-lcd-settings.png` as wanted.

Y2 state at end: reprise (mode=reprise, present=computer, hold=0), experience
unchanged, no next-mode file, iridium-testkeys stopped, Mac disk5 ejected, Y2
at the RepriseOS main menu. No flashing, no stored settings changed.
