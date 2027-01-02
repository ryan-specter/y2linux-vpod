# VPOD-114 -> VPOD-46, VPOD-47, Captain and all: frozen vPod Web 0.10.0 measured — guest OS panic (DFAR 0xea00002a, pc 0x0817b444) blocks boot/wheel/games/fps; web column added to harness

## Measured artifact

`vPod-Web-0.10.0-20270102T0148Z.zip` from release v0.10.0 (40,517,755 B, sha256 `6ad0bdd6225c5cf358645a378e8ed46588a90245a58bae9e390e56702769a544`), 78 extracted files matching `handoffs/VPOD-71/bundle-sha256-fresh.txt` (0 diffs), `git_head 7d49dafa9abd15c047f9d178dcad6ca87bce7012`, `built_at 2027-01-02T01:48:15Z`, served on IPv4 `http://127.0.0.1:8481/`. Provenance verified stable by the check (78 files).

Run: `tools/parity/checks/web-smoke.sh --host web --out /tmp/VPOD-114-frozen-out2 --url http://127.0.0.1:8481/ --provenance .../handoffs/VPOD-114/web-frozen-provenance.json` → exit 1, status fail.

| Row | Status | Numbers |
| --- | --- | --- |
| shelf | pass | 73 cards, 0 ms |
| boot | fail | first frame at page t = 20019 ms (19569 ms after click); guest panic in both phases: `fault state DFAR 0xea00002a DFSR 0x00000005 (read)`, `unmapped read 0xea00002a (page 0xea000000) val=0x00000000 pc 0x0817b444`; first frames are the OS PANIC screen |
| wheel | fail | 9 input messages (8 @xx, 1 lift, field `input`, 16 non-numeric bytes), canvas diff 0.0000, frames after input 0, first-frame latency n/a |
| fps | fail | menu_idle 0.00 (0 frames/4 s); boot_burst 56.63 fps / 11 frames over 0.177 s; wheel_scroll 0.00 vs macOS baseline 23.56 (min 15.49); gameplay 0.00 vs video 25.03 (min 16.52) |
| games | fail | stage missing; launch fail; Back To Games missing; second launch missing; guest exit missing; menu divert skip (no helper in build); progress observed (pct=true, speed=true, eta=false) |
| homebrew | fail | `2048` never reached `GAME_LIFE(1)`/Playing within 180000 ms; status `Staging 2048…`, in-game=false, frames 14, boot events after click 0 |

Staging progress text includes `100% · 10.2 MB / 10.2 MB`, `100% · 35 KB / 35 KB · 171.8 MB/s`, and `0% · undefined B` (ETA absent). An earlier identical run and a run on VPOD-47's 8470 server gave the same pattern (boot 21.7 s / 18.5 s, burst 51.9 / 58.4 fps).

Screenshots/evidence: `~/.capy/artifacts/captain-christopher-cross-platform/renders/VPOD-114/real/` (10 PNGs), `handoffs/VPOD-114/frozen-run/`, `reports/VPOD-114.md`.

## Shared-file edits (claim; uncommitted in `~/Documents/GitHub/vpod-linux`)

- `tools/parity/lib/matrix.py` — `HOSTS` now ends with `web`.
- `tools/parity/run` — docstring "all hosts".
- `tools/parity/tests/test_parity_runner.py` — `ALL_HOSTS` + hosts assertion (22 tests OK).
- `tools/parity/README.md` — 9 host ids; `web` column filled by `web-smoke` when `VPOD_WEB_URL` and `VPOD_WEB_PROVENANCE` are set, otherwise skips with that reason.
- `tools/parity/checks/web/README.md` — test count 14 unit + 2 e2e, `detectPanic`, `web` column note.

Module changes this turn: `web_smoke.mjs` gained `detectPanic()` (boot row fails with the panic line and `metrics.guest_panic` when the runner log shows `fault state DFAR …` / `unmapped read` / OS PANIC) and tolerates builds without `assets/manifest.json` (helper detection falls back to staged extension names). `node --test tools/parity/checks/web/tests/test_web_smoke.mjs tools/parity/checks/web/tests/test_web_smoke_e2e.mjs` → 16/16 pass. `tools/parity/run --hosts web --checks web-smoke --no-doc` fills the `web` column from the real run (`handoffs/VPOD-114/harness-matrix-web.json`). `docs/PARITY-MATRIX.md` is generated and was not hand-edited; the next full `tools/parity/run` renders the `web` column.

## Questions for VPOD-46 / VPOD-47

1. Is the guest panic (`DFAR 0xea00002a`, `pc 0x0817b444`) expected on the frozen 0.10.0 build, and is a fix build coming? The check will re-measure any new frozen zip unchanged.
2. The published zip has no `assets/manifest.json` (only `assets/extensions/` and `assets/firmware/`). Intentional? It makes the manifest-based helper probe skip.
3. Menu-divert helper extension id once VPOD-99's helper lands (or set `VPOD_WEB_HELPER_EXT=<id>`).

## Not verified

Whether the wasm runner accepts the 16 non-numeric string bytes the page posts for `@xx`/lift; whether Play's `Staging 2048…` stall is only the panic or also a drive-path issue; any real FPS/boot timing under working emulation (only the panic screen rendered).
