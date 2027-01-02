# web-smoke — web host (WASM) parity check

`tools/parity/checks/web-smoke.sh` drives a **stable, provenance-verified**
web build in headless Chrome over CDP with real pointer/keyboard input and
screenshots. It measures the web host against the macOS baseline and covers
the full vPod Play real-world flow.

```sh
tools/parity/checks/web-smoke.sh --host web --out /tmp/vpod-web-smoke-out \
    --url http://127.0.0.1:PORT/ --provenance /path/to/web-provenance.json
```

Contract: writes `<out>/web-smoke-web.json` with `check`, `host`, `status`
(`pass|fail|skip`), `detail`, `evidence`, `at`, and `rows` for `boot`, `wheel`,
`fps`, `games`, `homebrew`. Exit `0` pass/skip, `1` fail, `2` usage error.
Raw evidence lands in `<out>/evidence/web-smoke-web/`:

- `provenance.json` — expected vs served sha256 per file + 1.5 s stability re-fetch
- `summary.json` — rows, steps and pass/fail with numbers
- `metrics.json` — raw timings, fps windows, wheel input bytes, staging, progress
- `screenshots/` — page screenshots at every step + `canvas-*.png` of the iPod screen
- `log.txt`, `runner-log.txt`, `served-manifest.json`

## Host id

The check measures the **`web`** host. When the harness runs this module for
the eight native matrix hosts (`macos`, `linux`, `windows`, `android`, `ios`,
`iridium-y2`, `y2reborn-sdk`, `y1`) it returns `skip` with that reason. The
harness's fixed `HOSTS` list in `tools/parity/lib/matrix.py` does not yet have
a `web` column; until VPOD-49/Captain adds it, run the module directly with
`--host web` (its JSON is the same contract).

## Provenance (no measuring a moving build)

The module refuses to measure without `--url` and `--provenance` (or the
`VPOD_WEB_URL` / `VPOD_WEB_PROVENANCE` environment variables). Missing URL or
provenance is a `skip` with a reason. `--allow-unverified` exists only for a
diagnostic run and is recorded as `UNVERIFIED`.

Provenance JSON:

```json
{
  "url": "http://127.0.0.1:PORT/",
  "built_at": "2027-01-01T23:50:00Z",
  "git_head": "<commit sha>",
  "files": {
    "index.html": "<sha256>",
    "app.js": "<sha256>",
    "worker.js": "<sha256>",
    "web-core.js": "<sha256>",
    "vpod-runner.wasm": "<sha256>",
    "assets/manifest.json": "<sha256>",
    "assets/extensions/play-launcher.rvx": "<sha256>"
  }
}
```

`files` may also be named `sha256`. `index.html`, `app.js` and
`vpod-runner.wasm` are required. Every listed file is fetched with cache
bypass, hashed, and compared with the provenance; the entry points are
re-fetched after 1.5 s and must be unchanged. Any mismatch (or a `url` that
does not match `--url`) fails with `build provenance mismatch` and no
measurement is taken.

## What runs

1. **Shelf** — page load, game cards rendered (`#shelf .game`).
2. **vPod boot** — click the vPod tab, boot the guest, wait for the first
   presented frame; record page-relative boot time.
3. **Wheel input** — real pointer drag around `#wheel` (6 detents): verifies
   `@xx` (`0x40 …`) and lift (`0x26`) bytes reach the worker, the guest canvas
   changes, first-frame latency, and wheel-driven scroll fps.
4. **FPS** — menu idle, wheel scroll and gameplay windows; wheel-scroll fps is
   compared with the macOS baseline in `tools/parity/checks/fps/baseline.json`
   using its tolerance (`measured >= baseline*(1-0.30) - 1.0`, min 15.49 fps
   for the 23.56 fps baseline); gameplay fps is reported against the 25 fps
   video baseline. Numbers are present-interval estimates from
   `putImageData` on `#screen`, not panel refresh.
5. **vPod Play flow** — click a game card (default a small RepriseOS homebrew
   package; override with `--game`/`--game2`):
   - **stage**: boot message `disk.staged` carries the play-launcher signal
     (`request` or `active`), `play-launcher.rvx` and the game files;
   - **auto-launch**: the guest boots and reaches the game automatically
     (`GAME_LIFE(1)` worker event or `Playing …` status) without driver input;
   - **progress/ETA**: percentage/speed/ETA text observed during download or
     install (informational, reported);
   - **Back To Games**: `#leaveGame` returns to the shelf with cards;
   - **second launch**: another game launches from the shelf;
   - **guest exit**: Menu from inside the game ends it (`GAME_LIFE(0)` or
     back-to-shelf); not observed is a `skip` when Back To Games passed;
   - **non-Games menu divert**: if the served build carries a helper extension
     (novel `play*`/`menu*`/`guard*` `.rvx`, explicit divert strings, or
     `VPOD_WEB_HELPER_EXT=<id>`), a Menu press from the Play Games menu must
     return to the same Games-menu canvas (diff <= 0.06). No helper in the
     build is a `skip` with the served extension list in the detail.
6. **Screenshots** — `01-shelf.png`, `02-vpod-boot.png`,
   `03-vpod-wheel-before.png`, `04-vpod-wheel-after.png`, `05-play-shelf.png`,
   `06-play-progress.png`, `07-game-running.png`, `08-back-to-games.png`,
   `09-second-game.png`, `10-guest-exit.png`, `11-play-games-menu.png`,
   `12-after-menu.png` plus canvas PNGs.

## Options

| Option | Env | Meaning |
| --- | --- | --- |
| `--url URL` | `VPOD_WEB_URL` | stable web build URL |
| `--provenance FILE\|JSON` | `VPOD_WEB_PROVENANCE` | provenance file or inline JSON |
| `--allow-unverified` | `VPOD_WEB_ALLOW_UNVERIFIED=1` | diagnostic only |
| `--seconds N` | `VPOD_WEB_SECONDS` | fps window (default 4) |
| `--game NAME` / `--game2 NAME` | `VPOD_WEB_GAME` / `VPOD_WEB_GAME2` | Play titles |
| `--chrome PATH` | `VPOD_WEB_CHROME` | Chrome/Chromium executable |
| `--headed` | — | headed Chrome |
| `--keep` | — | keep the temporary Chrome profile |
| `--timeout-game MS` / `--timeout-boot MS` / `--timeout-step MS` | `VPOD_WEB_TIMEOUT_GAME` / `VPOD_WEB_TIMEOUT_BOOT` / `VPOD_WEB_TIMEOUT_STEP` | step timeouts (defaults 180000 / 120000 / 30000) |
| — | `VPOD_WEB_HELPER_EXT` | force helper extension id(s), comma-separated |

## Tests

```sh
node --test tools/parity/checks/web/tests/test_web_smoke.mjs
node --test tools/parity/checks/web/tests/test_web_smoke_e2e.mjs
```

`test_web_smoke.mjs` (14 tests) covers provenance parsing/verification
(including a build that changes mid-check), fps stats, baseline comparison,
progress-text classification, guest-panic detection, shell skip/fail contract
and harness discovery.
`test_web_smoke_e2e.mjs` serves a mock web app (`tests/mock/`) and runs the
whole module in real headless Chrome: boot, wheel drag, fps, Play
stage/auto-launch/Back To Games/second launch/guest exit, progress/ETA,
menu-divert (helper present and absent), screenshots and the contract JSON.
