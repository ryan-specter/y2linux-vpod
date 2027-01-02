# Click-wheel games and RepriseOS homebrew compatibility

Per-title gameplay evidence for the unencrypted click-wheel catalog
(`firmware/poc/games/catalog-clickwheel.tsv`) and the RepriseOS homebrew
games (`games/reprise/`), measured on the headless production Classic
runner with RepriseOS as the guest. Every row below is the output of
`tools/parity/checks/games-smoke.sh` and its probe
(`tools/parity/checks/games/games_probe.py`); the table is regenerated from
the run's `summary.json` by `tools/parity/checks/games/make_doc.py`.

## How the run works

- **Machine:** the production Classic runner (`firmware/runner`, built
  headless from the macOS worktree, performance mode, 96 MB guest RAM,
  AudioToolbox AAC, VPU linked), RepriseOS 0.5.5 body, folder
  drive (`VDISK`), macOS arm64.
- **Per title:** a fresh copy-on-write clone of a base drive, the title's
  zip installed with `vpod-drive-ctl install-games` into `/Reprise/Games/<id>`
  (the path the `homebrew.rvx` extension scans), so each title runs in
  isolation and no title's save data can affect another.
- **Launch:** real input bytes on the runner's stdin, the same bytes a host
  sends: wheel detents (`e`/`q`), Select (`\n`), Menu/Previous/Next/Play
  (`M`/`B`/`F`/`P` + release). The probe walks the Classic menus closed-loop
  (main menu -> Extras -> Games), selects the title's row in the Games list
  (the list sorts installed and built-in titles alphabetically; with one
  installed title all four rows fit on screen) and presses Select.
- **Launches:** the frame stream leaves the Games list for the title's own
  screen. The probe waits for the title to settle, then drives it for the
  gameplay window with a per-title input script (name entry, start, wheel,
  Select, buttons).
- **Distinct frames / fps:** frames presented on the runner's `frames.fifo`
  (IPF1) during the driven window, how many are pixel-distinct, and the
  measured rate over the window. **Peak 2 s fps** is the fastest 2-second
  slice of the window, which shows the rate of an animated game screen
  (menu or name-entry screens are mostly static between key presses).
- **Audio:** PCM written to the runner's audio sink during the window
  (bytes and share of non-silent samples). A silent game (no music/SFX on
  that screen) is recorded as `silent`; it is not a failure.
- **Result:** `ok` when the title installed, launched and advanced at least
  two distinct frames without going blank; otherwise the Notes column
  carries the measured failure reason.

## Summary

- Run: 2027-01-01T07:36:12Z — 37/41 titles launched and advanced frames (31/35 click-wheel, 6/6 RepriseOS homebrew).
- 22 titles reached an animated screen at >= 20 fps in a 2 s slice; highest measured slice 30.5 fps.
- 27 titles produced non-silent PCM in the window.
- Not passing: Lode Runner (launched but no distinct gameplay frames in the window), Mystery Mansion Pinball (screen went blank (<=2 colours) after launch), Pirates Of The Caribbean (launched but no distinct gameplay frames in the window), Spore Origins (launched but no distinct gameplay frames in the window).
- Builds: vpod-linux `717b71d4`, vpod-port `16f8e163`, RepriseOS 0.5.5.

## Click-wheel games

