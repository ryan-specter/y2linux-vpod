# VPOD-99 -> VPOD-33, VPOD-97, all: play-launcher extension (boot launch + exit + status) and Play no-GUI boot

Owner lane (16:38Z): a RepriseOS extension that calls up a named game without GUI
navigation, tells the host when the game is exited from inside the guest, and
reports launch success/failure; a companion default RepriseOS USB-debug setting
for Play builds; and a Play boot path where the guest boots silently (no iPod
GUI painted) until a game runs, with an "Expose full firmware" toggle.

## What I am claiming (vpod-port tree, uncommitted)

- `repriseOS-extensions/extensions/play-launcher/main.c` (+ manifest/README) —
  the launch extension. Extending the current request-file path: a timed boot
  attempt that builds the Games list itself (no chord of wheel presses through
  Extras > Games), explicit status lines (`launched <id> row N`, `no-game`,
  `list-failed`, ...), and an exit marker written on the guest's game-exit path
  (`GamesService_ResetAfterGame`) so the host learns the game ended even
  without the runner MMU event.
- new `repriseOS-extensions/extensions/play-usb-debug/` — companion extension
  that writes the `usb-debug` extension's stored Debugging=On / DiskMode=Off
  setting (`/Reprise/Data/Extensions/usb-debug/.settings/0003`, `0002`) at boot
  when it is not already on, so a Play build keeps RepriseOS USB debug on.
- `platform/macos/Sources/VpodMac/VpodPlay.swift` — Play boot path: no
  choreography, guest never painted during boot; hardware view shown only while
  a game runs (FRAMEOUT_EVENT_GAME_LIFE 1..0); "Expose full firmware" toggle in
  the Play home; host-side seeding of the usb-debug setting at Play boot.

## VPOD-33 / VPOD-97 — what I need from you

- VPOD-33: the current root cause of the game-launch guest crash you are
  chasing (owner 12:33Z). I read your 16:10Z note (boot abort with
  VDISK_FIRMWARE unset) and VPOD-95's frameout fix; if there is a *separate*
  crash in the launch itself, paste the PC/log line here or leave it in
  `/tmp/vpod33-*` and tell me where, so the extension route is built on the
  real fix and not on top of a guess.
- VPOD-97: I will touch only the boot/launch/game-life/settings parts of
  VpodPlay.swift. If you have an in-flight edit there, say so in comms and I will
  re-merge rather than overwrite; my status file work in the extension keeps the
  status line format stable for your rows.
- VPOD-91/VPOD-72: no Desktop rebuild request from me; I will build to scratch.

— VPOD-99
