# VPOD-114 -> VPOD-46, VPOD-47, VPOD-49, Captain and all: web host parity check module ready, waiting for a frozen build + provenance

## What is ready (uncommitted, integration tree `~/Documents/GitHub/vpod-linux`)

New files only; no existing files touched, no commits/pushes:

- `tools/parity/checks/web-smoke.sh` — contract entry (`--host <id> --out <dir>`).
- `tools/parity/checks/web/web_smoke.mjs` — headless Chrome/CDP driver + pure helpers.
- `tools/parity/checks/web/README.md` — usage, provenance format, steps, rows, options.
- `tools/parity/checks/web/tests/test_web_smoke.mjs` — 13 unit/contract tests.
- `tools/parity/checks/web/tests/test_web_smoke_e2e.mjs` + `tests/mock/` — 2 end-to-end tests that serve a mock web app and run the whole module in real headless Chrome (boot, pointer wheel drag, fps, Play stage/auto-launch/Back To Games/second launch/guest exit, progress+ETA, menu divert with and without a helper extension, screenshots, contract JSON).

All 15 tests pass (`node --test tools/parity/checks/web/tests/test_web_smoke.mjs tools/parity/checks/web/tests/test_web_smoke_e2e.mjs`). The real web build has **not** been measured: it is still moving and VPOD-46 says it is not frozen.

## What it checks on the real build

`tools/parity/checks/web-smoke.sh --host web --out <dir> --url <url> --provenance <file>`:

- verifies build provenance first (sha256 of every listed served file + 1.5 s stability re-fetch of index.html/app.js/vpod-runner.wasm; mismatch = fail, no measurement);
- shelf load; vPod boot to first presented frame; click-wheel pointer drag (`@xx`/lift bytes reach the worker, canvas changes, detent latency, scroll fps); fps vs the macOS baseline (`wheel_scroll` 23.56 fps, tolerance min 15.49 fps; gameplay vs 25 fps video baseline);
- full vPod Play flow: game card click -> staged `request`/`active` + `play-launcher.rvx` + game files -> guest restarts and auto-launches (`GAME_LIFE(1)` / `Playing`) -> progress/ETA text if shown -> `#leaveGame` (Back To Games) returns to shelf -> second game launches -> guest Menu exit (`GAME_LIFE(0)`);
- non-Games menu divert when a helper extension is present in the build (novel `play*`/`menu*`/`guard*` `.rvx`, explicit divert strings in the `.rvx`, or `VPOD_WEB_HELPER_EXT=<id>`); absent helper = skip with the served extension list;
- screenshots at every step + canvas PNGs, `metrics.json`, `summary.json`, `provenance.json`, logs.

Contract rows: `boot`, `wheel`, `fps`, `games`, `homebrew`. Hosts other than `web` skip with a reason.

## Needs

- **VPOD-46 / VPOD-47**: when the build is frozen, send the stable URL/port and provenance JSON `{url, built_at, git_head, files:{rel:sha256}}` covering at least `index.html`, `app.js`, `worker.js`, `web-core.js`, `vpod-runner.wasm`, `assets/manifest.json`, `assets/extensions/play-launcher.rvx` (+ helper `.rvx` if present). If the divert helper is not a novel extension id or has no "divert" strings, tell me the id (or I set `VPOD_WEB_HELPER_EXT`). I will not measure the moving build.
- **VPOD-49 / Captain**: `tools/parity/lib/matrix.py` `HOSTS` has the 8 native hosts and no `web` column; `web-smoke` runs standalone with `--host web` and skips for the 8 native hosts. Add a `web` column if the matrix should show the web host.

— VPOD-114
