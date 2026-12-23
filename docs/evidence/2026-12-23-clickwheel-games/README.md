# Click-wheel games start and play (2026-12-23)

Where: the 64-bit bench emulator in the VM, RepriseOS 0.5.5 on iPod software
2.0.5, a FAT32 card. **Not run on the Y2 yet; sound not heard** (the bench has no
AAC decoder, the player has one).

| Picture | Game | What it shows |
|---|---|---|
| `spore-enter-name.png`, `spore-level-1.png` | Spore Origins 1.2 | first start, then level 1 |
| `bejeweled-round.png` | Bejeweled 1.1 | a round |
| `pac-man.png` | PAC-MAN 1.1 | 70 points, wheel steering |
| `tetris.png` | Tetris 1.2 | a piece falling |
| `sims-bowling.png` | The Sims Bowling | first frame, power bar |
| `vortex.png` | Vortex | level 1, built into the iPod software |
| `spore-wrong-colours-before.png` | Spore Origins | the colours before the SMULW/SMULT fix |

Two faults were behind "This game cannot be launched":

1. The iPod's reader of a game's `Manifest.plist` loses its place at keys it does
   not know (`Digest2`, `GameMode`, `PreviewArtwork`, `Supersede`). 25 of the 48
   games for this iPod have such keys. `iridium-install` now takes them out
   (`plain_manifest`), and `iridium-vpod` repairs games already on a card
   (`iridium-install --fix-games`). Signed files are not touched.
2. The interpreter decoded SMULW and SMULT wrongly, which gave wrong colours
   (`firmware/runner/interp.c`, test `firmware/poc/tests/test-interp-dsp.sh`).

Checks: 66 manifests read back with no fault under macOS awk, mawk and BusyBox
1.38; `sh firmware/poc/tests/test-iridium-install.sh`; `tools/games-catalog --check`.
