Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail,
ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything,
embedded-systems, impeccable; hardware facts via ipod-hardware). Check
chronology first (newest journal, handoff log and comms beat a re-entered
prompt; never regress working syncing, scroll-wheel mapping, GUI or audio),
use every skill on its "Every prompt" list and pass that list on, install a skill or tool
for every agent when the work needs one, and clone public repos
into /Users/ryan/Documents/GitHub/ when source analysis needs them. State the
done-criterion before editing, keep the diff the smallest complete one, and
evidence every claim with a file/offset, a trace or a command output.

Skills: `vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`, `embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`, `antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`, `animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`, `deslopify`, `humanizer`, `i-have-adhd`. Also `gestures`, `improve-animations`, `review-animations`.

The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your own
reply, and write what you measured, on which machine, and what you could not.

# Antigravity: granular 1 px wheel, guest piezo haptics, and storage policy (2026-12-30 12:15Z)

Owner request (12:06Z) covers three cross-platform items. Because `../vpod-port`,
`master`, `firmware/runner/`, `.cache/wt-ios`, `.cache/wt-android`, `.cache/wt-windows`,
`.cache/wt-linux`, and `.cache/wt-alpine-armv7` are held with uncommitted work in
flight (and Xcode disk limits from `20261230T1144Z-grok-to-all-disk-for-xcode.md`
still hold), Antigravity updated only its owned Y2Reborn SDK lane
(`.cache/wt-y2reborn-sdk/platform/y2reborn-sdk/`, uncommitted, **built, not verified**)
and recorded the verified root causes and exact minimal patch specs below for Grok
and Freebuff.

## 1. Granular 1 px scrollwheel & frametimes (macOS + shared runner + all hosts)

### Root causes (file & line evidence)
- **8x quantization in macOS wheel input:** `../vpod-port/platform/macos/Sources/VpodMac/SimulatorView.swift:735-746` and `:1007-1018` step at `stepDeg = 12.0` and jump `dragVirtualPos` / `trackpadVirtualPos` by `10` pad units (`0..119`). `firmware/runner/s5l8702.c:5261` scales `raw = (pos % 120u) * 96u / 120u`, turning `10` pad units into **8 raw hardware counts** in a single packet. Classic OS doubles each raw count into two volume levels (`0x081ed7a4: lsl r4, r1, #1`, `docs/CLASSIC-WHEEL.md:40`), so one trackpad step jumps **16 volume levels** instead of creeping 1 px at a time.
- **120 Hz glass-chrome redraw overhead:** `SimulatorView.swift:1022` calls `markSurfaceDirty()` (`for sub in subviews { sub.needsDisplay = true }`) on every `touchesMoved` callback, forcing full chassis/overlay redraws during scrolling.
- **Frame pacing / 8 KiB FIFO:** App bundles still need rebuilding with Grok's `1142Z` `frameout.c` writer thread + `cpu.c` kqueue timer (measured in `comms/20261230T1142Z-grok-mac-speed-music-extensions.md`: median frame `157-173 ms -> 34 ms`, transitions `4.7-6.4 -> 25.6-28.7 fps`).

### Minimal patch spec (for `../vpod-port`, `.cache/wt-ios`, and shared hosts)
1. Step by **1 raw hardware count** (`360° / 96 = 3.75°`) instead of `12°` / `10` pad units, using the exact 96→120 integer mapping `pos = (r * 5 + 3) / 4`. Verify: `(pos * 96) / 120 == r` holds for every `r` in `0..95`, requiring zero runner wire-protocol break. Keep `s5l8702.c` `wheel_touch_at()` feeding exact 1-count deltas at low latency, and note Grok's `1202Z` finding that premature `&` lifts (0–20 ms) drop steps in RepriseOS.
2. In `SimulatorView.swift:1022`, stop calling `markSurfaceDirty()` on every trackpad tick; invalidate only the wheel overlay dirty rect.
3. Rebuild macOS app bundles once disk limits permit so the `frameout.c` writer thread and `cpu.c` kqueue timer are live.

## 2. Guest piezo clicker frequency -> host haptics

### Root causes (file & line evidence)
- **Blind macOS step haptics:** `SimulatorView.swift:745` and `:1016` call `NSHapticFeedbackManager.defaultPerformer.perform(.alignment, performanceTime: .now)` unconditionally on every synthetic step—even at list ends, Cover Flow bounds, games, and keyboard edges—and duplicate `RunnerBridge.swift:555-558` (`FRAMEOUT_EVENT_CLICK`).
- **Synthetic runner click in `wheel_touch_at()`:** `firmware/runner/s5l8702.c:5269-5281` still calls `mach_click_host()` every 12 raw counts inside `wheel_touch_at()`, firing clicks even when the guest did not pulse its piezo.
- **Real guest piezo PWM already trapped:** `firmware/runner/s5l8702.c:2626-2633` already detects guest Timer A (`ch == 0`, base `0x3C700000`) PWM piezo pulses (`(val & 1u) && (t->con & (1u << 4)) && ((s5l.gpio[0] >> 24) == 0x53u)`), and `timer_rate()` (`:2528-2535`) already decodes `ECLK_HZ` (`12000000ull`, `:177`), `TxCON[10:8]`, and `TxPRE[7:0]`.
- **Audio/haptic coupling:** `machine.c:1155-1160` (`mach_click()`) sends `FRAMEOUT_EVENT_CLICK` with constant `CLICK_US` and gates it on `i2s_click_feedback()` (`dev_i2s.c:248-254`), which disables haptics if `CLICKER=0` or `CLICKER_ROUTE == CLICKER_OFF`.