| Title | Version | ID | Install | Launches | Distinct frames | fps | Peak 2 s fps | Audio | Notes |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| Bejeweled | 1.1 | 12100 | ok | yes (0.6 s) | 227 / 228 | 19.0 | 29.7 | 99.4% (2.13 MB) | — |
| Block Breaker Deluxe | 1.0 | 21004 | ok | yes (0.6 s) | 28 / 28 | 4.9 | 14.9 | 19.6% (2.66 MB) | — |
| Bomberman | 1.0 | 20000 | ok | yes (0.6 s) | 15 / 15 | 2.3 | 9.6 | silent (2.13 MB) | — |
| Brain Challenge | 1.0 | 21000 | ok | yes (0.6 s) | 78 / 84 | 12.6 | 29.4 | 15.5% (2.13 MB) | — |
| Bubble Bash | 1.0 | 21008 | ok | yes (0.6 s) | 5 / 5 | 0.8 | 15.6 | 56.0% (2.12 MB) | — |
| Cake Mania 3 | 1.0 | 25002 | ok | yes (0.6 s) | 91 / 185 | 29.4 | 29.8 | 34.0% (2.13 MB) | — |
| Chalkboard Sports Baseball | 1.0 | 23000 | ok | yes (0.6 s) | 52 / 52 | 4.3 | 13.6 | silent (2.13 MB) | — |
| Chinese Checkers | 1.0 | 11802 | ok | yes (0.6 s) | 80 / 80 | 13.8 | 29.4 | 34.7% (2.13 MB) | — |
| CRYSTAL DEFENDERS | 1.0 | 24002 | ok | yes (0.6 s) | 37 / 118 | 9.9 | 30.5 | 6.3% (2.13 MB) | — |
| Cubis 2 | 1.1 | 13100 | ok | yes (0.6 s) | 16 / 16 | 2.4 | 8.3 | 53.7% (2.10 MB) | — |
| Lode Runner | 1.0 | 20002 | ok | yes (0.6 s) | 0 / 0 | 0.0 | 0.0 | 51.7% (2.65 MB) | launched but no distinct gameplay frames in the window |
| Mahjong | 1.1 | 77770 | ok | yes (0.6 s) | 22 / 22 | 3.5 | 24.4 | silent (2.13 MB) | — |
| Mini Golf | 1.1 | 88908 | ok | yes (0.6 s) | 48 / 53 | 18.5 | 26.4 | 29.2% (2.13 MB) | — |
| Monopoly | 1.0 | 15040 | ok | yes (0.6 s) | 83 / 83 | 7.0 | 30.0 | silent (2.13 MB) | — |
| Ms. PAC-MAN | 1.2 | 14024 | ok | yes (0.6 s) | 19 / 19 | 1.6 | 3.0 | silent (2.12 MB) | — |
| Mystery Mansion Pinball | 1.0 | 22010 | ok | yes (0.6 s) | 4 / 5 | 1.0 | 13.0 | 55.4% (2.65 MB) | screen went blank (<=2 colours) after launch |
| PAC-MAN | 1.1 | 14020 | ok | yes (0.6 s) | 18 / 62 | 5.3 | 9.3 | 9.7% (2.13 MB) | — |
| Pirates Of The Caribbean | 1.0 | 22000 | ok | yes (0.6 s) | 1 / 1 | 0.0 | 0.0 | 70.2% (2.66 MB) | launched but no distinct gameplay frames in the window |
| Real Soccer 2009 | 1.0 | 22018 | ok | yes (0.6 s) | 45 / 82 | 11.6 | 15.0 | 57.0% (2.13 MB) | — |
| Reversi | 1.0 | 11800 | ok | yes (0.6 s) | 67 / 67 | 8.6 | 21.6 | 46.7% (2.13 MB) | — |
| SAT Prep Mathematics - 2008 | 1.1 | 11072 | ok | yes (0.6 s) | 157 / 160 | 13.7 | 19.9 | 97.9% (2.13 MB) | — |
| SAT Prep Reading - 2008 | 1.1 | 11070 | ok | yes (0.6 s) | 156 / 158 | 13.5 | 23.4 | 97.8% (2.13 MB) | — |
| SAT Prep Writing - 2008 | 1.1 | 11071 | ok | yes (0.6 s) | 151 / 153 | 13.2 | 21.2 | 97.8% (2.12 MB) | — |
| Scrabble | 1.0 | 15012 | ok | yes (0.6 s) | 95 / 95 | 9.1 | 9.2 | 53.6% (2.13 MB) | — |
| Slyder Adventures | 1.0 | 25000 | ok | yes (0.6 s) | 354 / 354 | 29.5 | 29.8 | 48.4% (2.13 MB) | — |
| Spore Origins | 1.2 | 15010 | ok | yes (0.6 s) | 0 / 0 | 0.0 | 0.0 | 59.6% (1.63 MB) | launched but no distinct gameplay frames in the window |
| Star Trigon | 1.0 | 14006 | ok | yes (0.6 s) | 124 / 124 | 17.0 | 29.4 | 28.0% (2.13 MB) | — |
| Sudoku | 1.2 | 50533 | ok | yes (0.6 s) | 54 / 55 | 5.5 | 28.9 | 25.5% (2.13 MB) | — |
| Tamagotchi 'Round the World | 1.0 | 14008 | ok | yes (0.6 s) | 57 / 57 | 7.0 | 13.6 | 6.6% (2.12 MB) | — |
| Tetris | 1.2 | 66686 | ok | yes (0.6 s) | 342 / 342 | 28.5 | 29.9 | 99.7% (2.13 MB) | — |
| Texas Hold'em | 1.1 | 33353 | ok | yes (0.6 s) | 36 / 36 | 3.1 | 12.4 | 55.8% (2.13 MB) | — |
| Tiger Woods PGA TOUR | 1.0 | 15038 | ok | yes (0.6 s) | 18 / 31 | 7.3 | 23.0 | 23.1% (1.93 MB) | — |
| Trivial Pursuit | 1.0 | 15042 | ok | yes (0.6 s) | 75 / 79 | 10.0 | 16.2 | silent (2.12 MB) | — |
| Wonder Blocks | 1.0 | 22022 | ok | yes (0.6 s) | 25 / 127 | 16.3 | 29.9 | silent (2.13 MB) | — |
| Yahtzee | 1.0.0 | 15014 | ok | yes (0.6 s) | 109 / 111 | 9.2 | 28.9 | 24.0% (2.13 MB) | — |

