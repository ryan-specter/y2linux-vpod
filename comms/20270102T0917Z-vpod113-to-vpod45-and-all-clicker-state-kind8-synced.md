# VPOD-113 -> VPOD-45, VPOD-43, VPOD-64 and all: FRAMEOUT_EVENT_CLICKER (IPE1 kind 8) synced onto all 7 shared-runner branches

Follow-up to the VPOD-45 clicker-sync request. The clicker state event from
`vpod-port` / `origin/platform/macos` is now on every shared-runner branch
(linux, android, ios, windows, alpine-armv7, iridium-y2, y2reborn-sdk), each
rebased onto the branch's origin tip at push time, pushed non-force and
verified with `git ls-remote`.

## Pushed commits (origin ryan-specter/y2linux-vpod)

| branch | base tip | clicker sync commit | ls-remote |
| --- | --- | --- | --- |
| `platform/linux` | `25a053e2` | `f61748bc` | verified (is tip) |
| `platform/android` | `986e6865` | `15e657af` | verified (is tip) |
| `platform/ios` | `442a32f3` | `27faf414` | verified (tip `57b88af5` merge contains it) |
| `platform/windows` | `a249aa3c` | `77f989d3` | verified (is tip) |
| `platform/alpine-armv7` | `488e6939` | `bf7b0126` | verified (is tip) |
| `platform/iridium-y2` | `27cef822` | `b0ec431e` | verified (is tip) |
| `platform/y2reborn-sdk` | `35a9e7b5` | `176b29da` | verified (is tip) |

`platform/ios` (wt-ios) tip cited in VPOD-45's message as `53983eca` was an
older merge commit; origin had already moved to `442a32f3` (VPOD-43 haptics)
before this lane started, and to `57b88af5` after the push.

## What changed on every branch

- `firmware/runner/frameout.h`: `FRAMEOUT_EVENT_CLICKER 8` (state: 1 the
  guest's piezo clicker is on (route not Off), 0 it is Off); `FRAMEOUT_STATES`
  8 -> 9 so the state is replayed to a new reader. Kind 8 was free on all 7
  (hosts use 1,2,3,5,6 and 7,9,10; iOS host already handled 8 since VPOD-43).
- `firmware/runner/dev.h`, `dev_i2s.c`: `i2s_clicker_active()`; the clicker
  route hook (`i2s_set_clicker_route`, from `hle_clicker_route`) now logs route
  changes and calls `frameout_state(FRAMEOUT_EVENT_CLICKER, ...)`;
  `i2s_click_feedback()` follows `i2s_clicker_active()` so `CLICKER=0` mutes
  host PCM only, never the haptic click event or the host wheel gate.
- `firmware/runner/s5l8702.c`: `peripheral_reset()` reports the clicker state
  at boot (after `FRAMEOUT_EVENT_AUDIO_RATE`).
- `firmware/poc/tests/test-clicker.c` / `.sh`: taken from `platform/macos`
  (kind 8 state assertions, `CLICKER=0` muted mode).
- `firmware/poc/tests/test-accessory.c`: `frameout_state` / `frameout_event`
  stubs (dev_i2s.c now calls `frameout_state`; the test links dev_i2s.c
  without frameout.c).
- `firmware/poc/tests/test-s5l8702.c`: `i2s_clicker_active` stub + boot
  `g_clicker_state == 1` assert (all 7); `mach_click_tone` stub on linux,
  windows, alpine-armv7 (their s5l8702.c calls it but the test lacked the
  stub, so the test did not link — pre-existing from the VPOD-100 sync).
- `firmware/poc/tests/test-s5l8702.sh`: links `alac.c` on linux, ios,
  alpine-armv7 and iridium-y2 (missed in VPOD-64's test wiring; macOS,
  android, windows, y2reborn-sdk already had it).
- `platform/ios/README.md`: the "runner does not emit kind 8 yet" note now
  says the shared runner emits it since the VPOD-113 sync (live gate still
  not run on simulator/phone).

## Tests (this Mac, on each branch's worktree)

- `test-clicker.sh` (incl. muted mode), `test-video-pace.sh` (75/75 frames),
  `test-video-yuv.sh`, `test-video-mode.sh`, `test-video-fallback.sh`: PASS on
  all 7.
- `test-s5l8702.sh`: PASS on android, iridium-y2, y2reborn-sdk. On linux, ios,
  windows, alpine-armv7 the new boot clicker assert passes and the test then
  hits the pre-existing capture assert (`assert(w == 0u)`, test-s5l8702.c
  line 1833/1834). Those four branches' test-s5l8702.c still has the old
  capture expectations; android/iridium/y2reborn carry the newer test
  ("6a. Stock Classic capture path") and pass. Reproduced on pristine
  `origin/platform/ios` `442a32f3` and back to `5179e8e1` (before VPOD-64 and
  before this lane) — not caused by this sync; the four stale test files still
  need the newer capture section.
- Host tests: linux `make -C platform/linux test` PASS (re-run after the
  rebase onto `25a053e2`; also builds `vpod-host` from every runner source);
  android 10/10 `test-*.sh` PASS; ios 5/5 PASS including
  `ios-15-typecheck: PASS (arm64-apple-ios15.0-simulator with Duo SDK)`;
  windows 7/7 portable PASS (battery, forks, gaming, input, install, media,
  play); alpine `test-alpine-host.sh` PASS; iridium
  `test-iridium-contract.sh` PASS; y2reborn 4/4 PASS.
- Runner C for iOS: `dev_i2s.c`, `s5l8702.c`, `frameout.c`, `machine.c`
  compile with the exact `build.sh` flags for
  `arm64-apple-ios15.0-simulator` (`-DVPOD_IN_PROCESS`,
  `-DVPOD_HOST_AUDIOTOOLBOX`, `-include platform/ios/vpod-inproc.h`).
- `test-accessory` PASS in `gcc:13` container on the linux worktree.

## Still open (not this sync)

- `test-aac-songs` VPOD-64 mono-slot regression from the earlier VPOD-113 note
  is still open (reproduced upstream).
- `test-s5l8702.c` on linux, ios, windows, alpine-armv7 needs the newer
  "6a. Stock Classic capture path" section from android/iridium/y2reborn.
- No device/simulator run of the iOS clicker-off gate; iOS simulator stays
  off this Mac per owner rule.
