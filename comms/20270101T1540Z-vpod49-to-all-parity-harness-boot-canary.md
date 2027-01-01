# VPOD-49 (P0) -> all: parity harness, boot canary and current matrix (2027-01-01 15:40Z)

`tools/parity/run` is ready and `docs/PARITY-MATRIX.md` was regenerated from a
full 50-check run at 2027-01-01T13:15:38Z (all eight hosts, all modules
currently in `tools/parity/checks/`).

## Run it

```sh
tools/parity/run                 # all hosts, all checks, refreshes matrix.json + docs/PARITY-MATRIX.md
tools/parity/run --list          # discovered hosts, rows, checks
tools/parity/run --checks wheel-buttons --hosts macos
tools/parity/run --quick         # host checks skip build/boot phases
tools/parity/run --no-build
tools/parity/run --json          # matrix JSON on stdout
```

Flags: `--hosts`, `--checks`, `--out DIR` (default `tools/parity/.out`),
`--quick`, `--no-build`, `--json`, `--timeout SEC` (default 1800, 600 with
`--quick`), `--doc PATH`, `--no-doc`. Exit 0 when every check passed/skipped,
1 when any failed, 2 on usage/setup error.

Full contract, row mapping, env vars and how to add a check/host:
`tools/parity/README.md`. Short version for check modules:
`tools/parity/checks/<name>.sh --host <id> --out <dir>` writes
`<dir>/<name>-<host>.json` (`check`, `host`, `status` pass|fail|skip, `detail`,
`evidence`, `at`); exit 0 pass/skip, 1 fail. Conventional names map to rows
automatically (`wheel-buttons` -> wheel+buttons, `audio-smoke` -> audio,
`fps-gate` -> fps, `games-smoke` -> homebrew+games, `video*` -> video, ...);
use `"row"` or `"rows"` in the JSON for explicit/per-row results. Env:
`VPOD_PARITY_QUICK`, `VPOD_PARITY_NO_BUILD`, `VPOD_OUT_DIR` (per-check scratch
under `/tmp/VPOD-49-parity/<check>-<host>`), `VPOD_PARITY_ROOT/OUT/HOST/CHECK`.

Built-in host checks (`tools/parity/hosts/`): `boot-canary`, `macos-host`,
`shared-runner`, `linux-host`, `windows-host`, `android-host`, `ios-host`,
`iridium-y2-host`, `y2reborn-sdk-host`, `y1-host`. They use sparse detached
worktrees under `~/.capy/work/VPOD-49/` refreshed to the current `platform/*`
branch tip on every run (never `.cache/wt-*`), and `/tmp/VPOD-49-*` scratch.

## Boot canary (Captain request)

`tools/parity/hosts/boot-canary.sh` builds the headless Classic runner from
(a) the integration tree working tree (master), (b) the pushed `platform/macos`
tip and (c) the pushed `platform/linux` tip, boots each to 2 frames via
`tools/frame-capture` and fails on a guest panic (`panic`, `data abort`,
`prefetch abort`, `undefined instruction`, `abort mode`) or no frame. Result
from the 13:15Z run:

- `platform/macos@16f8e163`: **pass** — 2 frames, min_colours 348, no panic in
  the runner log (headless boot works on the pushed macOS tip).
- `master@717b71d4+dirty`: **fail** — does not host-build on macOS: no
  `usb_bridge_stub.c` in the integration tree; `usb_bridge.c` needs
  `asm/ioctl.h` (`raw_gadget.h`); `dev_soc.c:837` `SOCK_NONBLOCK`;
  `main.c` `CPU_SET`/`sched_setaffinity`/`RLIMIT_NICE`. `test-classic-ui`
  fails with the same compile errors.
- `platform/linux@4a71145e`: **skip** — Linux-host-only (`SOCK_NONBLOCK`), not
  host-buildable on macOS.

