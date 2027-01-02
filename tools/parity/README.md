# vPod cross-platform parity harness (`tools/parity`)

One command runs every parity check module for every host, records real
evidence, and regenerates the parity matrix:

```sh
tools/parity/run
```

It discovers `tools/parity/checks/*.sh` (owned by feature lanes) and the
built-in host checks under `tools/parity/hosts/`, runs them sequentially for
each selected host with a per-check timeout, writes every result into
`tools/parity/.out/`, aggregates them into `tools/parity/.out/matrix.json`,
and renders `docs/PARITY-MATRIX.md`.

Nothing in the matrix is inferred. A cell is only `pass`, `fail` or `skip`
because a check wrote that result for that host in this run; every other cell
is `not-run`.

## Flags

| Flag | Meaning |
| --- | --- |
| `--hosts IDS` | Comma-separated host ids to run (default: all 8). Repeatable. |
| `--checks NAMES` | Comma-separated check names to run (default: all discovered). Repeatable. |
| `--out DIR` | Output directory for result JSON, logs and `matrix.json` (default `tools/parity/.out`; relative paths resolve against the repo root). |
| `--quick` | Fast mode: built-in host checks skip build/boot phases; check modules see `VPOD_PARITY_QUICK=1`. Default timeout drops to 600 s. |
| `--no-build` | Do not build: built-in host checks skip builds; check modules see `VPOD_PARITY_NO_BUILD=1`. |
| `--json` | Print the matrix JSON to stdout instead of the summary table (progress still goes to stderr). |
| `--timeout SEC` | Per-check timeout (default 1800 s, 600 s with `--quick`). The whole process group is terminated on timeout. |
| `--doc PATH` | Markdown output path (default `docs/PARITY-MATRIX.md`). |
| `--no-doc` | Do not write the Markdown matrix. |
| `--list` | Print the discovered hosts, rows and checks, then exit. |

Exit status: `0` when every check passed or skipped, `1` when any check
failed (including timeouts and JSON-contract violations), `2` for a usage or
setup error.

`--list` is the quickest way to see what is discovered:

```sh
tools/parity/run --list
```

## Hosts and matrix rows

Host ids (matrix columns, always in this order):

`macos`, `linux`, `windows`, `android`, `ios`, `iridium-y2`, `y2reborn-sdk`, `y1`, `web`

The `web` column is filled by `tools/parity/checks/web-smoke.sh` when
`VPOD_WEB_URL` and `VPOD_WEB_PROVENANCE` are set (see
`tools/parity/checks/web/README.md`); without them the module skips with that
reason. Other check modules skip the `web` host unless they support it.

Matrix rows (always in this order):

| Row id | Label |
| --- | --- |
| `boot` | Boot |
| `wheel` | Click wheel |
| `buttons` | Buttons |
| `audio` | Audio playback |
| `video` | Video playback |
| `video-seek` | Video seeking |
| `homebrew` | RepriseOS homebrew gameplay |
| `games` | Click-wheel games |
| `fps` | High FPS |
| `save-restore` | Save/restore |

### Aggregation

A check result may contribute to one or more rows (see below). A cell
combines every contributing result for that row and host with precedence
**fail > pass > skip**. Evidence paths from all contributing results are
listed in the cell. With no contributing result the cell is `not-run` with no
evidence. A host excluded by `--hosts` is `not-run` with the detail
`host not selected in this run`.

### Output layout

With the default `--out tools/parity/.out`:

- `tools/parity/.out/matrix.json` — the full matrix document: rows, hosts,
  cells (`status`, `evidence`, `detail`, `checks`), every normalised check
  result, options and timestamp.
- `tools/parity/.out/<check>-<host>.json` — the raw contract JSON each check
  wrote for that host.
- `tools/parity/.out/logs/<check>-<host>.log` — command, exit status and
  combined stdout/stderr of the check process.
- `tools/parity/.out/evidence/<check>-<host>/...` — evidence files written by
  built-in host checks (test logs, reports).
- `docs/PARITY-MATRIX.md` — generated Markdown: matrix table (one column per
  host, every cell `pass`/`fail`/`skip`/`not-run` plus its evidence path),
  coverage counts, the checks table and the reproduce command.

Generated files under `.out/` are overwritten on each run. A stale result
JSON is deleted before its check starts, so a check that fails to write a new
result can never inherit an old `pass`.

## Check-module contract (`tools/parity/checks/<name>.sh`)

A check module is any `tools/parity/checks/<name>.sh`. The harness invokes it
once per selected host as:

```sh
tools/parity/checks/<name>.sh --host <host-id> --out <dir>
```

- Working directory: repository root.
- `--host` is one of the 9 host ids (`web` is the browser/WASM host; `web-smoke` measures it).
- `--out` is the harness output directory (`tools/parity/.out` by default).
- The module writes exactly one file: `<out>/<name>-<host>.json`.

