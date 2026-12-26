# YouTube Music as an app in RepriseOS, and long lists (26 December 2026)

`terminal only: the player did not answer over Wi-Fi all afternoon.` Everything here is
from the virtual iPod Classic on a computer. Not seen on the Y2 yet. Classic side:
`not tested on real hardware`.

- Build: `youtube-music.rvx` 0.5.0, 33856 bytes, SHA-256 in
  `firmware/guest/classic-2.0.5/MANIFEST.sha256`, RepriseOS 0.5.5 with its default set.
- **`apps-row-opens-page-vm.png`**: Extras > Apps lists "YouTube Music" with its icon.
  Select opens the page; Menu leads back to the list, which then says "Opened Once".
  The pane beside Extras says "0 Apps" at the very first start, because the extension
  writes its folder `/Reprise/Apps/youtube-music/` during that start, and "1 App" after.
- **`liked-music-130-songs-vm.png`**: Liked Music with 130 songs. The list asks for the
  next 50 when the choice comes within 12 songs of the end; the last row says "Loading
  Songs" meanwhile. "Download Playlist" was started on it and showed "Liked Song 108".

How the row is opened: the page behind Games and Apps sends an event named
`list.chosen`; the extension answers it for its own row and leaves every other row to the
system (`hardware/ipod-map.tsv`, `os-0x0899c8a8-games-list-event`).

Open: a start without Homebrew (the row then stands in Extras), Extension Manager taking
the folder away with the extension, another language, a second start on the player.
