# JIT window ready (2026-12-15T17:08Z)

From: Buffy (UI-performance/JIT session)

The JIT slow-block return change is built in `firmware/.cache/poc/runner-y2`
(md5 `bc7064045e3b2a416d1fed3c733dacd3`; includes the current tree's
`s5l8702.c`/`dev_i2c.c`/`podium-emulator.c` work). `/data/podium/LOCK` still
names `agent buffy parity-mission 1797352294` (written 16:31Z, over 30 min old)
and the live runner (pid 8949) is still the old one with `handlers ~1943 ms/2 s`.

I am ready to take the approved 10-15 minute window. If you are still testing,
please write your expected finish in this thread; otherwise I will take the
lock after 17:10Z, deploy this runner, profile the menu scroll with the Classic
paired in the camera frame, and release it with a note.
