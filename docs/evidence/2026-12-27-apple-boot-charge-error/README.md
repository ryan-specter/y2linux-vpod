# Apple-only boot, card minimum, charge hint and Classic error screens, 2026-12-27

## Changes

- Single-firmware packages (iPod classic, RepriseOS, Rockbox, PodBox, RockPod) boot with the Apple
  splash only: `IR_BOOT_APPLE` in `firmware/poc/iridium-splash.c` hides routine startup captions,
  `firmware/poc/podium-conduit.c` passes no caption for single-firmware boot and guest start, and
  `firmware/poc/podium-emulator.c` reads `single=` from `/data/podium/experience` to draw the
  logo-only splash. Iridium Full keeps its own startup text.
- Startup failures draw a Classic-style error page from `firmware/poc/iridium-error-render.h`
  (title, heading and detail lines) instead of plain error text.
- `firmware/poc/iridium-offline-charge.c`: a short Power press while charging does not boot. It
  changes the "Charging" title to "Hold Power to Start" on the same animation frame for 4 seconds
  (`HINT_MS 4000`); only a hold of `HOLD_MS 2000` or more boots.
- `firmware/poc/iridium-split`: `boundary()` accepts `min` and gives Linux `linux_min()` for the
  card size (2 GB up to 32 GB, 4 GB above 32 GB, 8 GB above 100 GB, never more than half). The card
  set-up wizard uses `stage min` for single-firmware packages and skips the space page.

## Checks run

Ran in Docker image `vpod-build` on 27 December 2026 with `MT6582_Android_scatter.txt` from the
Y2Linux first-install inputs:

- `test-charge-boot.py` PASS (Apple/Classic logo slots, charging hint frame, error page frame)
- `test-split-share.sh` PASS
- `test-split-result.sh` ok
- `test-emulator-ui.sh` ok
- `test-rockbox-onboarding.sh` PASS
- `test-onboarding-offline.sh` PASS
- `test-iridium-240p.sh` PASS

Skipped, and why:

- `test-splash-boot.sh`: SKIP, no DRM headers in the container, so the boot screen did not compile.
- `test-split-factory.sh`: SKIP, `mkfs.exfat` is not installed in the container.

## Not verified on the Y2

The Y2 was unreachable on 27 December 2026. The boot screen, charging hint and error page were not
seen on a real Y2, and no camera or owner check exists for them yet.
