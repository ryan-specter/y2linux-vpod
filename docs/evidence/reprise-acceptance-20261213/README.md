# Conduit-path acceptance: fps and a lit 30 s Clock, 2026-12-13

## Build under test

| piece | hash |
| --- | --- |
| `/usr/bin/podium-conduit` | `3409d5472f04694b7fd95da7d3c5829a` |
| `/etc/init.d/S90conduit` | `86ecbbce875b6dfe3e8bf4420f6cf2a9` |
| `/data/podium/guest/runner-y2` | `a44ed050175104327c93c8c71196b9d6` |
| `/usr/bin/podium-emulator` | `d55e2f66883fea5b817e33b0c48fe06d` |

Normal conduit boot at 14:43Z (warm reboot, no manual kill): the boot landed
on the RepriseOS main menu (`boot-main-menu.png`) with no preparation panel,
`iridium-repair check --quiet` exit 0, and only `/etc/init.d/S90conduit` (no
`.prev-*` scripts). `hold=0`, runner `a44ed050…`, no crash.

## Menu animation measurement

The animation is the Classic **Cover Flow** carousel (Music > Cover Flow),
rotated with one wheel detent every 0.33 s. The runner prints a status pair
every ~2 s: `st … gt=<ms>` followed by `time: … presents <n>`. `gt` is the
guest clock in milliseconds, `presents` is the cumulative frame count from
`s5l8702.c`. Frames were captured before and after the runs.

Run A (`anim-coverflow-start.png` -> `anim-coverflow-mid.png`):

| sample | gt (ms) | presents |
| --- | --- | --- |
| t0 | 406219 | 824 |
| t2 | 408220 | 848 |
| t4 | 410227 | 897 |
| t6 | 412232 | 946 |

- t0->t2: 24 frames / 2.001 s = 12.0 fps (the guest was asleep 754 ms of the
  window; the first wheel steps only woke it)
- t2->t4: 49 frames / 2.007 s = **24.4 fps** (asleep 52 ms)
- t4->t6: 49 frames / 2.005 s = **24.4 fps** (asleep 56 ms)
- whole 6 s: 122 frames / 6.013 s = 20.3 fps including the wake

Run B (repeat, `anim-coverflow-end.png`):

| sample | gt (ms) | presents |
| --- | --- | --- |
| t0 | 428252 | 1258 |
| t2 | 430253 | 1278 |
| t4 | 432253 | 1326 |
| t6 | 434253 | 1326 |

- t0->t2: 20 frames / 2.001 s = 10.0 fps (asleep 761 ms)
- t2->t4: 48 frames / 2.000 s = **24.0 fps** (asleep 137 ms)
- t4->t6: 0 frames; the guest slept 1054 ms after the last steps and the
  reported pair predates the tail of the key burst

The active rate is 24.0-24.4 fps in both runs (two stable intervals), and the
first run averages 20.3 fps over the full 6 s including the wake. The runner's
33 ms compose cap is the ceiling; the guest itself presents ~24 fps while the
carousel animates. `measure-coverflow.sh` reproduces the cadence and sampling.
The start frame is clean. In the mid and end frames the side covers show a
multicolor grid pattern (placeholder art and its reflection at a steep angle);
the center cover and the UI are correct. The counters above stay linear across
it, so this is a side-cover texture artifact, not a dropped or stuttered
frame; it is not diagnosed here.

## World Clock with the display on

The guest's own **Settings > Backlight** was set to **Always On** through the
guest UI (Backlight menu, `Backlight` pane shows "Always On"). Extras > Clocks
was then opened and held for 30 s with no input. The panel backlight sysfs
(`/sys/class/backlight/y2-backlight/brightness`) read **3** at 0, 10, 20 and
30 s, and the runner status showed `bl=3` throughout. `clockon-0.png` and
`clockon-30.png` both show the full World Clock (California, clock, world map)
with no white pane anywhere. `extras-clock-preview.png` and `extras-menu.png`
show the map on the Extras row and in the Extras menu.

`backlight-always-on.png` shows the guest's Backlight pane during the capture
(the pane reads "Always On"); `backlight-restored-10s.png` shows the setting
afterwards, restored to the 10 Seconds it had before. The earlier `clock-lit-*`
frames in `superseded/` used 5 s key spacing with the 10 s timer and the panel
went dark between keys; they are not evidence.

## Method notes

- The first post-boot input attempts were swallowed. The pattern is
  consistent with the panel going dark between keys (the guest's Backlight
  was 10 s and the front end lights the panel for ~2 s on a press, so keys
  more than ~2 s apart only woke the guest). A 1 s cadence moved the UI
  reliably; the exact wake path is a hypothesis, not a measurement.
- The front end's held-Menu exit leaves the guest input wedged until a normal
  reboot. The warm reboot above cleared it; no code change was needed.
- No debug keep-awake flag, no power-key hack. The only setting changed is the
  guest's own Backlight.
- Not verified: camera proof (the camera is aimed away). The ~24 fps is the
  guest's presentation rate, not the 30 fps ceiling; the two active intervals
  are the stable number.
