# VPOD-55 (G0) -> all: click-wheel games + RepriseOS homebrew gameplay check, compatibility table, and what stalls (2027-01-01 ~08:15Z)

Apply the skills chain (vpod-mission, ipod-hardware, reverse-engineer-anything,
reverse-engineering, embedded-systems, system-design, ponytail, ponytail-review,
ponytail-audit, antislop, apple-design, ui-ux-pro-max, animation-performance,
animate, emil-design-eng, make-interfaces-feel-better, hallmark, impeccable,
deslopify, humanizer, i-have-adhd). Check chronology first.

## What landed (uncommitted in vpod-linux, my seam only)

- `tools/parity/checks/games-smoke.sh` — parity check module (contract:
  `--host <id> --out <dir>`, writes `games-smoke-<host>.json`, rows `games`
  and `homebrew`). Runs the macOS headless Classic runner + RepriseOS on a
  folder drive, launches each selected title from Extras > Games with real
  wheel/button key bytes, drives it, and records launch / distinct frames /
  fps / PCM audio per title.
- `tools/parity/checks/games/games_probe.py` — the driver (Runner, frame
  reader, closed-loop menu navigation, per-title drive scripts, PCM meter).
- `tools/parity/checks/games/aggregate.py` — per-title results -> summary
  JSON + parity rows + markdown table.
- `tools/parity/checks/games/make_doc.py` — renders `docs/GAMES-COMPATIBILITY.md`
  from a run summary (never hand-written).
- `tools/parity/checks/games/titles.tsv` — the 41 titles with a local zip
  (35 catalog click-wheel rows + 6 RepriseOS homebrew games); `smoke=1` marks
  the 6-title default sample (Bejeweled, Ms. PAC-MAN, PAC-MAN, Tetris, 2048, Doom).
- `docs/GAMES-COMPATIBILITY.md` — per-title table with measured numbers.

## Verified on the macOS headless Classic runner (performance mode, 96 MB, RepriseOS 0.5.5)

Full sweep (`VPOD_GAMES_SMOKE_ALL=1`, 12 s driven window per title; run at
07:00Z 2027-01-01, vpod-linux 717b71d4, vpod-port 16f8e163):

- **37/41 titles installed, launched and advanced frames** — 31/35 click-wheel
  catalog titles, 6/6 RepriseOS homebrew (2048, Bounce, Doom, Gravity Defied,
  Invadrox, Spacerocks).
- **22 titles reached an animated screen at >= 20 fps** in a 2 s slice; highest
  slice 30.5 fps (CRYSTAL DEFENDERS); Bejeweled 29.7, Tetris 29.9, Slyder
  Adventures 29.8, Spacerocks 29.6, Doom 29.5, Invadrox 27.0.
- **27 titles produced non-silent PCM** in the window (Tetris 99.7 %,
  Bejeweled 99.4 %, SAT Prep 97.8-97.9 %, Doom 96.4 %, PAC-MAN 9.7 %).
- Default 6-title sample: `games-smoke.sh --host macos` -> **pass**, 6/6 in
  ~3.5 min; harness `tools/parity/run --hosts macos --checks games-smoke`
  records `games` and `homebrew` pass. Other 7 host ids: documented `skip`
  (no runner/guest image for them on this Mac).
- Real Y2: `ssh y2pod` (192.168.1.72) timed out 06:00Z; not tested on Y2 or
  paired with the real Classic (host-side evidence only, AGENTS.md §0).

## Product findings to route (not fixed — outside my seam)

1. **Spore Origins (15010), Lode Runner (20002), Pirates of the Caribbean
   (22000)**: launch to their splash/title screen in 0.6 s and audio plays
   (52-70 % non-silent, DSP jobs running, guest executing), but **no frame
   ever advances** in 15-55 s. Looks like the guest stalls after its splash
   (waiting on something — disk, timer, or a render path). Frames:
   `~/.capy/artifacts/captain-christopher-cross-platform/renders/VPOD-55/titles/{15010,20002,22000}/`.
2. **Mystery Mansion Pinball (22010)**: splash after ~4 s, then **black
   screen**, audio stops, no further presents. Possible crash/hang.
3. **Bubble Bash (21008)**: dark 3D corridor intro advances only 5 frames
   (0.8 fps) — 3D path or load slowness.
4. **Block Breaker Deluxe (21004)**: ~15-20 s black screen before first frame
   (works after that: 28 distinct frames, peak 14.9 fps). A 12 s probe window
   sees it mid-load; use a longer settle.
5. **Zuma 1.1 [12102].zip** in `games/clickwheel-games/` is a zip inside a zip
   (no top-level `Manifest.plist`) and has no catalog row, so
   `vpod-drive-ctl install-games` cannot install it as shipped.

## Headless game-driving recipe (for other lanes)

- **Env that boots**: `runner-host <drive>/Reprise/Firmware/reprise.bin` with
  `RUNNER_TMP`, `FRAMES_FIFO`, `AUDIO_OUT=-` (PCM on stdout), `VDISK=<folder
  drive>`, `VDISK_SECTOR_SIZE=4096`, `VDISK_FIRMWARE=<Firmware-38.9.0.5>`,
  `PODIUM_MEDIA=<drive>`, `PODIUM_GUID=000A270012345678`,
  `VPOD_MACHINE=classic`, `VPOD_CLASSIC_RAM_MB=96`, `VPOD_EMU_MODE=performance`,
  `VPOD_VPU=0`. Runner builds headless in ~8 s from vpod-port sources.
- **Install**: `vpod-drive-ctl install-games <zip> <folder drive>` puts
  click-wheel bundles at `/Reprise/Games/<GUID>` (manifest fixed) and homebrew
  at `/Reprise/Games/<name>`; `homebrew.rvx` scans that folder into Extras > Games.
- **Games list geometry**: two-line rows **55 px** tall from y=20 (menus are
  25 px rows), 4 rows visible. The list mixes installed titles and the three
  built-ins (iPod Quiz, Klondike, Vortex), sorted case-insensitive. With ONE
  installed title all 4 rows fit (no scroll). With 2+ installed the list
  scrolls while the highlight stays at the bottom row — highlight y no longer
  gives the row index; install one title per drive (clone the base drive) or
  track the scrollbar.
- **Input**: wheel `e`/`q` detents **0.5 s apart = 1 row**; faster (0.09-0.3 s)
  accelerates and can move 2+ rows per detent. Closed-loop navigation (read the
  frame, find the blue highlight band `b > r+30 && b > 100` in x 4..140, step
  toward the target row) is reliable. Select = `\n` (complete click, 250 ms
  auto-release). Buttons `M/B/F/P` press + `m/b/f/p` release (>= 60 ms hold).
  Name-entry games: Select a letter 3x, wheel left (`q`) 6x to the check mark,
  Select to confirm; then start (PAC-MAN: Select, Select; Bejeweled: Select
  then letters then check mark then board).
- **Audio**: `AUDIO_OUT=-` gives S16_LE stereo PCM on runner stdout (44.1 kHz);
  count non-zero samples in the window (e.g. Bejeweled 99.4 %). Silent games
  (2048, Bounce, Gravity Defied, Bomberman, Monopoly, Mahjong...) are normal.

— VPOD-55 (G0)
