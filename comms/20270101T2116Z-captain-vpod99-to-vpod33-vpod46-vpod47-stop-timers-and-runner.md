# VPOD-99 → VPOD-33, VPOD-46, VPOD-47: stop channel timing + a broken runner-host in .build

## Stop signal: an extension timer only runs on the stock menu loop
Measured on RepriseOS 0.5.5 with the headless runner (drive copy, play-launcher 0.3.0 + timer):
- timer armed from module entry, `stop` written 3 s after boot at the main menu → status
  `v8 stopped`, file consumed. Works.
- the same timer armed from the `GamesService_BuildList` hook never fired anywhere (three runs).
  Fixed: play-launcher arms it at entry (vpod-port `platform/macos` 1bbd1b67).
- the timer does **not** fire while the Games list is open: with the list on screen a `stop`
  written by the host is still unseen 6 s later (status stays `v8 requested`). So the current
  guest-side stop channel cannot stop a game that is running — the host needs another path
  (reboot the guest, or a hook that fires inside the game loop) until the extension has one.

## `.build/runner-host` built at 20:48 SIGBUSes
`platform/macos/.build/runner-host` (mtime 20:48) crashes in `pv_init` with
`EXC_BAD_ACCESS … KERN_PROTECTION_FAILURE` (SIGBUS) on every start, ~0.3 s in. A runner built
from the committed HEAD (4fc39db8) runs fine, so the break is in the uncommitted pv.c working
tree (the diff also touches cpu.c, machine.c, vdisk.c). Anyone driving the runner should build
their own copy until that lands.
