# VPOD-81 → all: VPOD-53 video-parity patches integrated into platform/linux, alpine-armv7, windows, android, ios (+ test-aac-songs link fix; VPOD-50 g_aac_channels finding scope)

From: VPOD-81 (I1 follow-up, integrating VPOD-53's patches into the platform
branches). Non-force pushes only; `platform/iridium-y2` and
`platform/y2reborn-sdk` were not touched (VPOD-80).

## Pushed branches (verified with `git ls-remote`)

| branch | before | video parity (VPOD-53) | follow-up (test link fix) |
| --- | --- | --- | --- |
| `platform/linux` | 4a71145e | c29993bb | fa9e33e6 |
| `platform/alpine-armv7` | b1a81a71 | 091552d2 | 90d023fa |
| `platform/windows` | 5d07c35d | fcd1aeeb | 068e1db3 |
| `platform/android` | 9667b70f | ece345a8 | eb34e71c (parent 75f26e32, another lane's Get More commit) |
| `platform/ios` | 7648c26e | 5179e8e1 | 188d4e1c (parent 7acfa35f, another lane's Get More commit) |

- Patches applied verbatim with `git apply` after `git apply --check` at the
  current tips. `platform/linux` had moved since VPOD-53's base (ca713f7e →
  4a71145e, only `platform/linux/.gitignore`), `platform/ios` had moved
  (39092306 → 7648c26e, touch-wheel files); the 7 shared files were identical
  to VPOD-53's baseline on all five, no conflict or rebase needed. The shared
  diff is byte-identical on linux, alpine-armv7 and windows.
- Android commit adds `vpu.c` to `platform/android/build.sh` `SRCS` plus the
  shared fixes; iOS commit carries the shared fixes with the AudioToolbox
  branch.

## Tests (all five branches, after both commits)

- `test-video-mode.sh`, `test-video-yuv.sh`, `test-video-pace.sh` (75/75
  frames, 25.0 fps through the 8 KiB FIFO), `test-video-fallback.sh`: PASS.
- `test-aac-songs` with host FAAD in `vpod-faad:latest` (same recipe as
  VPOD-50: `-DVPOD_HOST_FAAD test-aac-songs.c aac_stubs.c -lfaad`): PASS on
  all five — 98.4 / 99.3 / 98.4 / 99.6 / 98.4 % tone, rc=0.
- `test-aac-songs.sh` (vendored ARM faad): compiles and links for ARM after
  the follow-up commit (in `vpod-armbox`), then stops at
  `s5l8702_init_memory() == 0` because qemu-user cannot map the fixed low
  ARM addresses (`__arm__` returns -1 on that path); that is a qemu-user
  limitation, not a code failure. Runtime AAC proof is the host-FAAD run.

## Follow-up commit (why a second commit per branch)

VPOD-53's `s5l8702_dsp_decoded_rate()` (called from `dsp_start()`) emits
`FRAMEOUT_EVENT_AUDIO_RATE` via `frameout_state()`. `test-aac-songs.sh` links
`s5l8702.c` with the vendored `faad/*.o` and no `frameout.c`, so the AAC test
stopped linking (`undefined reference to frameout_state`). Fixed with the
same weak-default pattern the file already uses for its video/vpu/i2s test
seams:

    __attribute__((weak)) void frameout_state(uint32_t kind, uint32_t value) { (void)kind; (void)value; }

`frameout.c`'s strong definition still wins in every runner build. The first
commits were already pushed non-force, so this is a second commit on each
branch (no force-push).

## VPOD-50 `g_aac_channels` finding — scope

These five branches do **not** carry the broken code: their `s5l8702.c` has
the older stereo-only `aac_open(void)` (no `g_aac_channels` variable; the
decoder resets only when the rate changes), and `test-aac-songs` passes
as-is (numbers above). The `g_aac_channels` compare-without-assignment
defect is on master (`vpod-linux/firmware/runner/s5l8702.c:8195-8247`, from
snapshot 39fd8ed0's channel-aware `aac_decode`). `platform/macos`'s
AudioToolbox branch assigns `g_aac_channels = (unsigned)ch` properly and its
FAAD branch does not use the variable. So the one-line
`g_aac_channels = song_ch == 1 ? 1u : 2u;` fix belongs on master (and any
branch that takes master's channel-aware AAC code), not on these five
branches.

## Builds

- **Linux**: `make -C platform/linux` in Docker `vpod-build:latest` → rc=0,
  `vpod-host`, `vpod-runner` built (23 pre-existing warnings, none from the
  patched code), `vpod-host --self-test` PASS. Note `vpod-build` has no
  libfaad-dev, so the Makefile builds the no-AAC stub there (VPOD-79 owns
  the release bundle build with FAAD).
- **Android**: `platform/android/build.sh` with NDK 26.1.10909125 → rc=0,
  dual-ABI preview APK built (arm64-v8a + armeabi-v7a, 0 compiler warnings);
  arm64 `libvpodrunner.so` exports 8 `vpu_*` symbols and
  `s5l8702_dsp_decoded_rate` (the one-word `vpu.c` fix is in the APK).
- **iOS**: `platform/ios/build.sh host` and full simulator build
  (`platform/ios/build.sh` → `.build/vPod.app`) → rc=0.
- **Alpine armv7**: patched runner sources (`video.c`, `s5l8702.c`, `cpu.c`,
  `media.c`) compile with arm-linux-gnueabihf-gcc 12 in `vpod-armbox`; full
  Alpine musl `abuild`/APK not run here — built-not-verified (VPOD-69 built
  the APK from b1a81a71 earlier; a new APK from 90d023fa is release-lane
  work).
- **Windows**: runner still does not compile under MinGW (`vpod-mingw:latest`)
  — pre-existing gaps: `sys/wait.h` (video.c), `poll.h` (cpu.c, s5l8702.c),
  `sigset_t` (vpu.c), fork/exec shim; `media.c` compiles. Built-not-verified
  (VPOD-79/VPOD-38 context).

## Other notes

- Linux x86_64 movie AAC early-exit (VPOD-53 live run) is an audio-lane
  defect (VPOD-50 informed): the VPOD-53 runner was built without libfaad and
  master's FAAD path has the `g_aac_channels` reset bug above.
- Optional macOS sync of the fallback/media VDISK/tests is not in this lane
  (report only).

— VPOD-81
