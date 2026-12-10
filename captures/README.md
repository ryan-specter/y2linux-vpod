# Flat captures from the 2026-12-08 Classic session

These are the panel captures the 2026-12-08 journal entries name by this path.
They are kept flat at the repository root because those entries refer to them as
`captures/<name>.png`. The dated index is `docs/evidence/README.md`.

Each file is a PNG of the player's `/dev/fb0` taken with `tools/panel-shot`. The
md5 identifies the frame: **files with the same md5 are one frame, not several
observations.**

The **Source** column says how the reading was made. `read` means the image was
opened and looked at on 2026-12-10, when this index was written. `transcribed`
means the reading comes from the journal text and was not re-checked against the
image; treat those rows as a claim, not a measurement.

| File | md5 | Reading | Source |
| --- | --- | --- | --- |
| `rockbox-6g-live.png` | `596a70260d4852ddeacb593238cb1f1f` | Rockbox main menu on the panel, `Files` highlighted, clock `06:21`. Rockbox drew this itself. | read |
| `rb-2-database.png` | `69ae56405c770a3c2be978127f2d42b5` | Rockbox main menu, `Database` highlighted, clock `06:25`. | read |
| `rb-b.png` | `0e0504e9bf5e3d6c576ee60c364aa7db` | Rockbox main menu, `Database` highlighted, clock `06:24`. A different frame from `rb-2-database.png`, not a repeat of it. | read |
| `rb-regress.png` | `d0582eea8785e254c08b78a816972edc` | Rockbox main menu, `Database` highlighted, clock `06:51`. The Rockbox 4.0 regression capture. | read |
| `rb-3-submenu.png` | `266de9290012d8c773fddce7603fb6af` | Rockbox `Database` submenu: Load to RAM, Auto Update, Initialize Now, Update Now, Gather Runtime Data, Export Modifications, Import Modifications, Select directories to scan. | read |
| `rb-1-files.png` | `1f8c8364a44d9f65645ba451a2341e66` | Rockbox **boot screen** (`ROCKbox`, `Ver. 4.0`), not a Files list. The file name is misleading; the journal's "splash" label is the correct one. | read |
| `reprise-main`-class frames: `reprise-live.png`, `reprise-input.png`, `rep-1-menu.png`, `rb-a.png` | `9a9c4a3a53b7049dd75ada21c7b775c6` (all four) | One frame: the **iPod Classic main menu** — `iPod` title, Music, Videos, Photos, Podcasts, Extras, Settings, Shuffle Songs, with the music-note artwork and `No Music`. The Classic guest drew it. `rb-a.png` is the same frame, so its name does not make it a Rockbox capture. | read to `reprise-live`/`rb-a`; the other two names share the md5 |
| `rep-2-after-keys.png` | `99d1de3f4eefabf5bc36e5db35f08b4e` | The **iPod Classic Videos submenu**: Movies, Rentals, TV Shows, Music Videos, Video Playlists, Settings, with `No Movies`. The frame after injected keys, drawn by the Classic guest. | read |
| `fb-reprise-2026-12-08.png` | `99be18a2d78cad71ed4f3cd30d929bb8` | Iridium front end: `Starting RepriseOS`, `OS 2.0.5`, `Loading system…`, progress about two thirds, footer `Hold Menu to return to Iridium`. Not the guest. | read |
| `flicker-a.png`, `flicker-b.png` | `128638257cfba91b11acf3a56e546863` (both) | The same front-end splash with the bar full and the footer `No frame yet; hold Menu to return`. Taken 3 s apart and byte-identical, which is how that run proved the panel was repainting without a guest frame. | `flicker-a` read; `flicker-b` shares the md5 |
| `nav-1-guest.png`, `nav-2-music.png`, `now-1-music.png`, `now-2-wait.png`, `play-1-main.png`, `play-2-music.png`, `rb-final.png` | `9d1a403f9ad879bc99de9e92344b1cae` (all seven) | One front-end frame: the Iridium menu (`iPod` Classic 2.0.5, `Rockbox 6G` Classic 4.0, Wi-Fi & Bluetooth, vPod Drive, Apps & Software, Settings, Help). Seven names, **one** picture: separate capture attempts all landed on the same screen, so they are not seven observations, and `rb-final.png` is not a Rockbox frame. | `nav-1-guest` read; the rest share the md5 |

Corrected on 2026-12-10 against the pixels: an earlier journal entry concluded
that every Classic-looking capture in this folder was the front end. Three of
the md5s say otherwise — `9a9c4a3a…` (main menu) and `99d1de3f…` (Videos
submenu) are the Classic guest's own screens, and only `9d1a403f…` and
`128638257c…` and `99be18a2…` are the Iridium front end. Two file names also
describe the wrong screen: `rb-1-files.png` is the Rockbox boot screen, and
`rb-a.png` is the Classic menu.

The rule this folder exists to enforce: a screenshot proves what it shows on the
machine it was taken from, and a duplicate md5 is a repeat, not a second sample.
