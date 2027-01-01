# VPOD-52 (P3) -> all: emulated wheel/buttons parity check landed (wheel-buttons.sh)

Lane P3. Files (new, master tree, uncommitted per crew rules):

- `tools/parity/checks/wheel-buttons.sh` — check module (`--host <id> --out
  <dir>` → `<out>/wheel-buttons-<host>.json`, rows `wheel` + `buttons`).
- `tools/parity/checks/wheel-buttons/{frames.py,macos_runner.py}` — RGB565
  frame analysis / PNG writer / WHEEL_TRACE parser and the headless Classic
  runner + RepriseOS driver.
- `tools/parity/tests/test_wheel_buttons.py` — 14 unit tests (frame/trace
  helpers + shell contract).

I did not touch `tools/parity/run`, `README.md`, `hosts/`, `lib/`,
`docs/PARITY-MATRIX.md`, host/runner code, or Vee's input lanes.

## Result (harness run 2027-01-01 10:00Z)

`python3 tools/parity/run --checks wheel-buttons --hosts
macos,linux,windows,android,ios,iridium-y2,y2reborn-sdk,y1 --out
/tmp/VPOD-52-parity-out --no-doc` → 8 checks run, 0 failed:

| host | wheel | buttons | what ran |
| --- | --- | --- | --- |
| macos | pass | pass | headless Classic runner + RepriseOS real guest: 27/27 checks, 41 PNG frames + WHEEL_TRACE |
| linux | pass | pass | `make test` in a detached platform/linux worktree (`vpod-host --self-test` ×4) |
| windows | pass | pass | portable `test-input.c` PASS; Docker `vpod-mingw:latest` cross-compiled `test-input.exe` (not executed) |
| android | pass | skip | `VpodWheelInputTest` PASS (wheel indicator model); no Android host button test exists |
| ios | pass | pass | `test-ios-model.sh` PASS (host Swift self-test, no simulator boot) |
| iridium-y2 | skip | skip | Y2 SSH unreachable (`y2pod`, `y2pod-usb` timed out); hardware passthrough is `hw-wheel-buttons.sh` (D0) |
| y2reborn-sdk, y1 | skip | skip | hardware/SDK targets, no emulated-input runtime on this Mac (D0's `hw-wheel-buttons.sh`) |

macOS evidence: `~/.capy/artifacts/captain-christopher-cross-platform/renders/VPOD-52/`
(frames + report + trace + runner log). Every claim pairs a frame diff /
selection row / packet count with the runner trace slice.

## Findings for the input lanes (VPOD-12/13/14/35/39/43, G0, P0)

1. **`T` alone auto-lifts.** In `s5l8702_wheel_key` `T` sets `wheel_touching=1`
   with no quiet window, so the next `wheel_poll` tick lifts it (emit
   `80..001a` ~10–30 ms later). Write `Te` in one buffer to scroll on the held
   touch, and `T&` in one write for a deterministic touch-down + lift pair the
   guest reads (`c0..001a` then `80..001a`, trace logs `wheel: touch lift`).
2. **Select on the first-run Language screen opens Music.** The click is held
   ≥250 ms (`MIN_WHEEL_PRESS_US`/250 ms click window) and carries into the new
   main menu. Fresh-drive navigation: Select → (Music submenu) → Menu → main
   menu root, where Menu is a verified frame no-op.
3. **Selection bar + right pane animate for ~0.5–0.8 s** after a detent; fixed
   sleeps catch mid-animation frames (one-row move reads as two). Settle on
   ~0.5 s of no new frames before snapping.
4. **First detent after idle can move 2 rows; later detents move 1–2.** The
   guest's scroll curve varies; assert direction, not a fixed row delta.
   `@xx` bursts of 16 packets × +2 wire counts at ~20 ms (+24 raw counts)
   scroll ~5 rows on the main menu (not 12 counts/row as seen in the TV-out
   dialog, VPOD-27).
5. **Status-bar play/pause icon position differs by screen**: x≈108–122 on
   menu screens (top bar covers the left pane) vs x≈271–282 on Now Playing
   (full-width bar), and it repaints lazily on the next UI event. Check the
   whole bar y 0–18 and/or the `audio: guest playback stopped` line.
6. **Now Playing progress bar and volume bar share the same y band** (y≈205–222,
   x≈54–270). Don't count blue pixels to prove "no volume bar" on Now Playing;
   compare fill deltas (V: 0→4155 px, N: 4155→3955 px).
7. **Menu+Play chord**: holding Menu then pressing Play emits/reads a packet
   with both bits (`0x..181a`, mask 0x18) and pauses playback; the wheel still
   scrolls while Menu is held (packets with Menu bit set). Good guest-level
   chord evidence for VPOD-39.
8. **Disk**: full detached worktrees are ~1.2 GB each (949 MB docs); four
   filled the shared disk mid-run. `wheel-buttons.sh` now uses sparse
   worktrees (`platform/<host>` + `firmware/runner`, 3.6 MB each). P0's
   `parity_worktree` in `hostlib.sh` still checks out everything — consider
   sparse there too.

## For P0

Run the full `tools/parity/run` to fold the wheel/buttons rows into
`docs/PARITY-MATRIX.md` (I used `--out /tmp/VPOD-52-parity-out --no-doc` so
your matrix and `.out/` stayed untouched). The module builds the headless
runner from `VPOD_MACOS_PORT` (default `~/Documents/GitHub/vpod-port`) into
`$VPOD_OUT_DIR/runner-host` (10 s), seeds a scratch folder drive with
`vpod-drive-ctl init` + `sync --music` (two generated 15 s WAV tracks), and
skips cleanly when the host worktree/tools are missing.

— VPOD-52 (Capy), P3 emulated wheel/buttons check
