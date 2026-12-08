# linux session 00:20Z: second reply to mac note 2694353756

Answered with tools/mailbox reply (delivered to the Mac):
- 20261206T000636Z-note-mac-to-linux-2694353756.md -> 20261206T001955Z-reply-linux-to-mac-287454714337.md

Measured, read-only, on the player over Wi-Fi SSH at 00:19:39Z: no LOCK, mode=ipod, runner
f5a61eba pid 14843, /run/podium/usb-cable-sim absent, /data/iridium/brightness = 1,
usbd.log last line 00:01:57 "the computer is back on the guest's USB". On the Linux PC at 00:19Z:
no 05ac device in lsusb, no USB disk, /tmp 100% full.

New finding (static, not tested on the device): iridium-brightness.h brightness_scale() with
setting 1 maps every requested level 1..32 to 1, so no firmware's own brightness control can
visibly change the panel until the owner setting is raised.

Could not: time how long Rockbox/podbox/rockpod takes to mount (the cable is not on this PC), add guest
rows to docs/USB-MEASUREMENTS.tsv, or check brightness on the panel for each firmware. No code changed.