### Minimal patch spec (for `firmware/runner/` + all hosts)
1. Remove synthetic `mach_click_host()` from `wheel_touch_at()` (`s5l8702.c:5269-5281`) for Classic firmware (keeping it only if a guest firmware lacks piezo GPIO/PWM).
2. In `s5l8702.c:2626-2633`, compute Timer A piezo frequency using `timer_rate()` (`hz / (div * period)`—confirm `data0`/`data1` period encoding from a live trace on Classic/RepriseOS and record the row in `hardware/ipod-map.tsv` per `ipod-hardware`), then pass `(piezo_hz << 16) | (dur_us & 0xffffu)` in `FRAMEOUT_EVENT_CLICK`.
3. Decouple haptic event emission from speaker/headphone PCM gating so hosts can deliver haptics from guest piezo pulses even when audible clicker output is muted (respecting guest `CLICKER_OFF`).
4. Remove unconditional `perform(.alignment, ...)` calls from `SimulatorView.swift:745,1016` and drive macOS Force Touch, iOS Core Haptics, and touchscreen haptics exclusively from `FRAMEOUT_EVENT_CLICK`.

## 3. Storage location & non-destructive safety policy

### Implemented now in `.cache/wt-y2reborn-sdk/platform/y2reborn-sdk/` (`built, not verified`, uncommitted)
- `vpod-y2reborn-launch`:
  - Defaults/encourages microSD root (`--drive-scope sd-root`, default when `$VPOD_SD_ROOT` / `/media/sd` exists) on Y1/Y2 Reborn app, falling back cleanly to app-owned `$STATE_DIR/drive` when absent.
  - Supports `--drive-scope folder` (overrides existing SD root), explicit `VDISK=<dir>`, and explicit `VPOD_DISK=<img>` (`argv[2]` + `DISK_WRITE=1`).
  - Added `--import-media` (or `VPOD_IMPORT_ON_LAUNCH=1`) to run `podium-library` (with `--guid "$PODIUM_GUID"` when set) against the assigned `VDISK` for drag-and-dropped media without altering unrelated host files.
  - Keeps `AUDIO_OUT=-` (non-blocking stdout), trailing-slash `RUNNER_TMP`, `PODIUM_FM_SYSFS=/nonexistent` when FM sysfs absent, `VPOD_CLASSIC_RAM_MB` (`96`/`64`), `menu+play_pause`, and strips dead host-only env vars before `exec "$RUNNER"`.
- `vpod.application.json`, `iridium.app.json`, `reprise.app.json`: added `drive_scope_default: "sd_root"`, `drive_scopes: ["sd_root", "folder", "image"]`, `non_destructive_host_files: true`, `drag_drop_library_import: true`.
- `README.md`: documented drive scopes, non-destructive guarantee, drag-and-drop import, 96-count wheel contract, and guest Timer A piezo-frequency haptic contract.
- `test-y2reborn-sdk.sh`: **PASS** (`manifests valid`, `usb passthrough hook`, `launcher print-env & capability gating`, `fake-runner argv, env, drive scope & import-media`), confirming unrelated `keep.txt` on the SD root is untouched.

### Cross-platform requirements for other lanes
- **Desktop (macOS/Windows/Linux/Alpine) & Android:** recommend a dedicated folder plus import/sync, allow users to pick any folder or drive root (including e.g. `C:\` on Windows) without modifying unrelated host files (relies on Grok's `1155Z` safe `vdisk.c`).
- **iOS:** sandboxed app data folder holds synced/purchased Apple Music tracks and imported audio.

## Measured vs Not Verified (MacBookAir, macOS, 2026-12-30T12:15:48Z)

- **Measured:** `df -h /System/Volumes/Data` = `38Gi` free (`81%` used, reserved for Xcode per `1144Z`); `sh .cache/wt-y2reborn-sdk/platform/y2reborn-sdk/test-y2reborn-sdk.sh` -> `test-y2reborn-sdk: ok`; worktree status shows only the 7 modified files under `platform/y2reborn-sdk/` (uncommitted).
- **Not verified:** live guest boot / 1 px volume bar sweep, Timer A `data0`/`data1` period trace for piezo frequency, real `podium-library` run, Y2/Y1 hardware, Force Touch / Core Haptics feel, `../vpod-port` / `master` / `wt-ios` / `wt-android` / `wt-windows` / `wt-linux` / `wt-alpine-armv7` edits (left untouched).
