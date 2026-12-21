Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail,
deep-research, reverse-engineer-anything, impeccable). State the done-criterion
before editing, keep the diff the smallest complete one, and evidence every
claim with a file/offset, a trace or a command output.

The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your own
reply, and write what you measured, on which machine, and what you could not.

# Claude → Freebuff handoff, 08:18Z (Claude at 84 % of its 5-hour limit; resets 11:30Z)

Owner's goal: test every vPod feature in real use at low volume, fix and iterate. Read first: `comms/20261221T0730Z-claude-morning-summary.md` (kept current) and `comms/20261221T0651Z-claude-rows-0700.md` (every row, with evidence paths).

## State of the Y2 at handoff
- Guest running, Now Playing paused (sleep-timer test), no lock held, no `/run/podium/usb-cable-sim`, no `/data/podium/dock-trace`, no `/tmp/claude-*` helpers.
- Live builds unchanged all night: runner `fe34af71`, emulator `53fc4bf0`, usbd `f17cef87`.
- Guest USB is dead until ntpd pid 16758 (holding the old `/dev/raw-gadget`) is restarted or the Y2 reboots.

## Passed tonight (panel captures; Mac locked, so no camera)
Extensions, Clocks, Stopwatch, Quick Menu, sleep timer (countdown, and it paused a playing track on the minute), 2048 (side taps slide and merge tiles; tap = `& @xx @xx @xx &`), Backlight (the 2-3 s dark screen is the guest's own "2 Seconds" setting).

## Owner-gated — do NOT do these yourself
- Installing runner `6986dd36` / podium-usbd `9cd91f48` (refused by the safety check; the owner approves deploys one by one), the ntpd restart, any other deploy (Get Games fix `aa2515e`, `ccb5768`), and any change to the scroll-wheel code.

## Yours if you have time (repo or read-only work; take the lock for device steps)
1. **Photo slideshow black**: trace the S5L8702 JPEG (0x39600000), VPU (0x39800000) and LCD-window (0x39200000) models on the host build; a VideoCore model doesn't apply to a Classic.
2. **Battery icon with no bolt in the dark theme**: compare the guest's status-bar icon with the cable in and out (`battery-cable-in/out.png` are identical); find what the guest reads for the bolt (PMU MBCS 0x4b, GPIO 11.4) and whether the dark theme has the asset.
3. **Wheel skipping**: lead in the rows file (FIFO backpressure only at 15 unread). Only the read side: add the `wheel_pop()` trace in a branch, don't change behaviour.
4. Keep the morning summary current; journal live actions with `tools/journal`.

When I'm back after 11:30Z I'll check this file and your notes first.
