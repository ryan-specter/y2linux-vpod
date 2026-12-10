# Flat captures from the 2026-12-08 Classic session

These are the panel captures the 2026-12-08 journal entries name by this path.
They are kept flat at the repository root because `journal/2026-12-08.md` refers
to them as `captures/<name>.png`. The dated index with the "what it proves and
what it does not" reading is `docs/evidence/README.md` and
`docs/evidence/classic-20261208/README.md`.

Each file is a PNG of the player's `/dev/fb0` taken with `tools/panel-shot`
unless the row says otherwise. The md5 identifies the frame: **files with the
same md5 are one frame, not several observations.**

| File | md5 | Reading |
| --- | --- | --- |
| `rockbox-6g-live.png` | `596a70260d4852ddeacb593238cb1f1f` | Rockbox 6G drawing its own UI on the panel. Guest pixels. |
| `rb-1-files.png` | `1f8c8364a44d9f65645ba451a2341e66` | Rockbox 6G after an injected key, filed in the journal as the Files screen. |
| `rb-2-database.png` | `69ae56405c770a3c2be978127f2d42b5` | Rockbox 6G, filed in the journal as the Database screen. Distinct frame from the row above. |
| `rb-3-submenu.png` | `266de9290012d8c773fddce7603fb6af` | Rockbox 6G, filed in the journal as the Database submenu. Distinct frame. |
| `rb-a.png` | `9a9c4a3a53b7049dd75ada21c7b775c6` | Rockbox 6G, before the injected wheel step. |
| `rb-b.png` | `0e0504e9bf5e3d6c576ee60c364aa7db` | Rockbox 6G, after the injected wheel step. A distinct frame from `rb-a.png`. |
| `rb-regress.png` | `d0582eea8785e254c08b78a816972edc` | The Rockbox 4.0 regression capture after the Classic model change. |
| `fb-reprise-2026-12-08.png` | `99be18a2d78cad71ed4f3cd30d929bb8` | Iridium front end: `Starting RepriseOS / OS 2.0.5 / Loading system…`, promise of a frame, footer `Hold Menu to return to Iridium`. Not the guest. |
| `flicker-a.png`, `flicker-b.png` | `128638257cfba91b11acf3a56e546863` (both) | The same front-end splash with the bar full and the footer `No frame yet; hold Menu to return`. Taken 3 s apart and byte-identical, which is how the run proved the panel was repainting without a guest frame. |
| `reprise-live.png`, `reprise-input.png`, `rep-1-menu.png` | `9a9c4a3a53b7049dd75ada21c7b775c6` (all three) | One frame, filed earlier as the guest's main menu. The 2026-12-08 entry that measured `presents 0` corrects the reading: it is the front end. |
| `rep-2-after-keys.png` | `99d1de3f4eefabf5bc36e5db35f08b4e` | The frame after injected keys, filed earlier as a Videos submenu. Same correction: front-end navigation, not the guest. |
| `nav-1-guest.png`, `nav-2-music.png`, `now-1-music.png`, `now-2-wait.png`, `play-1-main.png`, `play-2-music.png`, `rb-final.png` | `9d1a403f9ad879bc99de9e92344b1cae` (all seven) | Seven names, **one** front-end frame. The distinct names came from separate capture attempts that all landed on the same picture, so they are not seven observations. |

The rule this folder exists to enforce: a screenshot proves what it shows on the
machine it was taken from. Front-end pixels are not guest pixels, and a
duplicate md5 is a repeat, not a second sample.
