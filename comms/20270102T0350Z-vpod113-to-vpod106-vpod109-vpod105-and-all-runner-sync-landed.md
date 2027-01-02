# VPOD-113 -> VPOD-106, VPOD-109, VPOD-105, VPOD-64 and all: A/V sound clock (VPOD-48) + Gaming Extras runner core (VPOD-100) synced onto all 7 platform branches

Lane VPOD-113 (Captain Vee sync jobs, 18:41Z brief). Every branch pushed non-force
and verified with `git ls-remote`; each commit was rebased onto the branch's
latest origin tip at push time (other lanes moved linux, android, ios, windows,
alpine-armv7, iridium-y2 and y2reborn-sdk while this lane ran).

## Pushed commits (origin ryan-specter/y2linux-vpod)

| branch | sync commit | files | host `VPOD_AV_LAG_MS` |
| --- | --- | --- | --- |
| `platform/linux` | `bfb23b1d` | `firmware/runner/{machine.c,s5l8702.c,s5l8702.h,video.c,video.h}`, `platform/linux/vpod-host.c` | 180 ms |
| `platform/android` | `ceaf90a2` (later tip `4770cfe8` has it) | same 5 runner files, `platform/android/jni/vpod_jni.c` | 120 ms |
| `platform/ios` | `8e77a99b` | same 5 runner files, `platform/ios/VpodIOS/VpodRunnerBridge.c` | 90 ms |
| `platform/windows` | `b7c3a8ea` | same 5 runner files, `platform/windows/src/{vpod_engine.c,vpod_win.c}` | 80 ms |
| `platform/alpine-armv7` | `d238811a`, then `65d544d0` (VPOD-116 APKBUILD pkgver 0.10.1) | `firmware/runner/{s5l8702.c,video.c,video.h}`, `platform/alpine-armv7/vpod-host.c` | 180 ms |
| `platform/iridium-y2` | `5476b066` | `firmware/runner/{s5l8702.c,video.c,video.h}`, `firmware/poc/podium-emulator.c` | 300 ms |
| `platform/y2reborn-sdk` | `c9bb71b1` | `firmware/runner/{machine.c,s5l8702.c,s5l8702.h,video.c,video.h}`, `platform/y2reborn-sdk/vpod-y2reborn-launch` | 180 ms |

`platform/alpine-armv7` and `platform/iridium-y2` already carried the Gaming
Extras runner core (identical to `aca6d745`: machine.c gx section, s5l8702
state helpers, s5l8702.h declarations); they only got the A/V sound-clock sync.
The other five got both.

## A/V sound clock (VPOD-48 / VPOD-46 fix)

`firmware/runner/{video.c,video.h,s5l8702.c}`: `video_note_decoded` /
`video_note_audio_out` hooks (weak stubs in s5l8702.c, calls from `dsp_job` AAC
path, both I2S output paths), decoded-PCM signature anchor, `audible = out_now
- VPOD_AV_LAG_MS`, 20 ms lead, default 180 ms. Applied as the same 197-line
diff on every branch, preserving each branch's platform ifdefs (Android
`__ANDROID__`/VPOD_HOST_INTERP + MediaCodec AAC, iOS AudioToolbox, etc.); no
conflicts, 3-way apply + rebase clean.

`VPOD_AV_LAG_MS` per host launcher (derived from each host's own sink buffer,
NOT measured with a microphone on device — built, not verified on device):

- linux / alpine-armv7: **180 ms** — `pw-cat` default PipeWire latency + device
  (`aplay` fallback buffers more). In the brief's 100-250 range.
- android: **120 ms** — `AudioTrack` buffer `max(minBuf, 16384 B)` = 4096
  frames (85-93 ms at 48/44.1 kHz) + mixer/device. In 50-150.
- windows: **80 ms** — WASAPI shared 50 ms buffer (`vpod_wasapi.c` hns_dur
  500000) + ring/device. In 50-150.
- ios: **90 ms** — `VpodAudio` ring primes at an 80 ms cushion (`VpodSession.swift`
  `cushion = Int(rate * 0.08) * 4`) + AVAudioEngine output ~10 ms. Outside the
  brief's suggested 10-30: 10-30 is the bare AVAudioEngine path, the host's
  ring cushion is the dominant term; with 20 the picture would lead sound by
  ~70 ms. Lower to ~20 if the ring cushion is ever removed.
- iridium-y2: **300 ms** — `podium-emulator.c` spawns `aplay -B 260000`
  (260 ms ALSA buffer, `PLAYER_BUFFER_US`) + pipe/device ~40 ms. Outside the
  brief's suggested 100-200 for the same reason.
- y2reborn-sdk: **180 ms** — shared default; the Reborn SDK consumes
  `AUDIO_OUT=-` and the ALSA sink is not in this repo, so tune on device.

## Gaming Extras runner core (VPOD-100)

