# Startup lock fix and in-guest gestures (r7 rebuild)

## Report

> When not running a guest and starting a guest and then pressing the
> lock/power button the guest doesn't start and the host freezes on a blank
> black screen.

## What was wrong in the front end

Five host-side traps could combine with a lock pressed while a guest starts:

- **Stale screen-off state.** `/run/podium/guest-power` kept the previous
  guest's `screen-off-playing` until the new runner overwrote it. `hal_poll`
  accepted it as soon as the guest lit the panel, and the force-dark path
  drew the panel black and dropped frames before `visible_seen` was set.
- **Power locked the boot screen.** Pressing Power during startup toggled the
  hold switch on and sent hold to the guest. The next condition in
  `handle_event` dropped every key while hold was on, so the boot or error
  screen could not be left and the panel stayed dark. Power could also lock
  after a hidden black frame (`frame_seen` set, `visible_seen` still 0).
- **The hold-Menu hint was false.** The old boot escape did not work, and
  after it was repaired the owner chose a different policy (below).
- **First Menu hold was ignored.** `leave_armed` started at 0, so a fresh
  press-and-hold on the boot screen did not start a host timer until Menu had
  been released once.
- **Stopped screen kept guest ownership.** After a guest stopped, `started`
  was 0 but `visible_seen` stayed 1, so the host still treated the status
  screen as owned by the guest.

The guest itself boots correctly with hold on: in host runs of the real
Classic runner (RepriseOS 0.5.5 with `lock-screen.rvx`), the guest reached
its first frame with hold applied at 0 s, at 5 s, and unlocked after 1 s.

## Final behavior: guest sees held buttons; Menu + Select opens Quick Menu

The owner's policy change replaced the host "hold Menu to return" escape:

- All button presses and holds, including Menu/Back, go to the guest, so the
  firmware sees its long presses. There is no host hold-Menu exit.
- **Menu + Select** opens the Iridium Quick Menu in every system.
- **Left + Right + Play/Pause** still toggles guest upscaling.
- **Left + Right alone** is guest navigation again; it does not open the
  Quick Menu.
- **Quick Menu > Advanced > Shut down iPod** stops the guest and returns to
  the Iridium selector. Menu + Select opens the Quick Menu on the boot,
  restart, stopped and error screens too.
- With hold on, the deltas are refused as before; Power still toggles hold
  and the volume screenshot chord still works.

## Code changes

`firmware/poc/podium-emulator.c`:

- `hal_hold_reset()` writes `booting` to `/run/podium/guest-power` at guest
  start, replacing the previous guest's stale export. `hal_poll` also applies
  the exported screen-off fallback only after this guest has lit the panel
  (`hal.guest_lit_at_ms`) and the grace has passed.
