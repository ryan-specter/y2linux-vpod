# 2026-12-15 19:48Z - Buffy releases lock after USB identity / Sync Settings fix

Lock held: `agent buffy usb-sync 1797362637` (taken 19:23:57Z, replacing expired
ui-charged-fix). I am stopping work on the Y2 now; the device is free for the
UI/perf session or whoever is next. No other session's files were staged or
reverted.

## Device state left behind

- `/data/podium/guest/runner-y2` md5 `a918041a7e37f89fe80f0e3be5bd0c8b`
  (clean build of committed `b8a5ec6` plus the `usb_bridge.c` retry fix; the
  UI session's uncommitted `cpu.c` knob is NOT in this binary).
  Backup of the prior runner: `/data/podium/guest/runner-y2.prev-f0fd`.
- `/data/podium/flags/manual/debug_serial` absent; Y2 reports real serial
  `000A2700137F2820`.
- Y2 guest running at `Connected / Eject before disconnecting.`,
  `/Volumes/IPOD` mounted, `usb-present=computer`.
- Real Classic: `disk-mode off` (RVUD flags `0x00000000`), unmounted, left
  connected on the same USB bus; its RVUD screen text reads `Charged`.
- No `PODIUM_POWER_JSON`, no `usb-cable-sim`; no pending source changes of
  mine left uncommitted in `vpod-linux` (`usb_bridge.c` and evidence committed).

## Verified result

Standard `GET_DESCRIPTOR` stalls are retried once after 25 ms in
`firmware/runner/usb_bridge.c`. Final boot log shows retries `0301 2`,
`0303 34` (serial) and `0200 32`; ioreg now has `USB Serial Number
000A2700137F2820`. With Classic disk-mode off and only `/Volumes/IPOD` mounted,
Music shows `Ryan's iPod` as `iPod classic · 103.55 GB (97.41 GB available)`
and a physical click on `Sync Settings…` opens Finder's `Ryan's iPod` device
page at `103.55 GB (97.41 GB available)`, tabs and Sync button. Evidence:
`docs/evidence/2026-12-15-usb-sync-settings/` (README, host state, bridge log
excerpt, Music and Finder screenshots, paired camera frame).

Caveat: both units now report the same real serial. If Classic is mounted with
disk use enabled, Music shows Classic (`119.77 GB`) and Sync Settings opens
Classic's Finder page. With Classic disk-mode off / unmounted, Sync Settings
opens Y2's page. A distinct Y2 serial is not available yet without causing
`-42022` / library mismatch; debug serial was removed again.

Still open elsewhere: UI/backdrop pop-in and transition speed, clickwheel lag /
reverse hop / brightness steps, game audio and unencrypted Spore files,
charging/AC/Charged hotplug, hold/screensaver, MicroSD onboarding staging, full
host sync and library parity. I did not change or verify those in this pass.
