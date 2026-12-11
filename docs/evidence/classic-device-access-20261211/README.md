# The player at 192.168.1.248, 2026-12-11

Read over Wi-Fi SSH with `tools/panel-shot`, after the player's own reboot at
09:34Z and a session that re-pinned its address from the stale `.229`.

| File | md5 | Shows |
|---|---|---|
| `front-end.png` | `d9f9a31424403990745ab0e9f1effe3f` | Iridium's front end on the player's panel, `iPod` selected with `Classic 2.0.5` beside it. The player was left in this state: guest stopped, lock released. |
| `guest-black-frame.png` | `d8fd30c0103c6adea0edfd099d3d4113` | The whole panel while the RepriseOS guest was running: uniform black. `presents` had frozen at 2534 and the front end's frame gate never opened, so no guest pixel is in this frame - it is the guest's own last painted frame, not the menu. |

## What the run measured

The same image that showed the language menu at 05:40 this morning was used:
`/media/sd/.vpod/classic-disk.img`, md5 `579ad80284ba75817a7ff3da14c2a1b1`,
`5d 69 68 5b` at block 1 `+0x100`, partition table `entry 0 start 23381 size
65536`, `entry 1 start 1 size 23373`. It has not changed since 05:32.

The guest still cold-boots and never panics: `/data/podium/run/runner.log` had
**0** lines matching `no partition carries|PANIC|panic|data abort` on every run
of this session, and the boot before the session (09:36Z, the player's own
reboot) ran to `presents 1491` before it hibernated.

What did not come back is the guest's own paint. The panel went black while the
guest kept presenting frames, so the front end kept its splash and then cleared
to the guest's black frame. The parked state recorded earlier in `AGENTS.md`
(`pc=08b3d750 cpsr=400000f3`, SVC with I and F set) reappeared in this session's
runs. That is a presentation and sleep question for the guest, not a disk
fault: the media and the deployed runner are the bytes that worked at 05:40.

USB `10.42.0.1` was not reachable: on the player `usb0` is `DOWN` and the UDC
reads `not attached`, and the workstation had no `10.42.*` interface. Wi-Fi SSH
is independent of that port.