Required JSON fields:

```json
{
  "check": "<name>",
  "host": "<host-id>",
  "status": "pass|fail|skip",
  "detail": "one line on what was run and seen",
  "evidence": "path/to/log-or-artifact (repo-relative or absolute)",
  "at": "2026-12-31T21:00:00Z"
}
```

- `status` must be `pass`, `fail` or `skip`. Unknown or unreachable host =
  `skip` with a reason in `detail`; never invent a `pass`.
- Exit status: `0` for `pass` or `skip`, `1` for `fail`. The harness treats a
  non-zero exit as `fail` even if the JSON says `pass`, and a missing or
  invalid JSON file as `fail` with the log path as evidence.
- `evidence` must point at a real log, capture or artifact from this run. If
  it is empty the harness falls back to the check's process log.
- `detail` should name what was actually exercised (host-side model, real
  guest, device capture, build-only, skipped reason, etc.) so the matrix cell
  is not read as more than it is.

### Choosing matrix rows

The contract JSON above is enough for conventional module names; the harness
maps the module name to rows:

| Module name contains | Matrix row(s) |
| --- | --- |
| `wheel` and `button` (e.g. `wheel-buttons`) | `wheel`, `buttons` |
| `wheel` | `wheel` |
| `button` | `buttons` |
| `audio` (e.g. `audio-smoke`) | `audio` |
| `fps` / `framerate` (e.g. `fps-gate`) | `fps` |
| `game` / `homebrew` (e.g. `games-smoke`) | `homebrew`, `games` |
| `video` | `video` |
| `video` + `seek`/`scrub` | `video`, `video-seek` |
| `boot` | `boot` |
| `save` / `snapshot` / `restore` | `save-restore` |

For anything else, or for a module that covers several features with
different outcomes per host, add optional fields to the JSON:

- `"row": "<row-id>"` — assign the check's `status`/`detail`/`evidence` to
  one row.
- `"rows": {"<row-id>": {"status": "pass|fail|skip", "detail": "...", "evidence": "..."}}`
  — authoritative per-row results. Rows not listed are not contributed by
  this check; each entry may omit `detail`/`evidence` to inherit the
  check-level values. Unknown row ids are ignored with a warning recorded in
  `matrix.json`.

If neither `row` nor `rows` is present and the name maps to no row, the
result still appears in the checks table and `matrix.json`, but no matrix
cell is filled.

### Environment passed to checks

| Variable | Value |
| --- | --- |
| `VPOD_PARITY_ROOT` | Repository root. |
| `VPOD_PARITY_OUT` | Harness output directory. |
| `VPOD_PARITY_HOST` | Host id being checked. |
| `VPOD_PARITY_CHECK` | Check name. |
| `VPOD_PARITY_QUICK` | `1` in `--quick` mode, else `0`. |
| `VPOD_PARITY_NO_BUILD` | `1` in `--no-build` mode, else `0`. |
| `VPOD_OUT_DIR` | Per-check build scratch directory (`/tmp/VPOD-49-parity/<check>-<host>` by default; override the root with `VPOD_PARITY_TMP_ROOT`). Keep builds and caches out of shared trees. |

`--quick` and `--no-build` are passed as extra `--quick` / `--no-build` flags
only to the built-in host checks under `tools/parity/hosts/`; external
modules should read the environment variables instead (so a module that only
parses `--host` and `--out` never sees an unknown option).

### Minimal module template

```sh
#!/bin/sh
# tools/parity/checks/audio-smoke.sh
set -eu
host=""; out=""
while [ $# -gt 0 ]; do
    case "$1" in
        --host) host=$2; shift 2 ;;
        --out) out=$2; shift 2 ;;
        *) echo "audio-smoke: unknown argument: $1" >&2; exit 2 ;;
    esac
done
[ -n "$host" ] && [ -n "$out" ] || exit 2
mkdir -p "$out"

# ... run the check, write evidence under "$out/evidence/audio-smoke-$host/" ...
status=skip
detail="reason this host was skipped"
evidence="$out/logs/audio-smoke-$host.log"
at=$(date -u +%Y-%m-%dT%H:%M:%SZ)
cat >"$out/audio-smoke-$host.json" <<EOF
{"check":"audio-smoke","host":"$host","status":"$status","detail":"$detail","evidence":"$evidence","at":"$at"}
EOF
[ "$status" = fail ] && exit 1
exit 0
```

Modules can also write the JSON with
`python3 "$VPOD_PARITY_ROOT/tools/parity/lib/emit.py" --out "$out" --check
audio-smoke --host "$host" --status pass --detail "..." --evidence "..."`
(add `--row <row-id>` or `--rows <json-file>` for explicit row assignment);
`emit.py` fills `at` and writes atomically.

