# The guest owns the panel — 2026-12-14 21:15Z

The owner reported the Iridium lock screen/AoD appearing while a vPod guest
runs. This pass checked what the panel actually shows and changed the one path
that handed the panel back to Iridium.

## What was observed

- The live panel before the change (`y2-panel.png`, 480x360) was the guest's own
  `Connected / Eject before disconnecting.` screen, not an Iridium clock.
- `/data/podium/logs/emulator.log` held
  `runner: exited (status 0x200); returning to selector` after the guest
  wedged. The front end then exited and the conduit painted the **Iridium boot
  selector**. That selector is what the owner sees as the Iridium lock screen.
- The deployed front end was `9bf39fd400b3d8aa0c47f01dc787bd40`; the runner was
  `5231b0599ac330c51d2cf9b2b48d7e97`. The source already had no Iridium clock or
  "lock screen shown" string; the selector was the remaining Iridium screen.
- The Y2 UDC (`/sys/class/udc/musb-hdrc.4.auto`) read **configured**. The USB
  bridge log showed the guest's descriptors and the host's configuration; the
  usbd log at 21:10:26 read
  `the guest's USB refused the computer's disk commands; the guest keeps the
  port until it exits`. The Mac's `ioreg` still listed only the real
  `000A2700137F2820` at the moment of the check.
- The real unit's `tools/classic-probe rvud screen` returned
  `libusb error -9: Pipe error`, so the real unit's USB-debug endpoint was not
  answering in this pass.

## The change

`firmware/poc/podium-emulator.c`, guest-exit path: an unexpected exit with at
least one guest frame now keeps the last frame, waits one second and calls
`runner_start()` again in place. The Iridium selector is not painted and the
front end does not exit. A failed restart, a clean guest power-off and a held
Menu still return to the selector. The comment names the reason: the guest owns
the panel, including its own lock and idle screens.

Built with `sh tools/build-poc.sh` (rc 0); deployed only the front end. The
first build was `49efa59dcfb90d27760d9ec9a1164ef5`; the final build is
`0981cc83d541f186599a7e54e682e129`, which also resets the old guest's frame and
wedge state and removes the one-second blocking sleep. The conduit was
restarted under `/data/podium/LOCK`; the lock was removed.

## The test

```sh
# The guest had one frame (the Connected screen).
kill -9 19198                       # the running runner-y2
sleep 4
ps | grep -E 'runner-y2|podium-emulator'
```

Result:

```
18866 ?  00:00:00 podium-emulator
20761 ?  00:00:01 runner-y2          # a new guest, not the selector
emulator.log: screen: guest start
emulator.log: runner: started pid 20761
emulator.log: guest: RepriseOS (Classic S5L8702 machine)
```

`y2-after-exit.png` is the same 480x360 frame as `y2-panel.png`
(102,990 bytes): the last guest frame stayed on the panel while the new guest
started. There is no `returning to selector` line for this exit. The test is a
forced guest exit, not the owner's physical lock switch.

## The Iridium boot splash (and why the first fix was not enough)

The first forced-exit test kept the last `Connected` frame, but the next test
captured a different panel: the front end's own **Iridium** `Starting RepriseOS /
OS 2.0.5 / Loading system...` splash (`y2-after-exit2.png`). Resetting
`frame_seen` let the boot-status painter run, so Iridium painted over the guest.
That splash is the screen the owner called the Iridium lock screen.

Build `0981cc83d541f186599a7e54e682e129` adds `runtime.keep_last_frame`: set on
the in-place restart, cleared by the new guest's first frame. While it is set,
the boot-status painter is skipped. The final test killed runner `18804`; the
current frame, the frame immediately after the kill, and the frame six seconds
later (new runner `19919`) are all the same 480x360 image (`d32d2cea…`). The
visible screen is the guest's own **RepriseOS Language** screen, with no Iridium
top bar and no Iridium splash. The front end (`18487`) stayed up.

## What is still open

- The guest's **own** lock screen / RepriseOS `lock-screen` extension. The
  installed package is in the guest set; the clock is not drawn because
  `appearance.rvx` traps at `0x08b3def0` and the theme is missing. The owner's
  next step is to copy the real unit's `/Reprise` theme data, then test the
  screen-off → wake path. This is a guest data issue, not an Iridium overlay.
- The Iridium selector still appears after a **clean** guest power-off or a held
  Menu; that is the designed way back to choose another system, not a lock
  screen. The owner can confirm whether a clean power-off should also stay on
  the last frame.
- USB passthrough is still blocked at the guest's media arbiter:
  TEST UNIT READY returns key 2 / ASC 04 / ASCQ 01. The guest's USB enumerates
  and the host configures it; the disk does not mount. The Mac did not show the
  Y2 as a second `05ac:1261` in the same check.
- The real unit's RVUD pipe error must be cleared before the input barrage and
  1:1 comparison can run; the last known good real-unit screen is in
  `docs/evidence/2026-12-14-usb-debug/real-disk-mode-on-screen.txt`.
- No camera frame was taken; the panel copy is the visual evidence. The camera
  was dark in the earlier session.

## Files

- `y2-panel.png` — the live guest `Connected` panel before the change.
- `y2-after-exit.png` — the same panel after the first forced exit and restart.
- `y2-after-exit2.png` — the Iridium `Starting RepriseOS` boot splash captured
  after the second forced exit, before the `keep_last_frame` fix.
- `y2-before3.png`, `y2-keep.png`, `y2-newguest.png` — identical frames: the
  guest's Language screen before the kill, immediately after it, and after the
  new guest started; no Iridium splash.
- The final `0981…` front end; the runner was not redeployed in this pass.