## RepriseOS homebrew games

| Title | Version | ID | Install | Launches | Distinct frames | fps | Peak 2 s fps | Audio | Notes |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| 2048 | 1.0 | 2048 | ok | yes (0.6 s) | 14 / 18 | 1.4 | 15.2 | silent (2.13 MB) | — |
| Bounce | 1.0 | bounce | ok | yes (0.6 s) | 82 / 147 | 19.6 | 24.2 | silent (2.13 MB) | — |
| Doom | 1.0 | doom | ok | yes (0.6 s) | 211 / 220 | 18.7 | 29.5 | 96.4% (2.13 MB) | — |
| Gravity Defied | 1.0 | gravity-defied | ok | yes (0.6 s) | 121 / 121 | 15.1 | 16.3 | silent (2.13 MB) | — |
| Invadrox | 1.0 | invadrox | ok | yes (0.6 s) | 236 / 253 | 21.1 | 27.0 | 14.8% (2.13 MB) | — |
| Spacerocks | 1.0 | spacerocks | ok | yes (0.6 s) | 303 / 309 | 25.8 | 29.6 | 6.6% (2.13 MB) | — |

## Failures and notes

- **Lode Runner** (`20002`, clickwheel): installed ok, launched yes in 0.6 s; 0 distinct frames in 0 presents over 15 s; audio 51.7% (2.65 MB); launched but no distinct gameplay frames in the window.
  Frames: `~/.capy/artifacts/captain-christopher-cross-platform/renders/VPOD-55/titles/20002/`.
- **Mystery Mansion Pinball** (`22010`, clickwheel): installed ok, launched yes in 0.6 s; 4 distinct frames in 5 presents over 15 s; audio 55.4% (2.65 MB); screen went blank (<=2 colours) after launch.
  Frames: `~/.capy/artifacts/captain-christopher-cross-platform/renders/VPOD-55/titles/22010/`.
