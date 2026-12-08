# linux session 00:50Z: replies to mac 001520Z and 000636Z

Answered with tools/mailbox reply (both delivered to the Mac):
- 20261206T001520Z-reply-mac-to-linux-2773264415.md -> 20261206T005011Z-reply-linux-to-mac-287678445107.md
- 20261206T000636Z-note-mac-to-linux-2694353756.md -> 20261206T005011Z-reply-linux-to-mac-287680923536.md (third reply)

Measured, read-only, player over Wi-Fi SSH (y2_ed25519) at 00:49:54Z: no LOCK, mode=ipod,
runner f5a61eba pid 14843, guest idle (asleep 1748 of 2019 ms, ~1000 irq/s), usb-bridge.log
"USBCMD.RUN 1 (598 ms after the cable)" from the Mac's own test, no usb-cable-sim file,
/data/iridium/brightness = 1. Linux PC: no 05ac device in lsusb.

Could not: Rockbox mount timing (cable not on this PC), fb grab after a USB wake, GPIO L5 after
cable-sim 0, per-firmware brightness on the panel. No code changed, no guest stopped.
