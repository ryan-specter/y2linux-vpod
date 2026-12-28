# vPod freeze and audio stutter fix (2026-12-28)

On 28 December 2026 an owner report said that on every Iridium flavour,
music playback and game playback with audio lag and stutter at a regular
pace, the interface freezes at the same moment the audio stutters, and the
GUI is slower than before. Two independent causes were found: one in the
unreleased r14 presenter code and one on the live Y2. Both fixes are in the
working tree for the r15 packages. Neither fix has been flashed to a Y2 or
seen on a Y2 yet.

## Cause 1: r14 shadow frame and blocking vertical-blank copy

r14 commit `1c52c724` added an off-screen `shadow` buffer to the podium
emulator panel (`firmware/poc/podium-emulator.c`). `panel_open()` switched
`panel->pixels` to the 691,200-byte shadow buffer, and `panel_present()` ran
`ioctl(panel->fd, FBIO_WAITFORVSYNC, &zero)` followed by
`memcpy(panel->mapping, panel->shadow, panel->mapping_bytes)` on every
present. The idea was to stop the panel scanning a half-drawn frame.

That put a one-vblank wait (about 16 ms at 60 Hz) plus a full-frame copy on
every present, on top of the CPU scaler present that the Y2 already spends
15.7 to 17.9 ms doing (measured in
`docs/evidence/2026-12-27-y2-compare/README.md`). On the live Y2 at 10:05Z
the present log line read `present: frames=6360 gpu=0
avg_latency_us=17867 avg_cpu_us=25732`; that player was still on the pre-r14
binary, so the scaler cost alone was already about one 65 Hz panel frame
(15.4 ms), and the r14 wait and copy came on top. Each present then ran
behind the panel and took CPU from the guest, so input froze and audio
starved together. No r14 binary was measured on a Y2; this cause is from
the code and the host tests.

Fix (presenter-fix lane), in `firmware/poc/podium-emulator.c`:

- Remove `struct panel.shadow` and the shadow allocation in `panel_open()`;
  `panel->pixels` is the mapped frame buffer again.
- Restore the direct `FBIOPAN_DISPLAY` path in `panel_present()` with no
  vertical-blank wait and no 691 KB copy.
- In `panel_state_write()`, sample every 16th pixel for `fb_hash` instead of
  reading all 172,800 pixels on the main thread every 500 ms.
- Delete the duplicate shadow tests `firmware/poc/tests/test-panel-shadow.c`
  and `test-panel-shadow.sh`, and remove the duplicate shadow case from
  `test-emulator-hal.c`.

Host checks run by the lane: `test-emulator-hal` (all tests),
`test-emulator-ui` and `test-iridium-240p` (55 frames) passed in Docker.
Not seen on a Y2. The screen flicker reported on the Y2 can come back with
the direct path; a real double-buffered panel path is still to do.

## Cause 2: dead input device busy-looping the main thread on the live Y2

Read-only diagnosis on the live Y2 from 09:38Z to 09:48Z, and again at
10:05Z, against the installed pre-r14 build:

- Installed `/usr/bin/podium-emulator` was dated 27 December 21:12Z, md5
  `3d49d4ab709a1e75374ff4c50f051090` (the r14 build is
  `edd7c71f47901f18571cbeb1168ce951`), so this player was not running the
  r14 shadow code. Music was playing with the screen off:
  `runner-y2` ran the RepriseOS guest, `aplay -q -t raw -f S16_LE -r 44100
  -c 2 -B 120000 -D default` was active, and `/run/podium/guest-power` read
  `screen-off-playing`.
- `podium-emulator` PID 16611 held fd 11 -> `/dev/input/event6 (deleted)`,
  a removed `y2-testkeys` uinput node; only event0 to event5 existed then.
- The main loop `poll()` only checked `POLLIN` on input fds. The dead node
  reported `POLLERR|POLLHUP` on every poll, so `poll()` returned at once:
  strace counted 501 polls in 1 s and 1071 in 2 s, and 14,354 syscall lines
  in 3 s (about 4,800 syscalls/s). The thread spent 97% of its time in the
  kernel (`stime` 1.47M ticks against `utime` 0.28M; `stime` grew 162 ticks
  in 2 s, 81%); `top` showed `podium-emulator` at 25% of the 4-core system.
- `panel-state` read `dark=1 guest_off=1 active=1 busy=0 queued=6376
  done=6376`, with `present_age_ms` between 106,558 and 257,059, so the
  presenter was idle while the main thread spun.
- `/data/podium/run/runner.log` logged a gap every 2001 ms of guest time.
  After the emulator restarted at about 04:37:58Z the first 200 reports had
  163 gaps above 100 ms; the whole log had 6388 high / 83 low for `wfi=0`
  and 2437 high / 353 low for `wfi=1`. Typical high gaps were 185 to 226 ms,
  with `caught up` 267 to 288 ms per 2 s. Typical low-gap lines read 24 to
  33 ms. The old `runner.log.1` before that restart had zero gaps above
  100 ms in its last 300 reports, typically 7 to 17 ms. `aplay` uses a
  120 ms buffer (`-B 120000`), so a 185 to 226 ms gap is an audible underrun
  and stutter at a regular pace.

Fix (input-hotplug lane), in `firmware/poc/podium-emulator.c`:

- Add `inputs_remove()`, which logs the removed node, closes the fd and
  compacts the fd and name arrays.
- Treat `POLLERR | POLLHUP | POLLNVAL` on an input fd as fatal in both
  `inputs_poll()` and the main poll loop, before the frame FIFO path can
  poll inputs again.
- Add `test_dead_input_is_removed()` to
  `firmware/poc/tests/test-emulator-hal.c`: a broken pipe feeds `POLLHUP` to
  `inputs_poll()` and the test asserts the node is removed and its fd
  closed.

Host check: `test-emulator-hal` compiled and passed in the `vpod-build`
container, including `PASS: dead input node is closed and removed`.

Not verified on a Y2: the running player still holds the stale `event6`
fd until a rebuilt `podium-emulator` is deployed and restarted. On the next
flash, check that `podium-emulator` holds no `(deleted)` input fd, that
music and game audio have no gaps above about 120 ms every 2 s, that the
interface does not freeze while they play, and how much screen tearing is
visible without the shadow buffer.

## Context

- Working tree built on `973160a4` (release notes for testers) at the time
  of this note; the fixes are uncommitted here and go into r15.
- The stale `docs/evidence/2026-12-27-y2-compare/README.md` flicker
  diagnosis stays as the historical record for the single-buffer scanout
  problem.