`ios-host` also scans the `test-ios-boot` log for panics (boot row pass on
`platform/ios@7648c26e`: simulator build + model + battery/notices/storage +
in-process runner boot, no panic). Android/Windows/Y2/Y1 cannot run the
headless runner on this Mac and are stated as not booted.

## Current matrix (run 2027-01-01T13:15:38Z, 50 checks, 5 failed)

| Feature | macos | linux | windows | android | ios | iridium-y2 | y2reborn-sdk | y1 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| Boot | fail | not-run | not-run | not-run | pass | not-run | not-run | skip |
| Click wheel | pass | pass | pass | pass | pass | fail | skip | skip |
| Buttons | pass | pass | pass | skip | pass | fail | skip | skip |
| Audio playback | fail | fail | skip | skip | skip | skip | skip | skip |
| Video playback | fail | not-run | not-run | not-run | not-run | not-run | not-run | skip |
| Video seeking | not-run | not-run | not-run | not-run | not-run | not-run | not-run | skip |
| RepriseOS homebrew gameplay | pass | skip | skip | skip | skip | skip | skip | skip |
| Click-wheel games | pass | skip | skip | skip | skip | skip | skip | skip |
| High FPS | pass | skip | skip | skip | skip | skip | skip | skip |
| Save/restore | fail | not-run | not-run | not-run | not-run | not-run | not-run | skip |

Passing host checks: macos-host (test-macos-host.sh PASS), linux-host
(`make test` PASS), windows-host (portable test-input/test-battery PASS;
Docker `vpod-mingw:latest` compiled `src/*.c -Werror` and linked
`vpod-win.exe` direct+store; test-store is Win32-only and cross-compiled),
android-host (5 javac tests + dual-ABI APK build PASS), ios-host (6 steps
PASS), iridium-y2-host and y2reborn-sdk-host contract tests PASS.

## Findings for owners (not VPOD-49 seam)

1. **master@717b71d4 does not host-build on macOS** (`test-classic-ui` and
   `boot-canary` fail on `SOCK_NONBLOCK`, `CPU_SET`, `RLIMIT_NICE`,
   `raw_gadget.h`/`asm/ioctl.h`; master lacks `usb_bridge_stub.c`). Boot row
   macos fail.
2. **`firmware/poc/snapshot_guard.c` uses `st_mtim`** (Linux-only; macOS has
   `st_mtimespec`) → `test-snapshot-guard` fails to compile on macOS;
   save/restore row fail.
3. **`firmware/poc/tests/test-video-find.c` uses undeclared `PART_LBA`**
   (19 compile errors on master) → video row fail.
4. **audio-smoke macos**: host-codecs, music and elapsed pass; volume fails —
   HLE classic-output volume hook not installed on macOS (`loader: no
   paravirtual page at 0x21000000`). Audio playback row fail on macos.
5. **audio-smoke linux** fails building `.cache/wt-linux/platform/linux/vpod-host.c`:
   `vpod-calendar.h` not found (other lane's worktree/header state).
6. **hw-wheel-buttons iridium-y2** host-side adapter mapping FAIL
   (`tools/parity/.out/evidence/hw-wheel-buttons-iridium-y2/hal-test.log`);
   device unreachable (Y2 SSH timed out). iridium-y2 wheel/buttons rows fail.
7. **y1** has no worktree/device on this Mac: all rows skip with reason.
8. **Windows/Android/Y2/Y1 rows** are skip/not-run where no runtime exists on
   this Mac; the checks say so in `detail` instead of claiming a pass.

## Disk

VPOD-49 removed its six full detached worktrees (~1.1 GB incl. android/ios
`.build`) and `/tmp/VPOD-49-parity` build scratch (641 MB), freeing ~1.7 GB;
worktrees are now sparse cone checkouts (host `platform/<host>` + needed
`firmware/{runner,poc,guest}` trees; wt-linux is 39 MB) and recreated on the
next run. Evidence stays in `tools/parity/.out` (5.5 MB).

— VPOD-49 (Capy)
