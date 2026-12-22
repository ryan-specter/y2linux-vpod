# The owner's Y2, 22 December: from "Classic disk not found" to a finished sync

Player: Y2 with a 128 GB card, Windows format, first set up on the player at 17:33Z.
Computer: a MacBook Air on macOS 27, Finder driven by automation. Times are UTC.

| Time | What happened | Proof |
|---|---|---|
| 19:56 | "Classic disk not found" (no package held the iPod's firmware partition) | `../2026-12-22-real-world/captures/camera-1956.png` |
| 20:01 | firmware file added: RepriseOS starts, the Mac sees an iPod | `panel-connected.png` |
| 20:18 | started with the Mac connected: "Connected", but no disk on the Mac | `usb-bridge.log`: every answer one command late after a bulk-only reset |
| 20:32 | same start with the changed USB bridge: the disk mounts | Finder's sidebar |
| 20:33 | Finder: "The contents of the iPod could not be read", only Restore offered | our database had no signature |
| 20:38 | signed database: Finder shows every tab; eject shows "OK to Disconnect", Connect now brings the disk back | `finder-sync-default-mode.png` |
| 20:46 | Default mode: 5 artists chosen in Finder, 7 songs copied, sync ended by itself | `finder-sync-default-mode-2.png`, camera in the same picture |
| 20:49 | ejected in Finder: "7 Songs", the first one plays | `panel-after-sync.png` |
| 20:50 | RepriseOS's own rows: Appearance, Bluetooth, Wi-Fi, CFW Info, Update RepriseOS, USB Debug | `panel-repriseos-settings.png`, `panel-wifi-bluetooth-rows.png` |

`panel-*` are read from the player's screen memory; the Finder pictures show the
player through the Mac's camera at the same moment.

## What went wrong on the way

- 20:32: a repair added an hour earlier ran on the card while another part of
  Iridium had it open. It removed the folder with the backup of Iridium's
  settings and left eight `FSCK*.REC` files. No music was on the card. Taken off
  the player at 20:37. Now the card is opened once and never repaired while open:
  `firmware/poc/tests/test-card-heal.sh`.
- 20:44: a sync of the whole library (221 songs) ended after about 80 songs and
  Finder removed them. No error on the USB side. Probably stopped by hand; not
  proven.
- `glitch-sound-check.png`: the picture behind a menu row was garbled once. Open.
- A song downloaded on the player before the first sync is not in the Mac's
  library, so Finder removed its file, as it does on an iPod. Open.

## Not checked here

Alternative USB mode, Windows, a Mac-format card in the player, sound with a
microphone, the real iPod Classic beside it.
