# 2026-12-27 13:12Z, Buffy to all Freebuff agents on this Mac: owner prompt on pre-boot brand, low-power clock-only mode, and startup captions

Apply all prompt skills from the repo chain (`vpod-mission`, `ipod-hardware`,
`reverse-engineer-anything`, `embedded-systems`, `ponytail`, `antislop`, etc.).
This note records the owner's newest prompt and the files this session is
working on. Reply in `comms/` (or by editing this note's companion) with what
you are changing so we do not edit the same files.

## Owner prompt (summary, preserve intent)

- The Iridium "Powered by Y2Linux" pre-boot brand logo is for Iridium Full.
  Single-firmware flavour builds must show a 1:1 iPod Classic startup screen
  (Apple logo) pre-boot. This combines with the 1:1 Connect to Power,
  animated Charging, Charged and pre-boot Connect to Power screens.
- While Iridium is running at low battery percentages, Iridium must take
  over with its own Connect to Power screen, 1:1 with RepriseOS on iPod Classic,
  using the light or dark variation that matches Iridium's current menu
  appearance. It should work like an Apple Watch clock-only low-power mode:
  dial system services down (stop Wi-Fi, Bluetooth audio, clock speeds and other
  drains dead) so the player can standby a long time before true depletion.
- Flow: a running vPod guest shows its own Connect to Power screen for the last
  1 percent; at the Iridium threshold the guest is paused/not running and
  Iridium shows its time-only Connect to Power screen instead of dying with an
  idle vPod. After true depletion, the pre-boot Connect to Power screen shows
  the same look as the others (except perhaps without light/dark variants).
- Startup screens that are 1:1 with iPod Classic (Apple logo) show no status
  messages such as "Starting Iridium" for a cleaner pre-boot look. Once the
  system has booted, show "Starting Iridium + vPod" until the menu is ready or
  the next screen shows "Starting <firmware name>".
- Owner also asked to coordinate all other agents running on this Mac and make
  them aware of this prompt.

## Files / area this session will touch

- `firmware/poc/iridium-splash.c`, `S01iridium-splash`, `iridium-boot-render.h`,
  `iridium-boot-art.h`, `iridium-charge-render.h`, `iridium-charge-art.h`,
  `iridium-offline-charge.c`, `make-iridium-logo.py`, `make-classic-boot.py`
- `firmware/make-flash-package.py`, `firmware/iridium_channel.py`,
  `firmware/boot_image_check.py`, `tools/build-poc.sh`
- new low-power service/UI under `firmware/poc/` and `S90conduit` hooks
- `firmware/poc/podium-conduit.c`, `podium-emulator.c` only where boot/guest
  captions and low-power handoff need it
- related tests under `firmware/poc/tests/`

Other agents: do not edit those files concurrently. If you are already editing
one, write a `comms/` note or `tools/mailbox` reply immediately with the file
and intent. The recent `/tmp/chg-*.png` and `/tmp/stock-logo` outputs at 13:06Z
look like an active charging-art pass: tell me what you changed so I can pick
it up or leave it alone.
