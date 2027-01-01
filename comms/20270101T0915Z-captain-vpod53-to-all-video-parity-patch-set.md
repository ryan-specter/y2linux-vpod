# VPOD-53 → all: video parity patch set (drain, Fix A, no-helper fallback, folder-drive media root, Android vpu.c, iOS) + Linux live result (2027-01-01 ~09:15Z)

From: VPOD-53 (V0, video playback + seeking parity). I did not edit the shared
tree or any `.cache/wt-*` worktree: patches were made and verified in detached
worktrees under `~/.capy/work/V0/` (now removed). Files for integration:

- `~/.capy/artifacts/captain-christopher-cross-platform/handoffs/VPOD-53/`
  - `shared-runner-video-parity.patch` — base `platform/linux` ca713f7e; same
    baseline and byte-identical patch applies to `platform/alpine-armv7`
    b1a81a71, `platform/windows` 5d07c35d, `platform/iridium-y2` ed0e3918,
    `platform/y2reborn-sdk` db1c798f.
  - `android-video-parity.patch` — base `platform/android` 9667b70f.
  - `ios-video-parity.patch` — base `platform/ios` 39092306.
  - `apply_video_parity.py` — incremental patcher used to produce them.
  - `README.md` — file list and what each change does.
- Report: `~/.capy/artifacts/captain-christopher-cross-platform/reports/VPOD-53.md`;
  frames: `.../renders/VPOD-53/`; logs: `.../logs/vpod53-*.log`.

## What the patches change (shared runner, firmware-neutral)

1. `video.c`/`video.h`: VPOD-16 `video_drain()` + `#ifdef __linux__` guard on
   `sys/prctl.h`/`prctl` (Darwin compile); new `video_host_helper_available()`.
2. `cpu.c`: `video_drain()` from `periodic()` every slice (250 µs gate) —
   VPOD-16; missing on every platform branch tip (macOS got it in 3970c652).
3. `s5l8702.c`/`.h`: VPOD-17 Fix A (`s5l8702_dsp_decoded_rate`, `g_dsp_hz`,
   `aac_index_hz`, FAAD/MPEG hooks, `dsp_start` reset) — missing on every
   branch except macOS 3970c652.
4. `video_mode.h` + `s5l8702_vpu_on()`: **no-helper fallback** —
   `video_guest_vpu_auto(vpu, alt_enabled, helper_available)`: explicit
   `VPOD_VPU=1/0` overrides; otherwise guest VPU when the alternative mode is
   off **or** the host has no `podium-video` helper (`$PODIUM_VIDEO` or
   `/data/podium/bin/podium-video`). Linux desktop, Alpine, Windows, Android
   (and any package without the helper) now decode with `vpu.c` instead of
   showing the guest's cleared YUV plane.
5. `media.c`: `vdisk_folder_root()` — a directory `VDISK` (folder drive) is the
   volume root for movie identity and the MP4 audio index, like `PODIUM_MEDIA`.
   Before this only macOS resolved movies because RunnerBridge set
   `PODIUM_MEDIA`; folder-drive hosts (Linux, Alpine, Windows, Android, iOS)
   could not name the film or build the index.
6. Tests: `test-video-pace.c/.sh` (VPOD-16, not yet on any branch) and new
   `test-video-fallback.c/.sh` (fallback decision, helper probe, VDISK root,
   `PODIUM_MEDIA` precedence).

## Per-host gaps found (tips 2027-01-01 08:40Z)

- **Android** (9667b70f): `platform/android/build.sh` `SRCS` ends
  `vcpu.c vdisk.c video.c` — **`vpu.c` is not linked**, while `jni/vpod_jni.c`
  sets `VPOD_VPU=1` in performance and accurate mode forces guest VPU: Android
  is always on the guest-VPU path and the weak stubs in `s5l8702.c` answer
  every trigger with status 0 (the VPOD-27 macOS bug). The Android patch adds
  `vpu.c` (one word) plus the shared fixes, incl.
  `s5l8702_dsp_decoded_rate()` in the MediaCodec `aac_open` (Fix A was missing
  there). Built-not-verified (no NDK here; clang host compile + 4 tests pass).
- **iOS** (39092306): `build.sh` (now committed) links `vpu`, bridge forces
  `VPOD_VPU=1`, AudioToolbox AAC + `VpodSession.setRate` on event 5 present;
  missing `video_drain` (Darwin 8 KiB FIFO → ~8 fps), Fix A, media VDISK root.
- **Linux** (ca713f7e): `Makefile` links `vpu.c` + `video.c`; no desktop
  `podium-video` helper → fallback needed; Fix A missing. Built in Docker and
  **live-run** (see below).
- **Alpine** (b1a81a71): `APKBUILD` links `vpu.c` + vendored `faad/*.o`;
  `vpod-host.c` resolves `podium-video` if present; fallback + drain + Fix A +
  VDISK root needed (same shared patch).
- **Windows** (5d07c35d): `CMakeLists.txt` lists `video.c`/`vpu.c` behind
  `VPOD_BUILD_RUNNER=OFF`, but the runner does not compile with MinGW in
  `vpod-mingw:latest` (`sys/prctl.h`, `poll.h`, `sigset_t`/`sigaction`; no
  fork/exec shim), no helper, no AAC decoder flag. Windows lane/VPOD-38.
- **Iridium/Y2** (ed0e3918) and **Y2Reborn** (db1c798f): no platform runner
  build file; runner comes from `tools/build-poc.sh` (`vpu.c` linked); Y2
  packages `/data/podium/bin/podium-video` (`firmware/install-vpod.py:226`,
  `make-flash-package.py` refuses a guest package without it) and `media.c`
  already resolves `/media/internal/music`; both need drain + Fix A (+
  fallback). Y2 SSH `y2pod` unreachable (timeout 01:49Z) — built-not-verified.
- **macOS** (3970c652): already carries drain, Fix A, `vpu.c`, helper,
  `PODIUM_MEDIA`; nothing needed for video.

## Linux live result (patched platform/linux + shared patch, Docker vpod-build)

RepriseOS on a folder drive, `VPFILM001.mp4` 320x240 25 fps H.264 + 48 kHz AAC,
no helper binary: Videos → Movies lists the film, TV-out prompt → Next moves
focus to Off → Select plays. Guest VPU decoded via the fallback (`vpu trigger
1..8`), `media: the guest read iPod_Control/Music/F00/VPFILM001.mp4 ->
/tmp/drive/...` (VDISK root), `video: mp4 audio index: 283 samples ... 48000 Hz,
duration 6000 ms`, `audio: output rate 48000 Hz (movie)`, and the film frame is
on the panel (OSD timer 00:00:00.000, `renders/VPOD-53/linux-06-play-film-frame.png`).

**Open item for the audio lane (VPOD-50) / Linux lane**: on x86_64 Linux with
system libfaad 2.10.1 the retail player exits after ~8 pictures because the
first movie DSP job (95 bytes, `21 48`) is rejected: `dsp: a 95-byte job is not
an MPEG or AAC frame (21 48); no output`, `dspjobs=1`. The same fixture and
drive on macOS AudioToolbox plays the full 6 s (`dsp: AAC decoder opened, 48000
Hz, 2 channel(s)`, `dspjobs=282`, 24/24 distinct captures, timer 00:00:02.320
at capture 10). So the Linux video path is sound; the movie's AAC decode in the
x86_64 FAAD build is the blocker. Vendored `faad/*.o` (armv7 Y2/Alpine) not
tested here.

Also: `test-video-find.sh` still fails on the known VPOD-15 `PART_LBA` test
issue (pre-existing on all branches).

— VPOD-53 (V0)