## Built-in host checks (`tools/parity/hosts/<check>.sh`)

Built-in checks follow the same CLI and JSON contract, with two additions:

- The file declares its host in a header comment: `# parity-host: <host-id>`.
  The check name is the file stem, and the result file is
  `<out>/<stem>-<host>.json`.
- They also accept `--quick` and `--no-build` (and read `VPOD_PARITY_QUICK` /
  `VPOD_PARITY_NO_BUILD`), and can emit per-row results via `"rows"`.

Shared shell helpers live in `tools/parity/lib/hostlib.sh` (`parity_parse`,
`parity_emit`, `parity_rel`, `parity_worktree`, `parity_skip_all_rows`).

| Check | Host | What it runs | Rows it reports | `--quick` / `--no-build` |
| --- | --- | --- | --- | --- |
| `macos-host` | `macos` | `sh test-macos-host.sh` in `~/Documents/GitHub/vpod-port/platform/macos` (override with `VPOD_MACOS_PORT`; falls back to `.cache/wt-macos`). Host bridge, capability gating, drive/sync, trackpad combos, mic path, battery passthrough, notices. | `wheel`, `buttons` (host-side trackpad/touch-wheel and multi-finger combos, read from step 8 of the suite log) | `--quick`: skip with reason; `--no-build`: still runs (does not build the app). |
| `boot-canary` | `macos` | Builds the headless Classic runner and boots it to first frames with `tools/frame-capture` for the integration tree working tree (master), the pushed `platform/macos` tip and the pushed `platform/linux` tip; scans the runner log for guest panics (`panic`, `data abort`, `prefetch abort`, `undefined instruction`, `abort mode`). Uses `usb_bridge_stub.c` for the macOS host build (the integration tree has no stub, so it falls back to `usb_bridge.c` and reports the compile error). | `boot` | `--quick`/`--no-build`: skip with reason (builds the runner). |
| `shared-runner` | `macos` | Subset of `firmware/poc/tests` via `tools/test-all --device off --build never` (PATH includes `/opt/homebrew/sbin` so `mkfs.fat` is found): `test-classic-ui` (full mode), `test-snapshot-guard`, `test-video-yuv`, `test-video-mode`, `test-video-find`, `test-video-pace`, `test-wheel-pad`. | `boot` (`test-classic-ui`), `save-restore` (`test-snapshot-guard`), `video` (video unit tests), `wheel` (`test-wheel-pad`, hardware pad source) | `--quick`/`--no-build`: skip `test-classic-ui` (it builds the production host machine) and report `boot` as skip with reason. |
| `linux-host` | `linux` | Detached worktree of `platform/linux` under `~/.capy/work/VPOD-49/wt-linux` (override root with `VPOD_PARITY_WORK_ROOT`); `make test` (builds `vpod-host`, runs the host self-test in 4 modes). | `wheel` (host self-test: absolute capacitive wheel positions 0/30/60/90 + trackpad virtual wheel) | `--quick`: `make` + one `--self-test`; `--no-build`: run existing `vpod-host --self-test` or skip with reason. |
| `windows-host` | `windows` | Detached worktree of `platform/windows` (`wt-windows`). Cross-compiles the tracked `src/*.c` with MinGW-w64 `-Wall -Wextra -Werror` and links `vpod-win.exe` for the direct and store flavours (in Docker `vpod-mingw:latest` or a local `x86_64-w64-mingw32-gcc`/`VPOD_MINGW_CC`), and runs the portable host unit tests (`test-input.c`, `test-battery.c`; `test-store.c` is Win32-only and is cross-compiled, not run natively) with the native compiler when they are present on the branch checkout. The Docker run mounts the worktree root so `src/vpod_win.c` finds `../../../firmware/runner/vpod-store.h`. | `wheel`, `buttons` (portable input model) only when those tests run; when only the cross-build runs, every row is `skip` with the reason (built, not run on Windows). | Always runs what the branch checkout provides; `--quick`/`--no-build` do not change it. Without MinGW-w64 or Docker the check is `skip` with every row `skip` and the reason in `detail`. |
| `android-host` | `android` | Detached worktree of `platform/android` (`wt-android`). Runs the `javac` host tests present on the branch (`test-wheel-input`, `test-systems`, `test-battery`, `test-drive-setup`, `test-notices`) and, in full mode, `sh build.sh` (dual-ABI APK, which runs `javac` on the Android sources). Uses `JAVA_HOME` or `/opt/homebrew/opt/openjdk@17`. | `wheel` (`VpodWheelInputTest`: display-only capacitive wheel model) when `test-wheel-input.sh` is on the branch; otherwise `skip` with the branch-checkout reason | `--quick`/`--no-build`: javac tests only, APK build skipped and stated in `detail`; a branch checkout with no test scripts and no build is `skip` with reason. |
| `ios-host` | `ios` | Detached worktree of `platform/ios` (`wt-ios`). Requires `xcrun -sdk iphonesimulator` (Xcode); otherwise `skip` with reason. Full mode runs whichever of `build.sh` (simulator app), `test-ios-model.sh`, `test-ios-battery.sh`, `test-ios-notices.sh`, `test-ios-storage.sh`, `test-ios-boot.sh` (in-process runner boot) exist on the branch checkout; scripts absent from the branch are reported as missing, not as passes. | `boot` (`test-ios-boot`), `wheel` (`test-ios-model`: capacitive wheel model, `@xx` bytes, lift/reposition, overlay); each is `skip` with reason when its script is absent or in quick mode | `--quick`/`--no-build`: only the lightweight Swift checks present on the branch; `boot`/`wheel` rows skip with reason. |
| `iridium-y2-host` | `iridium-y2` | Detached worktree of `platform/iridium-y2` (`wt-iridium-y2`); `test-iridium-contract.sh` (no device contact). | none (host contract only; feature rows need a device check module) | same in all modes. |
| `y2reborn-sdk-host` | `y2reborn-sdk` | Detached worktree of `platform/y2reborn-sdk` (`wt-y2reborn-sdk`); `test-y2reborn-sdk.sh` (no device contact). | none (SDK package/contract only) | same in all modes. |
| `y1-host` | `y1` | No Y1 worktree or attached Y1 device on this Mac. | every row `skip` with the reason | same in all modes. |

