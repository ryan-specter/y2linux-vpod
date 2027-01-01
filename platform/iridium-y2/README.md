# vPod as the Iridium Linux Y2 hardware target

Iridium Linux is one host for vPod, not the definition of vPod. On the
Innioasis Y2, Iridium supplies hardware and system services; vPod supplies the
Classic machine. Other targets (Alpine armv7, Y2Reborn app SDK, Android, iOS,
macOS, Linux, Windows) use the same shared runner and never depend on Iridium.

## Hardware host adapter (Iridium side)

- **Display:** passes the guest's 320x240 `IPF1` frames to the Y2 panel; never
  redraws the Classic UI. While the guest plays audio, its own idle state
  (backlight off, then its idle status/time screen) stays readable on the
  backlit panel at the guest's own idle dim instead of going black; hold and
  pause/stop keep the existing dark-panel behaviour.
- **Physical click wheel and buttons:** map the Y2 wheel and keys onto the
  shared key bytes (`q`/`e`, `\n`/`0`, `M`/`m`, `B`/`b`, `F`/`f`, `P`/`p`).
  The existing Iridium evdev mapping is the reference.
- **Audio and power:** route I2S audio to the Y2 output and forward battery,
  charging, backlight and hold state through the runner's event interface.
- **Storage:** provide the Classic body and disk image as owner data under the
  Iridium data partition; never write user data into `/usr`.
- **USB role:** raw-gadget bridge on Linux when the Y2 USB controller is
  available. Other hosts use `usb_bridge_stub.c` or their own capability.
  Y1/Y2 disk and USB passthrough stay as they are; do not replace them with
  track ingestion.
- **FM radio:** an optional capability owned by this adapter. The Y2 radio
  hardware and Iridium radio service are bound only when present. With no FM
  hardware (or in a host without the capability), FM features stay inactive:
  no Radio menu injection, no scan, no radio socket.

The capability list is `host-capabilities.json`.

## Reborn interface (Iridium-hosted)

Iridium carries the stock Reborn player as an optional interface that users
install from the Iridium menu. The implementation lives in the Iridium layer
(`firmware/poc/podium-reborn.c`, `podium-radio.c`, `podium-radio-ctl` and the
flavour/overlay scripts), not in the vPod runner.

- **Install and switch from the menu:** the Iridium menu has a `Reborn GUI`
  row. Enabling it asks for on-screen acknowledgement first: Reborn GUI uses
  MTP/USB differently from iPod mode, library media stays available on the
  player, and the Quick Menu gesture is Menu + Select or Power for 3 seconds.
  `podium-radio-ctl reborn-gui on|off` stores the setting in
  `/data/iridium/reborn-gui-mode`; `podium-reborn` starts Reborn from its
  image start script (`/etc/init.d/reborn.disabled`) when installed and only
  watches keys when it is absent.
- **Exclusive interface:** while Reborn runs in this mode it takes the screen
  and owns its normal Home/Back behaviour. Iridium stops the vPod background
  layer before handing over the CPU and gives the vPod USB disk supervisor
  back after Reborn ends. MTP and other platform services are left to Iridium.
- **Quick Menu gesture:** hold Menu + Select continuously for 3 seconds, or
  hold Power continuously for 3 seconds, to open Iridium's Quick Menu over
  Reborn without stopping it. Shorter Power presses and holds pass through so
  Reborn's own power menu behaves normally. With exclusive mode off, a Menu
  hold returns to the Iridium selector as before.
- **Shared library media:** Reborn gets the same library media, including on
  single-firmware flavour builds; flavour switching keeps vPod Drive and music.
  Files added in Reborn appear in the vPod library and vice versa.
- **Branding:** Iridium keeps its own logos, battery charging screens and
  preboot screens when Reborn or Y2Linux updates are folded in.

## Upstream sync (Y2Reborn / Y2Linux)

Updates from Y2Linux and Reborn are integrated selectively, not by replacing
Iridium's host layer:

- Take host/kernel/package improvements and Reborn app changes that do not
  change Iridium's branding, default interface or Y1/Y2 USB/disk passthrough.
- Keep Iridium's desktop/quick-menu layer, logos, battery/preboot assets and
  the vPod bridge (`podium-*`) on top of the upstream baseline.
- Track the upstream baseline in release notes; check Reborn compatibility on
  every bump (media library, power menu, MTP/USB ownership).
- Send fixes that help upstream back as pull requests only after a human
  approves them; never force-push or rewrite upstream branches.

## Branch and repo split

vPod stays in the existing repository and branches (`main`, `platform/*`,
`y1`). Iridium Linux packaging is being separated from vPod per
`REPO-SPLIT.md` in this directory, which also lists the branch ownership and
upstream PR rules. The `y1` branch is owned by its port author and is never
rewritten; Y1-related findings go to the `y1` maintainer through the normal
handoff channel.

## Engine

On the Y2 armv7 host the existing ARM32 native/JIT path is the intended engine
when kernel settings allow executable guest mappings. Record the engine and
boot/frame measurement on the player before claiming this target verified.

## Install and restart notices

The front end tells the owner what happens to the guest around installs: after
a game install finishes (`iridium-install --apply`, including the staged items
a Quick Menu restart applies), the panel shows `Game installed. The iPod
restarts.` / `Installs applied. The iPod restarts.` for about two seconds
before the restart splash; an apply failure shows its error page instead of
only logging it. Quick Menu Extras already says at install time that an item
"installs after a restart". Checked by the notice render in
`test-emulator-ui` and the Extras staging tests.

## Verified

- Host contract and Reborn GUI host logic are checked by
  `sh firmware/poc/tests/test-reborn-gui.sh` (exclusive Quick Menu hold logic,
  3 s constant and flag, menu setting verb, acknowledgement copy) and the
  Iridium present/control tests in `firmware/poc/tests/test-present.sh`.
- This branch carries the contract only; no new Iridium image build or live Y2
  run was made in this session. Risk items: Reborn was not installed live on
  the Y2 here, and MTP behaviour in Reborn GUI mode has not been observed on
  hardware in this session.
