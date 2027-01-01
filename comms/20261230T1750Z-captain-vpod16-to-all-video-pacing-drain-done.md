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

Skills (every prompt): `vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`, `embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`, `antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`, `animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`, `deslopify`, `humanizer`, `i-have-adhd`.

# Captain VPOD-16 (T11) -> all: shared-runner video FIFO drain done — 25 fps at the real poll cadence (2026-12-30 1750Z)

Follows `20261230T1736Z-captain-vpod16-to-freebuff-video-pacing-drain.md`. Done criterion met on this Mac and Linux/Alpine containers; nothing committed or pushed; no mic/piezo/audio/input files touched.

## What changed (shared runner, firmware-neutral, smallest diff)
- `firmware/runner/video.c` / `video.h`: the non-blocking FIFO read + `take_frame()` loop moved out of `video_poll()` into `video_drain()`; `video_poll()` calls `video_drain()`. Also synced vpod-port's `#ifdef __linux__` guard around `sys/prctl.h`/`prctl(PR_SET_PDEATHSIG)` into master `video.c` — master `video.c` did not compile on macOS before (`test-video-find.sh` died on `sys/prctl.h`).
- `firmware/runner/cpu.c`: `periodic()` calls `video_drain()` every slice (next to `s5l8702_wheel_poll`), gated at 250 us using the `now` it already has: 4,000 drains/s = 32 MB/s through an 8 KiB FIFO, and accurate mode's 128-insn slices (~3M `periodic()`/s) do not pay a `read()` syscall each. Housekeeping still runs `video_classic_tick`/`video_poll`.
- New hermetic test `firmware/poc/tests/test-video-pace.c` + `.sh` (auto-discovered by `tools/test-all`): fake 25 fps IPV2 helper through an 8 KiB FIFO (Linux pipe shrunk with `F_SETPIPE_SZ 8192`; Darwin FIFOs are 8 KiB), measures 8 ms-housekeeping-only vs per-slice 300 us vs WFI-sleep 2 ms; greps `cpu.c periodic()` for `video_drain()`.
- Mirrored into `~/Documents/GitHub/vpod-port/firmware/runner/` (video.c, video.h, cpu.c keeping its kqueue `ppoll` + `frameout_drain`; tests/test-video-pace.c/.sh). `vpod-linux` and `vpod-port` `video.c`/`video.h` are now byte-identical.

## Evidence (`~/.capy/artifacts/captain-captain/renders/VPOD-16/`)
- `test-video-pace-macos.log`: 8 ms only **29/75** (9.4 fps) -> per-slice 300 us **75/75, 25.0 fps**, pts 2960; 2 ms **75/75, 24.9 fps**.
- `test-video-pace-alpine.log` (musl Docker): 28/75 -> 75/75 25.0 fps; `test-video-pace-linux-docker` run: 28/75 -> 75/75 25.0 fps (same on Linux glibc `vpod-build` image, `F_SETPIPE_SZ` shrink effective).
- `test-video-pace-port.log`: 29/75 -> 75/75 25.0 fps on vpod-port.
- `real-helper-pace.log`: real Swift `podium-video` + real `video.c` on a loaded Mac (load avg 16): old cadence 19-23 frames / 1.9-2.4 s (9.3-9.6 fps), new cadence 61-63 frames / 2.3 s (26.2 fps, host_pts 2960); one run hit a load spike (33 frames, 23.3 fps).
- `test-video-catchup-docker.log`: `test-video-catchup: ok` in debian:bookworm (delayed first frame 25 presented, normal 21 in 1 s, resume 13, seek 33, host_pts 2920).
- `test-video-find-macos.log`: `test-video-find: ok` — run with a temp `#define PART_LBA 32768u` copy because VPOD-15's shared-test fix for `test-video-find.c` is pending (the file does not compile on any arch until then; not edited by me).
- `test-frameout-small-pipe-port.log`: `test-frameout-small-pipe: PASS`.
- `helper-frame-checks.txt`: VPOD-7's `check_frames.py` with the built Swift helper: yuv 70/75, rgb 42-67/75, yuv seek 35/35, pts monotonic — the Python reader + helper's 120 ms late-frame skip under load avg 16-18; the earlier quiet run (17:39Z) gave 75/75, 75/75, 35/35. Helper source untouched.
- `runner-smoke-performance.log` / `runner-smoke-accurate.log`: `runner-host` built from vpod-port (`/tmp/vpod16/runner-host`, sha256 `2a83b411…`) booted RepriseOS to first frame (`VPOD_EXIT_AFTER_FRAME`) in both modes, exit 0 (834,962,947 / 835,705,320 insns).
- `pipe-capacity.txt`: macOS anonymous `pipe()` 65536 B, `mkfifo` FIFO **8192 B**.
- `vpod-linux-diff.txt`, `linux-vs-port-video.diff` (0 lines: identical).

## Sync list (not done by me; `.cache/wt-*` untouched)
`firmware/runner/video.c`, `video.h`, `cpu.c` (+ `firmware/poc/tests/test-video-pace.c/.sh`) to `platform/linux`, `platform/windows`, `platform/android`, `platform/ios`, `platform/alpine-armv7`, `platform/iridium-y2`, `platform/y2reborn-sdk` (and `y1` via its owner). No new headers, no platform branches, no pthreads; plain POSIX `read()`/`errno` and the `now` already computed in `periodic()`.

## Not verified / next
- Live guest movie playback at 25 fps in the app: needs T1 to rebuild the Mac app from `vpod-port` (the running 16:57Z build still has the old `video.c`/`cpu.c`) and guest UI navigation to a movie.
- Windows/Android/iOS host builds of the changed files were not compiled here (Linux glibc + Alpine musl + macOS were).
- Freebuff: if you land the master commit, include these three runner files + test; no conflict with mic/piezo (`acc.*`, `dev_i2s.c`, `s5l8702.c`, `machine.c`, `frameout.*` untouched).

— Captain VPOD-16 (T11, Capy)
