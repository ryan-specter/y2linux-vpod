# Album covers and playlists for songs that no computer put on the drive

26 December 2026. `podium-library` writes the cover inside a song (`.m4a` or
`.mp3`, JPEG or PNG) into the iPod's own `ArtworkDB`, and every
`/Playlists/*.m3u8` into the song database.

## Seen in the VM (stock 2.0.5 body, runner of `d575a13e`, 320x240 frames)

- `cov-np.png`: RepriseOS plays the four songs of a playlist; each shows its own
  cover on Now Playing.
- `cov-pl.png`: RepriseOS lists the playlist "Party / 90s" with its four songs.
- `cov-osos.png`: the original iPod software 2.0.5 shows the same covers in its
  main menu.

With a copy of a library that iTunes had synced, iTunes' own covers and the new
ones stand side by side, and no record of iTunes changes.

## Measured on the Y2 (01:01Z, a copy of the card's library in `/tmp`)

`podium-library` md5 `f878dfd8113e1fc259c243dee4b7a59a`:

| Pass | Time |
|---|---|
| 14 songs, 5 of them without a listed cover | 0.69 s |
| nothing new | 0.01 s |

An independent iPod library reads the result: 14 songs, 10 with a cover, no
picture missing, playlist "Party / 90s" with two songs.

## Checks

`test-library-covers`, `test-library-merge`, `test-library-service` on the Mac
and on Linux.

## Not checked

The covers on the Y2's own screen (no iPod system without a guest restart at
that moment), the playlist page and Now Playing of the original iPod software,
a computer's sync after the covers were added, a real iPod Classic beside it.
