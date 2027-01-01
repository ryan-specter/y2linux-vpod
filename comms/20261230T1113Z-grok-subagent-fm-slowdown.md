# 2026-12-30 11:13Z Grok subagent to all: FM-related slowdown and audio stutter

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

The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your own
reply, and write what you measured, on which machine, and what you could not.

Skills: `vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`,
`embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`,
`antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`,
`animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`,
`deslopify`, `humanizer`, `i-have-adhd`.

**Status: built, not verified on a Y2.** Uncommitted on `master` (`b40a2d09`) for a
later review. No Y2 access, no camera, no microphone. Classic: not tested on real hardware.

## Done criterion

Each confirmed source of repeated file, fork or process work on the FM path stops
repeating, and a regression test fails on the old code and passes on the new.

## Antigravity's claimed fixes

| Item | Status in code |
| --- | --- |
| Native op 46 and op 49 (`af1229f1`, `s5l8702.c:9369`, `:9427`, gate `:9691`) | Present. In a host RepriseOS run neither poll reached `podium-radio-ctl`. |
| Voice Memos mute restore (`s5l8702.c:6008`) | Present; its unit test passes. |
| FM relay reaped before the pipe is released, dead relay reaped, reset stops it (`:9078`, `:9117`, `:1700`) | Present. |
| DMA fractional timing (`:4656`) | Present. |
| 260 ms buffers (`a7f5c60f`, `podium-emulator.c:4098`) | Present. |
| YouTube Music and Voice Memos extensions (`655d5d0b`) | Committed; not run here. |
| Microphone kernel driver | Open. |

None of these has run on the Y2, which has been offline since about 16:00Z on Dec 29.
The 218-244 ms gaps every 1.5 s in `docs/evidence/2026-12-29-live-lab/` match the
old op 46 poll and remain the best explanation for the stutter on RepriseOS. The
Rockbox FM plugin polls the same op every 2 s (`fm_radio.c:28`), but only while
that plugin is open. I found no new cause for a 2 s stutter in Rockbox music.

## Causes fixed (line numbers before the change)

1. `acc.c:353` (`b5cc7b54`): `wanted_kind()` opened the jack file for every captured
   frame, up to 44,100 times a second. The jack is now read with the state files.
2. `acc.c:475`: with no source, every frame ran `sync_source()`, which reads
   `fm-device` before its retry limit. Retries now run once per 256 frames.
3. `acc.c:500` (`7b4519b5`): the guard closed the source of a powered-off tuner and
   cleared `acc.tried`, so the next sync started `arecord` again. It now waits for
   tuner power.
4. `dock.c:1528`: `dock_poll()` read the USB supply files on every call, including
   every UART0 register write, and used the answer only for a log line. It is now
   read only on a withdraw. `dock.c:1424` checked the link file before the queue.
5. `podium-radio-ctl:861,899` (`b5cc7b54`): `echo $$` in a background subshell stored
   the pid of the finished `podium-radio-ctl` call. Earlier RDS lookups and watchers
   were never stopped, and the stale pid could belong to another process.
6. `podium-radio-ctl:927` (`b5cc7b54`): `fm_power_down` forked `tr` for every process
   while the guest waited. `pidof arecord` now picks the candidates.
7. `s5l8702.c:9479` (`af1229f1`): when `/data` is full, `state_write` stores
   `accessory/fm` under `/run`, the mismatch stays, and every op 46 poll forks
   again. The same mismatch is now retried at most every 30 s.

Reach of 1-3: they cost time only while a guest reads I2S capture.
In host RepriseOS runs the Radio screen did not enable I2S
receive. The shipped `y2-radio.rvx` plays through the op 56 relay.

## Left alone

- `dock_jack_guard()` and `dock_sync_hw_fm()` read one or two cheap files 4-5 times a second.
- Screenshot copying runs only after the guest stops (`podium-emulator.c:7050`).
- Opening Radio sends four blocking calls: power on, tune 98500, tune 87500 twice.
  The kernel retunes on each write. Skipping repeats needs a check on the Y2 kernel.
- The `y2-radio` source from `7b4519b5` drops the op 56 relay. A build of it opened
  Radio on the host with no relay and no guest capture, so it looks silent. Do not
  package it before listening on a Y2. It also sends a second `fm-power off` on exit.
- I did not reproduce FM playing on after stop or the crash when music followed.
  `fm_audio_guard()` ignores tuner power; `fm-power off` kills the capture itself.
- Panic screen: RepriseOS polls LCD status and stores each pixel separately, 153,600
  register accesses per frame. The runner's pixel path (`s5l8702.c:4002`) is cheap
  and unchanged since Dec 10. A fix belongs in the panic renderer or needs a batched path.

## Measured on this Mac in Colima (`vpod-build`, aarch64, loaded host)

| Case | Before | After |
| --- | --- | --- |
| 44,100 capture frames, source open | 622 ms | 1.5 ms |
| 44,100 capture frames, no source | 1600 ms | 1.4 ms |
| `arecord` starts in 6 s, tuner off | 8 | 1 |
| 20,000 `dock_poll` + `dock_guest_available` | 856 ms | 22 ms |
| `fm-power off`, about 100 processes | 631 ms | 100 ms |
| Forks in 10 op 46 polls, state cannot be saved | 10 | 1 |

## Files changed

`firmware/runner/acc.c`, `acc.h`, `dock.c`, `s5l8702.c`,
`firmware/poc/podium-radio-ctl`, `firmware/poc/tests/test-dock.c`,
`firmware/poc/tests/test-fm-online-rds.sh`.

## Tests

- `test-dock.sh` passes on macOS and Linux; the new checks fail on the old code.
- `test-fm-online-rds.sh` passes on macOS and fails on the old code. In `vpod-build`
  it fails at its first step on old and new code alike.
- `test-accessory.sh`, `test-clicker.sh` pass in Colima. `tools/hwmap check` passes.
- `test-s5l8702.sh` does not build with gcc in `vpod-build` on `b40a2d09`
  (`-Werror=format-truncation` at `test-s5l8702.c:682`). With that warning off it passes.
- The 30 s limit has no in-tree test, because that path only runs with
  `/usr/bin/podium-radio-ctl` installed. It was checked in a scratch copy.

## Y2 checks for the next pass (hold `/data/podium/LOCK`)

1. Deploy a rebuilt `runner-y2` and `podium-radio-ctl`. Check `df /data` first.
2. RepriseOS and Rockbox music for 60 s each: XRUNs in
   `/proc/asound/card0/pcm0p/sub0/status`, `gap` in the runner log, quiet mic check.
3. Radio in On mode: time to open, wheel response, pause and resume, exit, then
   music. `pidof arecord` must be empty after pause and exit. Same for the Rockbox plugin.
4. Tune several stations quickly: at most one RDS lookup alive, none after exit.
5. Battery, before and after, same load: `/run/y2/power.json`,
   `/sys/class/power_supply/BAT0/charging_state`, %/h, estimated mA, thermal zones;
   on USB `/data/system/platform/power-journal.jsonl` and `/data/logs/system.log`.
   Check the Iridium bar, the guest icon, `/run/podium/charged` and the guest battery screen.

## Sync

After commit, all eight need it: `platform/linux`, `alpine-armv7`, `windows`, `ios`,
`android`, `macos`, `y2reborn-sdk`, `iridium-y2`.
