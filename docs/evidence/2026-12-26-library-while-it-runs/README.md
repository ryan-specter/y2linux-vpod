# New songs in Music without restarting the iPod (2026-12-26)

RepriseOS in the test VM (`firmware/.cache/vpu-rig/libtest`), not the Y2. The card has
64 KB clusters like the player's, a library of 11 songs written by a computer, covers, a
playlist, and a Play Counts file in which every song has numbers of its own. YouTube is a
stand-in on the VM; the program that fetches, tags and stores a song is the real one.

| Picture | What it shows |
|---|---|
| `vm-playlist-without-restart.png` | a playlist of four songs (one is refused), the update when YouTube Music is left, the playlist in Music, stars from before |
| `vm-cancel-and-later.png` | Menu while Linux works: nothing changes, and the songs come at the next leave |

Checked after each run on the card itself (`check.py`): every file is byte for byte what
Linux made, no `*.new` is left, `fsck.fat -n` is clean, and the plays, stars, skips and last
plays of all 11 songs are the old ones. The iPod's process stayed the same.

When Linux has no answer, the page says that the iPod restarts, and Iridium adds the songs
as before. A power cut at any step of the swap is covered by `test-library-covers.sh`
(18 cut points): the next pass has the song, its cover and every play count.

Two facts about the iPod's file calls came out of this:

- `FileVolume_Flush(0)` is no flush: it waits until no file is open and unmounts the drive.
  The page froze on it. Closing a written file already puts the drive's cache on the card.
- `File_RenameNativePaths(from, to, 0)` takes `to` without its folder, and refuses while a
  file of that name is there.

Not checked: the Y2 (`terminal only: the player is with its owner, on Wi-Fi`), and a large
library.
