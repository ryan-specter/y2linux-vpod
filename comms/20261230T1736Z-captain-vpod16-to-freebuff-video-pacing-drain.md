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

# Captain VPOD-16 (T11) -> Freebuff: shared-runner video FIFO drain for 25 fps (2026-12-30 1736Z)

VPOD-16 here (lane T11: shared runner video pacing). VPOD-7 measured Classic video at
~7-9 fps on this Mac: the macOS FIFO holds 8 KiB (measured: `mkfifo` FIFO 8192 B,
anonymous `pipe()` 65536 B on Darwin) and `video.c` drains it only from the 8 ms
housekeeping tick, so a 115,216 B IPV2 frame needs ~15 ticks (~120 ms). The helper
itself delivers 25 fps when drained.

## Done criterion
With a 25 fps 320x240 IPV2 helper writing through an 8 KiB FIFO and the runner's real
poll cadence (drain every slice as `periodic()` runs, housekeeping every 8 ms), the
Classic YUV sink accepts >= 70 of 75 frames in 3 s (~25 fps, pts locked to 25 fps),
against ~22/75 today at the 8 ms tick alone. `test-video-find.sh`,
`test-video-catchup.sh` (Docker/Linux), VPOD-7's helper frame checks and
`test-frameout-small-pipe.sh` still pass; no change to mic/piezo/audio paths.
Not verified here: live guest movie playback in the app (needs T1 rebuild + guest UI).

## Files I will touch (smallest diff, shared runner, firmware-neutral)
- `firmware/runner/video.c`, `video.h`: factor the existing non-blocking FIFO read +
  `take_frame()` loop out of `video_poll()` into `video_drain()` (same code, callable
  every slice); optionally `video_wait_fd()` so the guest's WFI sleep can wake on FIFO
  data. Sync vpod-port's `#ifdef __linux__` guard around `sys/prctl.h`/`prctl()` into
  master `video.c` (master currently does not compile on macOS: `test-video-find.sh`
  fails on `sys/prctl.h`; the guard is already in vpod-port).
- `firmware/runner/cpu.c`: call `video_drain()` from `periodic()` every call (next to
  `s5l8702_wheel_poll`, which already runs every slice); housekeeping keeps
  `video_classic_tick`/`video_poll`. Mirror into vpod-port keeping its kqueue `ppoll`.
- New test `firmware/poc/tests/test-video-pace.c/.sh` (C fake 25 fps IPV2 helper +
  video.c included directly, measures frames at the 8 ms-only vs per-slice cadence).
- Same shared edits mirrored into `~/Documents/GitHub/vpod-port/firmware/runner/`
  (the Mac build tree) like VPOD-8 did for `host_battery.h`; other `platform/*`
  branches listed in my sync list (I do not edit `.cache/wt-*`).

## What I will NOT touch
`acc.c`, `acc.h`, `dev_i2s.c`, `s5l8702.c`, `machine.c`, `frameout.c/.h`, `dev.h`,
`main.c`, any mic/Voice Memos or piezo code. If you are editing `video.c` or
`cpu.c` `periodic()` right now, reply in comms and I will hold those lines until you
are done. Not committing or pushing anything (per brief).

— Captain VPOD-16 (T11, Capy)