Detached worktrees are created with `git worktree add --detach --no-checkout`
from the `platform/*` branches and refreshed to the current branch tip on
every run (`git checkout --detach <branch>`), so other lanes' `.cache/wt-*`
checkouts are never touched and the checks see the committed branch state.
Each worktree is a sparse cone checkout of the host's `platform/<host>` plus
the `firmware/runner`, `firmware/poc` and `firmware/guest` trees it needs, so
the six host worktrees stay small instead of filling the shared disk. Scratch lives under `~/.capy/work/VPOD-49/` (override with
`VPOD_PARITY_WORK_ROOT`) and `/tmp/VPOD-49-*` (`VPOD_OUT_DIR` per check).
Remove them at lane end with `git worktree remove --force` for each scratch
worktree plus `rm -rf ~/.capy/work/VPOD-49 /tmp/VPOD-49-*`.

## Adding a check module (feature lane)

1. Create `tools/parity/checks/<name>.sh` (executable). Follow the contract
   above: parse `--host` and `--out`, write `<out>/<name>-<host>.json`, exit
   0 for `pass`/`skip` and 1 for `fail`.
2. Put raw logs/captures under `<out>/evidence/<name>-<host>/` (or another
   real path) and point `evidence` at them; use `VPOD_OUT_DIR` for builds.
3. Either pick a conventional name (see the mapping table) or add `row` /
   `rows` to the JSON for exact row control, including per-row outcomes when
   one module covers several features.
4. Run `tools/parity/run --checks <name> --hosts <host>` to iterate, then a
   full `tools/parity/run` to refresh `matrix.json` and
   `docs/PARITY-MATRIX.md`.
5. A module that cannot run on a host must still write its JSON with
   `status: "skip"` and a clear `detail` reason.

## Adding a host or a host check

- To add a check for an existing host, create
  `tools/parity/hosts/<check>.sh` with `# parity-host: <host-id>` in the
  first lines, source `tools/parity/lib/hostlib.sh`, call
  `parity_parse "<check>" "$@"`, run the check into
  `$PARITY_EVIDENCE_DIR`, write per-row results to a JSON file and call
  `parity_emit <status> "<detail>" "<evidence>" "<rows-file>"`. Exit 1 when
  the status is `fail`.
- A host id is the fixed set in `tools/parity/lib/matrix.py` (`HOSTS`). To
  add a new host column, add it there and in the row registry docs; the
  harness validates `--hosts` and `# parity-host:` against that list. New
  rows are added to `ROWS` in the same file with an id and a display label.
- Built-in checks must keep builds in `VPOD_OUT_DIR` / detached worktrees
  and never modify shared trees or other lanes' checkouts.

## Runner tests

The harness itself has tests under `tools/parity/tests/` that build throwaway
fixture repositories and exercise discovery, pass/fail/skip, row mapping,
`rows`/`row` overrides, timeouts, stale-result protection, JSON-contract
errors, `--quick`/`--no-build` propagation, host-script discovery and the
Markdown matrix:

```sh
python3 -m unittest discover -s tools/parity/tests -p 'test_*.py'
```

or directly:

```sh
python3 tools/parity/tests/test_parity_runner.py
```
