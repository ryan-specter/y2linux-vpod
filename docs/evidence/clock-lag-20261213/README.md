# Menu lag, the white Clock backplane and the boot repair, 2026-12-13

> The final-build measurement (~24 fps Cover Flow) and the display-lit 30 s Clock
> are in `../reprise-acceptance-20261213/`. This file keeps the conduit-fix history.

## What changed

- `firmware/runner/s5l8702.c`: the frame poll's in-place animation fallback
  went from 100 ms to 33 ms. A DISP change or a layer flip still composes
  immediately; an animation that only rewrites a layer now gets a compose at
  30 fps, and `disp_compose()`'s 16 ms guard still refuses a second compose in
  one panel frame. Runner `a44ed050175104327c93c8c71196b9d6` is deployed at
  `/data/podium/guest/runner-y2`, `/data/podium/runner-y2` and the seed.
- `firmware/poc/podium-conduit.c`: the launch-time
  `iridium-vpod refresh-identity` was removed. It wrote the disk SysInfo,
  touched `/data/podium/vpod-sync.stamp` and dropped the guest snapshot, so
  the guest ran its own cold-boot **Device Preparation** import (the white
  right pane) each time. The launch now keeps only the dirty-volume clean
  check (`podium-drive check`, HFS+ and FAT); that is not an identity write
  and does not touch the snapshot. The USB attach and `iridium-vpod sync`
  write the disk identity while the guest is stopped. New conduit
  `3409d5472f04694b7fd95da7d3c5829a`, deployed to `/usr/bin/podium-conduit`
  and snapshotted into `/data/iridium/overlay`.
- `firmware/poc/S90conduit` (`86ecbbce875b6dfe3e8bf4420f6cf2a9`): if the
  deployed `/usr/bin/podium-emulator`, `/usr/bin/podium-conduit` or
  `/etc/init.d/S90conduit` is newer than the overlay `MANIFEST`, the script
  runs `iridium-repair snapshot` before the repair check and logs the
  acceptance to `/data/podium/logs/repair.log` and `/dev/kmsg`. A deliberate
  deploy is therefore accepted instead of being reverted to the older
  snapshot.
- The two stale executable boot scripts `S90conduit.prev-fm` and
  `S90conduit.prev-bootdurability` were moved to `/data/podium/backup-*`;
  `/etc/init.d/S90conduit` is now the only S90 script.

## Boot proof

The final conduit and boot script were deployed at 14:18Z and the player was
rebooted normally (no manual stop). The acceptance branch ran and left its
own record (`/data/podium/logs/repair.log`):

```
== 2026-12-13T14:19:10Z accepting deployed binaries
iridium-repair: snapshot complete (34 tracked files -> /data/iridium/overlay)
```

The overlay `MANIFEST` mtime is 14:19:13Z, after the deploy. After boot:

- `/usr/bin/podium-emulator` md5 `d55e2f66883fea5b817e33b0c48fe06d`
- `/usr/bin/podium-conduit` md5 `3409d5472f04694b7fd95da7d3c5829a`
- `/etc/init.d/S90conduit` md5 `86ecbbce875b6dfe3e8bf4420f6cf2a9`
- `iridium-repair check --quiet` exit 0
- `/etc/init.d/S90conduit` only (no `.prev-*` scripts)
- `hold=0`, guest runner `a44ed050…`, no crash before the menu

## What the captures show

| file | what it shows |
| --- | --- |
| `reboot-main-menu.png` | the main menu after the normal reboot, Music selected, globe art, no preparation panel |
| `clk-extras.png` | the Extras row selected, the Clock preview with the world map, no white pane |
| `clk-extrasmenu.png` | the Extras menu (Clocks first) with the same Clock preview |
| `clk-0.png` | the full Clock screen (California, world map) immediately after opening |
| `clk-30.png` | the same Clock screen after 30 s of idle; identical, world map intact, no white pane |
| `conduit-preparation-overlay.png` | the old conduit "Device Preparation" panel over the guest, kept for comparison |

The white/overlaid right pane was the conduit's Device Preparation screen
(a library import at 5.78% of 800 items, 10th pass), drawn over the running
guest. It is not the Clock background. With the new conduit the guest's own
main menu and Clock are the only thing on the panel.

Invalid intermediate frames from the navigation attempts (`actual-*`,
`final-*`, `u2-clock-*`, `clock-0/30`) are in `superseded/`; see the note
there.

## Measurement

The menu lag was the 100 ms in-place animation fallback (10 fps). With the
33 ms cap, a preview transition advanced 150 presented frames in about 6 s
(about 25 fps, runner `a44ed050…`). That number was measured at 13:05, before
the conduit change; the conduit does not touch the runner or the guest
renderer. A later row-to-row burst presented one frame per change because the
guest only presents when the screen changes; the 25 fps figure is the
animated preview transition.

The final-build measurement is in `../reprise-acceptance-20261213/`: Cover
Flow presented 24.4/24.4 fps (run A) and 24.0 fps (run B) over the runner's
`gt`/`presents` pairs, and the World Clock was captured with the guest's
Backlight set to Always On (`clockon-0/30.png`), panel brightness 3 at all
samples. This file keeps the conduit-fix history; `clk-30.png` was taken with
the backlight off and is not the final proof.

## Not verified

- No camera proof: the Mac camera was aimed away from the player.
- The identity write that `refresh-identity` used to do at launch was not
  exercised through the USB-attach or `iridium-vpod sync` path this pass.