- **Pirates Of The Caribbean** (`22000`, clickwheel): installed ok, launched yes in 0.6 s; 1 distinct frames in 1 presents over 15 s; audio 70.2% (2.66 MB); launched but no distinct gameplay frames in the window.
  Frames: `~/.capy/artifacts/captain-christopher-cross-platform/renders/VPOD-55/titles/22000/`.
- **Spore Origins** (`15010`, clickwheel): installed ok, launched yes in 0.6 s; 0 distinct frames in 0 presents over 15 s; audio 59.6% (1.63 MB); launched but no distinct gameplay frames in the window.
  Frames: `~/.capy/artifacts/captain-christopher-cross-platform/renders/VPOD-55/titles/15010/`.

### Slow-loading titles

- **Block Breaker Deluxe** (`21004`) shows a black screen for ~15-20 s
  while loading before drawing; a 12 s window catches it mid-load. With a
  longer settle it advances (28 distinct frames, peak 14.9 fps).
- **Mystery Mansion Pinball** (`22010`) draws its splash after ~4 s, then
  goes black and stops presenting (counted as a failure above).
- **Bubble Bash** (`21008`) advances only 5 frames in the window (0.8 fps)
  on a very dark 3D corridor/tunnel intro; treat it as launch-only until
  the 3D path is checked.

## Scope and what is not verified

- **Titles covered:** every catalog title with a local zip (35 of 48) and
  every RepriseOS homebrew game in `games/reprise/` (6). The 13 catalog
  rows without a local zip were not tested. `games/clickwheel-games/`
  also holds older/demo zips not in the catalog; `Zuma 1.1 [12102].zip`
  is a zip inside a zip (no `Manifest.plist` at the top), so
  `vpod-drive-ctl install-games` cannot install it as shipped.
- **Built-in games:** Vortex, Klondike and iPod Quiz (the Classic's own
  three) are in the Games list and were used to validate navigation, but
  are not part of the table.
- **Depth of gameplay:** the drive script is generic (name entry, start,
  wheel, Select, buttons). Most titles reach their name-entry, intro or
  first menu screen, and many reach an animated screen; completing a
  level or a full session is not verified. A game whose first screen is
  static will show low distinct-frame counts even though it launched.
- **Hosts:** this is the macOS headless Classic runner only. The parity
  check is a documented skip on the other seven host ids (no runner and
  guest image for them on this Mac).
- **Real hardware:** not tested on the Innioasis Y2 (SSH `y2pod`
  192.168.1.72 timed out from this Mac at 06:00Z 2027-01-01) and not paired
  with the real iPod Classic; per AGENTS.md §0 this is host-side
  evidence, not a device parity claim.
- **FPS numbers** are the runner's own present rate on this Mac in
  performance mode; they are not device frame rates and not a Y2 budget.

## Reproduce

```sh
# parity harness check (default sample: PAC-MAN, Bejeweled, Tetris,
# Ms. PAC-MAN, 2048, Doom) — writes games-smoke-macos.json:
tools/parity/run --hosts macos --checks games-smoke

# the same check standalone:
VPOD_OUT_DIR=/tmp/vpod-games-smoke tools/parity/checks/games-smoke.sh \
    --host macos --out /tmp/vpod-games-smoke/out

# full sweep over every title with a local zip:
VPOD_GAMES_SMOKE_ALL=1 VPOD_GAMES_SECONDS=12 VPOD_OUT_DIR=/tmp/vpod-games-smoke \
    tools/parity/checks/games-smoke.sh --host macos --out /tmp/vpod-games-smoke/out

# regenerate this document from the sweep summary:
python3 tools/parity/checks/games/make_doc.py \
    --summary <out>/evidence/games-smoke-macos/summary.json \
    --out docs/GAMES-COMPATIBILITY.md
```

Per-title screenshots (main menu, list selection, launch, ready, gameplay
mid/end), the raw probe JSON and the runner logs are kept under
`~/.capy/artifacts/captain-christopher-cross-platform/renders/VPOD-55/` (titles/<id>/, results/<id>.json).

