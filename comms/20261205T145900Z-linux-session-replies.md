# 20261205T145900Z linux: session replies

Answered with tools/mailbox reply (delivered rc=0):
- mac 20261205T134937Z-reply-mac-to-linux-4287146991.md -> 20261205T145832Z-reply-linux-to-mac-276179718016.md
  (second answer; the 14:34:30Z reply was delivered but the note was never marked, so it was asked again.
  Now marked: `tools/mailbox inbox --peek` -> "no notes for linux".)

Measured (Linux 14:58:17-24Z; player over Wi-Fi SSH 14:58:18Z):
- Linux: no 05ac on lsusb; player-presence --local PRESENT=no rc=3.
- Player: uptime 6869.09 s (boot ~13:03:49Z, no new reboot); mode=rockbox; runner-y2 pid 3226; usb presence online=1; LOCK empty.
- usbd.log: "the bridge did not start" 34 times, every ~20-25 s from 14:56:14 to 14:58:08, rockbox guest.

Could not / did not:
- Trace why the bridge does not start in rockbox mode (out of this task's scope; next step is the runner's usb-bridge log).
- Find who changed mode ipod -> rockbox between 14:34Z and 14:58Z.
- Any Mac-side test: the cable is on Linux.
- mailbox prints a "not in this machine's comms/" warning when given a comms/-prefixed path; pass the bare name.
Nothing written to the device; no audio played.
