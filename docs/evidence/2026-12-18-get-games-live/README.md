# Get Games live install and launch (2026-12-18)

Proof that the running RepriseOS guest can use Get Games to download a
click-wheel game zip from `ryan-specter/vpod-linux`, install it into
`/Reprise/Games/<id>`, restart, and then list and launch the game.

## What changed

`firmware/poc/iridium-games` already had the Get Games download path: GitHub
LFS media URL with raw fallback, SHA-256 check, unzip, install, guest restart.
The click-wheel install branch needed two fixes:

- Clear the manifest `DRM` and `Verify` flags and remove `*.sinf`,
  `Manifest.plist.p7b`, `._*` and `.DS_Store` for games placed under
  `/Reprise/Games/`. The RepriseOS homebrew hook only bypasses the manifest
  signature there; the catalog zips carry plaintext `eapp` executables, so
  leaving DRM/Verify set made the OS try to decrypt them again or verify a
  signature that is gone.
- Require a `PlatformID` 3 (iPod classic) entry in the manifest. Do not copy
  the platform-1 entry into new platform rows. Platform-1-only zips carry the
  old click-wheel executable whose interface IDs (`OpenGLES 0xa54d1f04`,
  `Audio 0xf259c8d9`, `miscTBD 0xcb49a94f`, `Settings 0xfe1ce191`) the
  Classic 2.0.5 OS does not resolve. Adding platform 3 to such a manifest made
  the game appear in the list, but launch ended at the OS screen "This version
  of the game is no longer supported." The fixed script refuses those zips
  with `has no iPod classic (platform 3) executable`.

Deployed md5: `/usr/bin/iridium-games` `9f0633a295ffae063d39d036490f8bab`;
`/usr/bin/iridium-repair` `296864f868d81b81b37ff9ff5da737ab`.
`iridium-repair snapshot` refreshed the 35-file overlay and
`iridium-repair check --quiet` returned 0.

## Game used for the live proof

PAC-MAN 1.1, catalog id `14020`:

- Zip: `games/clickwheel-games/PAC-MAN 1.1 [14020].zip`
- Zip SHA-256: `7df00642754d720fa0bdb5a7aa727b7bdbf6798add39bfbcd6736d1bb2c27749`
- Size: 9,405,988 bytes
- Manifest platforms: 1, 2, 3
- Platform 3 executable: `Executables/pacman_7422761.bin`
- Executable SHA-256:
  `ea2566008a844d4b2d6255539bd3569e9074f3867ef25352cf54a993947b6070`
- Installed to `/Reprise/Games/14020` with 71 files, `DRM false`,
  `Verify false`, and no `.sinf`, `.p7b`, `._*` or `.DS_Store` files.

Ms. PAC-MAN Demo 1.0 (`14005`) was the first test. It only has a platform-1
manifest. The earlier platform-copy experiment showed it in Extras > Games, but
launch ended at the OS "This version of the game is no longer supported."
screen. It is now refused by the installer and was removed after the test.

## Live chain

1. Guest: Extras > Get Games > Click-wheel games; selected PAC-MAN 1.1.
2. Emulator log (`emulator-install-excerpt.txt`, lines 5750-5768):
   `games: install requested by the guest`, downloaded 9,405,988 bytes,
   `ok: installed PAC-MAN into Reprise/Games/14020`, `1 game(s) installed`,
   `install finished; restarting the guest`.
3. Guest restarted. Runner log (`runner-game-map.txt`) shows
   `s5l8702: guest section 0x18000000 -> DRAM 0x0bf00000 (native)`, the game
   window mapping used by the `eapp` executable.
4. Guest UI: Extras > Games showed PAC-MAN between Ms. PAC-MAN Demo and Peggle,
   with icon and "Never Played".
5. Launch: PAC-MAN title screen, Play Game menu, START GAME, READY! screen, then
   gameplay at score 30 with Pac-Man and four ghosts moving. Exit returned to
   the Games list with PAC-MAN marked "Played Once".
6. Cleanup: removed `/Reprise/Games/14005`, `/Reprise/Games/14020` and
   `/Reprise/Data/Games/gamedata_RW/14020`; restarted the guest. Extras shows
   `16 Games` and the Games list has no PAC-MAN or Ms. PAC-MAN Demo entries.

## Panel captures

All captures are 480x360 panel frames from `tools/panel-shot`:

- `panel-getgames-menu.png` - Get Games menu.
- `panel-click-list-top.png` - top of the click-wheel game list.
- `panel-pacman-selected.png` - PAC-MAN 1.1 selected in the click-wheel list.
- `panel-install-progress.png` - install progress at 70% Installing PAC-MAN.
- `panel-install-done.png` - install complete at 100%.
- `panel-after-restart.png` - main menu after the guest restart.
- `panel-games-list-pacman.png` - PAC-MAN in Extras > Games, selected.
- `panel-pacman-title.png` - PAC-MAN title/main menu after launch.
- `panel-pacman-play-menu.png` - PLAY GAME submenu with START GAME selected.
- `panel-pacman-ready.png` - PLAYER ONE READY!
- `panel-pacman-gameplay.png` - gameplay at score 30.
- `panel-pacman-played-once.png` - Games list after exit, PAC-MAN "Played Once".
- `panel-ms-pacman-incompatible.png` - Ms. PAC-MAN Demo platform-1 error
  screen (before the installer was fixed to refuse it).
- `panel-clean-extras-16-games.png` - Extras after cleanup, 16 Games.
- `panel-clean-games-bottom.png` - bottom of cleaned Games list.
- `panel-final-connected.png` - final guest state, Connected/USB mounted.

## Final state

See `live-state.txt`. The guest is running (`podium-emulator` and `runner-y2`),
`/Volumes/IPOD` is mounted, `Reprise/Games` has the original 7 entries, the
test games and PAC-MAN save data are gone, and no test temp files remain.
The lock and keep-awake files are absent.

## Not verified

- No camera or paired real iPod capture; all UI evidence is panel frames.
- No audio recording of the game or of the guest output.
- Not every one of the 66 click-wheel catalog entries was installed or tested;
  the installer now refuses the platform-1-only entries and the platform-3
  entries follow the same path proven with PAC-MAN 1.1.