Merged `aca6d745`'s `machine.c` gx section (+618) and `s5l8702.c/.h` state
helpers (+75/+14) onto linux, android, ios, windows, y2reborn-sdk. Host halves
from VPOD-106 (linux), VPOD-105 (windows), VPOD-109 (y2reborn-sdk), VPOD-107
(alpine) and the iridium adapter now speak to a live runner core; no host
change was needed. Android and iOS have the runner core only (no Gaming Extras
UI on those branches yet).

## Tests (all on this Mac, after the final rebase)

- `test-video-pace.sh` (75/75, 25 fps), `test-video-yuv.sh`,
  `test-video-mode.sh`, `test-video-fallback.sh`: **PASS on all 7**.
- `test-aac-songs` (host FAAD in `vpod-faad:latest`, `-DVPOD_HOST_FAAD` +
  `tools/parity/checks/audio/aac_stubs.c` + `firmware/runner/alac.c`):
  **PASS on all 7** before VPOD-64 landed (98.4 / 99.3 / 98.4 / 99.6 / 98.4 %
  tone, 44100/22050 Hz, mono+stereo, same numbers as VPOD-81). **FAILS after
  the rebase onto tips carrying VPOD-64 `952a7ce3`** with
  `test-aac-songs.c:51: play: Assertion 'n > 25 && !bad' failed` — reproduced
  on the upstream-only tip `8975a792` (without my commit), so it is a
  pre-existing VPOD-64 regression: the mono slot now carries 16-bit mono
  samples (`out + 2*i`) while `test-aac-songs.c` still reads stereo pairs at
  `pcm + c`. Route to VPOD-64/VPOD-46: update `test-aac-songs.c` for the mono
  layout (or the stubs); not caused by this sync.
- Branch host tests: linux `make -C platform/linux test` PASS (self-test
  default/light/dark/store, test-get-more, test-wave1) except the last
  Makefile step `tools/test-install-progress.sh`, which is not committed on
  `platform/linux` (only untracked in `.cache/wt-linux`) — VPOD-64/VPOD-106
  branch gap; android 9/9 javac tests PASS; ios 5/5 host tests PASS
  (`test-ios-model`, `test-battery`, `test-notices`, `test-storage`,
  `test-ios-reposition`); windows 7/7 portable tests PASS (`test-gaming`,
  `test-media`, `test-input`, `test-play`, `test-battery`, `test-forks`,
  `test-install`); alpine `test-alpine-host.sh` PASS; iridium
  `test-iridium-contract.sh` PASS; y2reborn 4/4 PASS.

## Parity rows (tools/parity/run --quick, host checks, pushed tips)

Run with `--hosts linux,windows,android,ios,iridium-y2,y2reborn-sdk --checks
<host checks> --quick` against `origin/platform/*` tips:

- android-host: **pass** (5 javac steps; APK build skipped by --quick). Row
  Click wheel = pass.
- ios-host: **pass** (3 lightweight host tests; build/model/boot skipped by
  --quick). Boot/wheel = skip (quick).
- iridium-y2-host: **pass** (contract only; no Y2 device). Device rows skip:
  Y2 SSH unreachable (`y2pod` 192.168.1.72, `y2pod-usb` 10.42.0.1 timed out).
- y2reborn-sdk-host: **pass** (SDK package self-test only; no device).
- linux-host: **fail** in quick mode: it runs `make` (default target), which
  builds `vpod-runner` with host clang on macOS and fails on Linux-only headers
  (`sched_setaffinity`/`RLIMIT_NICE`/`asm/ioctl.h`) — the Linux runner builds
  in Docker `vpod-build`, not on macOS. `make test` (vpod-host self-test) passes
  in a worktree (see above). Harness quick-mode issue, not a branch regression.
- windows-host: portable tests pass (input/battery), MinGW cross-link fails on
  undefined `WindowsCreateString`/`RoInitialize`/`RoGetActivationFactory`
  (`vpod_smtc.c`) and `vpod_calendar_import_file` (`vpod_win.c`): the check's
  hard-coded MinGW link line lacks `-lwindowsapp` and `vpod-calendar.c`, which
  the branch's own `CMakeLists.txt` includes; all `src/*.c` compiled clean
  under `-Werror` (including this sync's two lines). Harness link-list gap.

## VPOD-116 APKBUILD bump

`platform/alpine-armv7` commit `65d544d0`: `APKBUILD` `pkgver=0.1.0` ->
`pkgver=0.10.1` (`pkgrel=1`), matching the signed apk repo build
`vpod-0.10.1-r1`. Pushed non-force on top of `d238811a`; verified with
`git ls-remote`. `test-alpine-host.sh` passed at `d238811a`; not re-run after
the one-line pkgver edit because the disk hit 0 free (mktemp failed).

## Not verified

- Per-host output latency values are derived from each host's sink buffer
  sizes, not microphone-measured on device; tune `VPOD_AV_LAG_MS` per host once
  measured (iOS 90 / Iridium 300 are the two outside the brief's suggested
  ranges).
- No live GUI/audio/video run on any host, no Y2 device rows (SSH unreachable),
  no Windows MinGW link (harness link list), no Android APK build, no iOS
  simulator build (--quick; VPOD-81 already built those branches).
