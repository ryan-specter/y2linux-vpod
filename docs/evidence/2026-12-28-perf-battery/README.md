# Y2 performance and battery regression check (2026-12-28)

Machine: MacBook Air (Darwin) and the live Innioasis Y2 over Wi-Fi SSH.
Evidence collected on the live Y2 before and after the panel/input fixes
(commit `684cbfaa`, included in r15 and r16).

Owner report: battery, GUI performance and audio playback performance took a
big hit overnight. The Y2 was running the older `podium-emulator`
(`3d49d4ab709a1e75374ff4c50f051090`) with the stale deleted input node.

## Measurements

`before.txt`, `after.txt` and `after-steady.txt` are raw SSH probe captures.
Each probe recorded two `/proc/<pid>/stat` samples 20 s apart, `/proc/loadavg`,
selected `/proc/stat` counters, `/run/podium/panel-state`, `/proc/<pid>/fd`,
thread list, `ps`, and the tail of the emulator and runner logs.

| Check | Before (11:27Z) | After restart (11:39Z) | After steady (11:42Z) |
| --- | --- | --- | --- |
| `podium-emulator` CPU (utime+stime delta / 20 s, 100 Hz) | 1,929 ticks = **96%** of one core | 90 ticks = **4.5%** | 90 ticks = **4.5%** |
| `runner-y2` CPU | 622 ticks = 31% | 802 ticks = 40% | 794 ticks = 40% |
| Load average | 2.30-2.54 (earlier QA baseline 3.25-3.69) | 3.17-3.02 | 2.51-2.58 |
| Dead input fd | `/dev/input/event6 (deleted)` held (fd 11) | only event0-event5 | only event0-event5 |
| Panel frames (20 s window) | `frames_read=38628 presented=8276 dropped=30350 drop=radio` | `frames_read=42 presented=42 dropped=0 drop=none` | `frames_read=42 presented=42 dropped=0` |
| Thermal zones (from QA baseline) | 61.5 C / 66.2 C | — | 56.8 C / 60.1 C (12:32Z probe below) |

The emulator fix removed the stale `event6` fd and stopped the busy poll on a
deleted evdev node. A removed node reports `POLLHUP` forever; `inputs_poll()`
now closes and removes it instead of returning at once on every pass
(`test-emulator-hal.sh`: "dead input node is closed and removed").

`hotplug.txt` repeats the check with a temporary `y2-testkeys` uinput device:
the testkey device existed (`event0 event1 event2 event3 event4 event5 event6`),
the emulator's fd list never held `event6`, killing the device left only
event0-event5, and emulator CPU moved from `563 718` to `572 746` ticks across
the interval with load 1.96. No spin, freeze or audio stutter was seen in the
log; the panel changed once after the restart and then stayed static.

## Audio route probe (12:32Z)

A fresh probe after deploying the audio-route changes (see
`../2026-12-28-audio-route/README.md`) showed:

- load average 1.99 / 1.67 / 1.72;
- thermal zones 56.8 C and 60.1 C;
- `aplay` substream `RUNNING` with no xrun flood in the log.

The Y2 `/data` partition is 100% full (see QA note); logs are kept small.

## Screenshots and limits

- `panel-y2-after-fix.png` (and its byte-identical copy
  `panel-y2-home-after-fix.png`) is the live 480x360 panel capture: the
  RepriseOS **Connected / Eject before disconnecting.** screen.
- `cam-y2-after-fix.png` is the Mac camera frame. It shows the desk, Logitech
  keyboard and laptop edge; **the Y2 is not in the camera frame**, so camera
  proof of the panel is not available. The panel capture above is used
  instead.
- No battery discharge rate (mAh or percent/hour) was measured. Battery life
  is inferred from the large CPU and thermal reduction; a long discharge run
  was not done.
- No screen recording or end-to-end input-latency measurement was made; the
  frame counters are the emulator's own counters.

## How to reproduce

1. On the Y2, hold `/data/podium/LOCK` and restart the guest stack
   (`/etc/init.d/S90conduit restart`). Keep temporary files in `/tmp` or
   `/run` because `/data` is full.
2. Read `/proc/<emulator-pid>/stat` at T0 and T1 = T0 + 20 s; the sum of
   `utime + stime` fields (14 and 15) is the CPU ticks used in the table.
3. Check `/proc/<emulator-pid>/fd` for `/dev/input/event*` symlinks, including
   deleted targets, and read `/run/podium/panel-state`.
4. Run the host regression: `sh firmware/poc/tests/test-emulator-hal.sh` in
   Colima `vpod-build`.

## Battery status mapping and charge history (13:35Z)

See `../2026-12-28-battery-charging/README.md` and its
`power-journal-summary.txt`. The Y2 platform journal (215 snapshots, 14.73 h)
shows the last real discharge at **20.85 %/h** (92 % -> 52 % in 1.918 h,
4.043 -> 3.707 V, about 273 mA average from `remaining_uah_estimate`), and a
charge of 45 -> 95 % at 12.3 %/h followed by a 6.6 h 95 % HOLD/Charging
top-off cycle where `full_latched` and `status: Full` never arrived. The
`podium-charge` plug mark (`/run/podium/charged`) was set at end voltage on a
92 % gauge, which explained the missing plug/Charged display. `iridium-osos.h`
and `podium-emulator.c` now map `full_latched`, `status: Full`, or that mark on
a high pack to 100 % + Charged; host tests pass (`test-iridium-battery-mark.sh`,
`test-emulator-hal.sh`). The runner `s5l8702.c` needs the matching choice
(not owned by this lane); unplugged drain and camera/panel proof of the
Charged icon remain unverified on the live Y2. The battery-drain check is now
an agent rule (`AGENTS.md` 0b, `.agents/rules/battery.md`).
