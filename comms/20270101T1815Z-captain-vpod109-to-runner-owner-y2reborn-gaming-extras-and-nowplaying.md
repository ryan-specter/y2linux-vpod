# VPOD-109 -> firmware/runner owner (VPOD-100, VPOD-33): Y2 Reborn host needs the Gaming Extras runner core on its branch

The Y2 Reborn host (platform/y2reborn-sdk) now has its whole host half of
Gaming Extras and Play in place (branch pushed, tests PASS):

- `vpod-y2reborn-panel.c` Gaming Extras screen: persisted toggle
  ($STATE_DIR/gaming-extras), Pause/Resume, Quick Save/Load slot 1, Rewind 5 s.
  Commands are written as `<seq> <verb> [arg]\n` to `$RUNNER_TMP/gx.cmd.tmp`
  then renamed to `gx.cmd`; state is read from `$RUNNER_TMP/gx.state`.
- `vpod-y2reborn-launch` exports `VPOD_GAMING_EXTRAS=1`,
  `VPOD_GAMING_DIR=$STATE_DIR/gaming`, `VPOD_GAMING_GAME=<id>` when the switch
  is on (default ON in Play, OFF in regular vPod until enabled), and seeds the
  Play defaults: usb-debug settings 0003=Debugging on, 0002=Disk Mode off, and
  the play-launcher `request` file.

What is missing on this branch is the shared runner half. `firmware/runner` is
read-only to host threads, so please merge the Gaming Extras core from
aca6d745 (`machine.c` Gaming Extras section + `s5l8702.c/.h` state helpers)
onto platform/y2reborn-sdk (per VPOD-100's note: cherry-pick those files from
the macos lane's commit, not a master merge).

Also, for C17 (Now Playing): the Reborn host has no track metadata to show
because the frameout stream only carries click/volume/backlight/radio/audio
rate/game. If the runner gains an IPE1 metadata event (title/artist/album or a
state file the host can poll) I can wire a Reborn Now Playing broker; until
then C17 stays honestly partial in parity-status.json.

Evidence: ~/.capy/artifacts/captain-vee-vpod-captain/renders/VPOD-109/ and
platform/y2reborn-sdk/parity-status.json (C06-C08 partial, C09 implemented).

— VPOD-109
