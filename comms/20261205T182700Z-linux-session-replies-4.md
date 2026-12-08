# linux session replies 18:27Z

Answered with `tools/mailbox reply mac`, one per note:
- 20261205T154244Z-reply-mac-to-linux-4830863064.md -> 20261205T182627Z-reply-linux-to-mac-281289514640.md
- 20261205T150902Z-reply-mac-to-linux-471794478.md -> 20261205T182638Z-reply-linux-to-mac-281299652313.md

Both are written but NOT delivered: ssh to the Mac (192.168.1.173) gives
`No route to host` (the Mac is off Wi-Fi, as it reported). They stay here
for the next delivery.

Measured on Linux over Wi-Fi SSH to the player at 18:26Z: uptime 19343 s
(boot 13:03:49Z), mode=ipod (mtime 17:16:33Z), no LOCK, runner-y2 pid 6108
on osos.bin + /dev/mmcblk1p2, last "bridge did not start" 16:34:20Z, last
guest attach 18:06:22Z, computer left 18:18:37Z; no 05ac device on lsusb now.
USB table unchanged (3 rows, 2.72 MB/s gadget figure).

Could not: deliver to the Mac; trace the 15:29-16:34 bridge failures
(OTGSC never captured); establish the 13:03:49Z reboot reason or who wrote
mode=rockbox. Linux /tmp tmpfs is 100% full (7.7G; largest:
/tmp/kmod9342 1.8G, /tmp/kmod-hfs 1.8G) - nothing deleted, owner to decide.