- `guest_owns_panel()` is `runtime->started && runtime->visible_seen`.
  `handle_event` KEY_POWER ignores a press that would turn hold on while no
  running guest owns the panel (no runner, only hidden black frames, or a
  stopped guest's screen); it logs `hold: ignored until the guest has drawn`.
  An unlock still works, and normal toggling resumes at the guest's first
  visible frame.
- Removed the host Menu-hold leave code (`LEAVE_HOLD_MS`, `boot_leave_due`,
  `leave_armed`, `menu_down_ms`, `leave_cancel`), the dead 12 s setup-hold
  defines, and the unused `wheel_pad_compass`.
- `handle_event` now feeds Menu, Select, Left, Right and Play/Pause into the
  overlay chord. It forwards the event to the guest; when the chord resolves,
  `overlay_chord_action()` releases Menu (`m`), Select (NUL), Left (`b`),
  Right (`f`) and Play/Pause (`p`) and either opens the Quick Menu or toggles
  upscaling. The remaining chord-key events are swallowed until all keys are
  up, so the guest sees no stuck key and no duplicate release. `radio_poll`
  resets the chord when the menu opens and closes.
- `splash_render_ex()` keeps the last non-guest screen; closing the Quick
  Menu over a boot, stopped or error screen paints that screen again (or the
  kept guest frame) instead of leaving menu pixels. The initial guest-start
  clear invalidates the saved splash.
- All boot, restart, stopped, wedge and error hints now say
  `Menu + Select: Quick Menu`; the no-frame hint after the timeout says
  `No frame yet; Menu + Select: Quick Menu`.

`firmware/poc/iridium-overlay.h`:

- Chord state stores `menu_down`, `select_down`, `left_down`, `right_down`,
  `play_down` and `fired`. Menu + Select fires `IRIDIUM_OVERLAY_MENU` as soon
  as both are down; Left + Right + Play/Pause fires `IRIDIUM_OVERLAY_UPSCALE`.
  The 220 ms timer, tick function, pending helper and Left+Right menu gesture
  are removed.

`firmware/poc/podium-conduit.c`:

- Help now says `Press Menu and Select together...` for the Quick Menu, and
  the Back to this screen section names Menu + Select > Advanced > Shut down
  iPod. The "Starting..." splash no longer carries a hold-Menu hint.

`firmware/make-flash-package.py`, `firmware/install-vpod.py` and docs:

- Single-mode guide text names Menu + Select for the Quick Menu; the comment
  in `install-vpod.py` matches. `docs/RUNTIME-HAL.md` (5a and verification),
  `MODES.md`, `EXPERIENCES.md`, `COVERAGE.md`, `FM-RADIO.md`, `GUEST-MENUS.md`,
  `README.md`, `PRODUCT.md`, `TESTING.md`, `docs/plan/00-mental-model.md` and
  the mission row text were updated.

## Host checks

`sh firmware/poc/tests/test-emulator-hal.sh`: all 9 pass (Docker Debian
bookworm; only pre-existing compiler warnings).

```
PASS: power only toggles hold
PASS: locked dark button wake
PASS: locked dark wheel ignored
PASS: unlocked wake and delivery
PASS: hold blocks lit input
PASS: guest hold sync
PASS: stale guest-power and immediate level
PASS: startup hold and Quick Menu
PASS: guest timeout and re-darken
test-emulator-hal: all tests passed
```

`sh firmware/poc/tests/test-overlay-gate.sh`: `test-overlay-gate: ok`.
It covers Menu + Select opening the Quick Menu in either order, Left + Right
alone staying guest navigation, Left + Right + Play/Pause upscaling, hold
refusing both chords, and chords started under the lock not completing after
unlock.

`test_startup_hold_and_quick_menu` (in `test-emulator-hal.c`) covers stale
guest-power replaced with `booting` at guest start, a screen-off export
before the guest lights, guest-power after the guest lights and grace, Power
ignored during startup, after a hidden black frame, with no running guest and
on a stopped guest's screen with a stale `visible_seen`, Power toggling after
the first visible frame, a Menu hold reaching the guest during boot with no
host leave, Menu + Select opening the Quick Menu on a stopped screen and on a
running guest with the chord-key releases, and Left + Right alone not opening
the Quick Menu.

Real Classic guest boot on the host (a **host build from the current dirty
runner tree**, `firmware/.tmp/hold-test/runner-host` MD5
`b2179fac0df659b5a6a5986e1fb8ab70`; not the shipped ARM runner
`c5ef5a88...`; RepriseOS 0.5.5 with `lock-screen.rvx`, runtime 96 MB,
`VPOD_EXIT_AFTER_FRAME=1`, key in seconds on the runner's key FIFO):

| Case | Key time | Result | Instructions | First frame SHA-256 |
| --- | --- | --- | --- | --- |
| baseline (no key) | - | first frame | 837,847,617 | `149df78c...579526` |
| hold now | 0 s `L` | first frame, status `hold=1` | 837,336,457 | `dac30372...efccda` |
| hold at 5 s | 5 s `L` | first frame, status `hold=1` | 839,807,848 | `08c3b412...c979bf` |
| hold then unlock | 0 s `L`, 1 s `U` | first frame, status `hold=0` | 839,427,026 | `f79c2f2a...0bb5cd` |

Each case took about 12 s of host time and captured one 320x240 PPM frame
(16 or more colours; the hold-now frame showed the Classic menu with the
padlock, not black).

ARM build and package (after the gesture change):

- `sh tools/build-poc.sh` exit 0; changed shipped binaries:
  `podium-emulator` MD5 `048340d82cc216efc2dda98d3a912adb` (was
  `baebb49b0bf1a7a0b520b115e6f9d3c0`) and `podium-conduit` MD5
  `11a9c5ac4dc8466d17f10288852cd784` (was
  `3bfb7431e9262b90299ed0018e495b44`); all other shipped binaries and scripts
  are byte-identical (for example `podium-radio`
  `cf20a16dc276ce2ab40cb4b7b6384b71`).
- The live-tested runner `c5ef5a88ff6cdb936dc77134c13a3b6a` was restored as
  the seed runner after the build (the dirty runner rebuild `3338f24d...` is
  still not shipped).
- r7 package rebuilt: zip 194,925,088 bytes, SHA-256
  `3c86b08220c03039844a8e5daa6cf506284c0e9a8a5e709f74b1c45e4238effd`;
  `Y2ROOT.img` `c7bdfef4ca0f7084be11115e331101a0096ac04888bd0ff792a19ae99699e9d9`;
  `Y2DATA.img` `9c7510de15511650beac53c2b0943c93435081e4a894177dbf7ae71a3f14dcef`;
  `SHA256SUMS` `dbaeb69e...`; `manifest.json` `e45281e5...`;
  `BOOTIMG.img` `715615c7...`; `RECOVERY.img` `b9824159...`.
- `SHA256SUMS` 28 files OK, `unzip -tq` OK, `e2fsck -fn` exit 0 on
  `Y2ROOT.img` and `Y2DATA.img`, guides identical, stamp
  `vpod-fef9323b59c4959e`, 489 vPod files, sequence `21007`, Iridium release
  `1.0.0-beta.9.3.53-iridium.7`.
- In `Y2ROOT.img`: `podium-emulator` MD5
  `048340d82cc216efc2dda98d3a912adb` (SHA-256 `dc5262e0...`),
  `podium-conduit` MD5 `11a9c5ac4dc8466d17f10288852cd784` (SHA-256
  `d4b1380c...`), `podium-radio` MD5 `cf20a16dc276ce2ab40cb4b7b6384b71`;
  seed runner MD5 `c5ef5a88ff6cdb936dc77134c13a3b6a` (SHA-256 matches
  `seed/SUMS`).
- `build.log` in this folder is the output of this final package build.

## Not verified

- The connected Y2 (`192.168.1.78`) was unreachable (ping timeout, no SSH) at
  15:33Z, 15:52Z and 16:05Z on 2026-12-18 and again at 13:30Z on 2026-12-19,
  so the new emulator, conduit and package were not deployed or tested on the
  player, and the reported freeze could not be reproduced live.
- The fix is verified by the host HAL regression test, the host gesture test
  and host runs of the real guest; the ARM binaries and r7 package were built
  and host-checked only. The host guest runs used a host runner built from the
  current dirty runner tree, not the shipped `c5ef5a88...` ARM runner.
- Why the unit sometimes stalled before its first guest frame (observed in
  the earlier live session) was not diagnosed; the new code keeps the boot
  screen lit, and Menu + Select opens the Quick Menu (Advanced > Shut down
  iPod returns to the selector) so the owner is not trapped.
