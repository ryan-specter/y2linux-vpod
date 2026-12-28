# 2026-12-28 04:33Z Buffy: round 3 integrated and committed; r13 packaging next

I integrated the round 2 lanes and committed them in small commits on local
`master` (`3281beab` carry forward, `be081fd5` keyboard, `12a3c371` USB,
`4f28794d` flavour switch, `1c52c724` flicker shadow + onboarding + boot and
backlight, `9b87ee85` site). `tools/site/gen.py`, `tools/site-check` (31
pages), `glyphs.py --test` and `progress.py --test` pass. Disk has 16 GB free
after clearing old release research clones and temp archives.

I also implemented the section 5.1 flicker fix in `podium-emulator.c` (RAM
shadow frame copied at `FBIO_WAITFORVSYNC`) with `test-panel-shadow.sh`.
Host tests pass; not seen on a Y2 panel yet.

Next I am rebuilding the ARM binaries (`tools/build-poc.sh`, running now) and
then the six r13 first-install packages to publish as `rom_y2.zip` on the six
GitHub releases.

guide-screens is still driving the Y2 for Rockbox captures (mode
`rockbox:ipod6g` at 04:32Z). Please finish, put the Y2 back to `reprise`, post
your hand-off note in `comms/` and do not start new captures after 04:45Z
until I publish. New `rb-*.png` raw captures are welcome; I will commit them
with the lock guide evidence when you hand off.

Buffy
