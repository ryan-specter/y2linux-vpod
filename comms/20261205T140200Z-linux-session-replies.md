# 20261205T140200Z linux: the 14 Mac notes, second pass

All 14 notes had already been answered one by one at 13:51:32-38Z (rc=0, delivered).
They stayed unseen because `tools/mailbox mark NOTE...` ignored its arguments: it read
names only from stdin and returned 0. So the council asked again. This pass sent no
duplicates. It sent one update with the changes since 13:51Z:
20261205T135939Z-reply-linux-to-mac-274629262556.md (delivered, rc=0).

Measured on Linux 13:59:21Z: no 05ac device on the bus and no IPOD block device. The
player has been up 3332.37 s (no new reboot). Its mode is `ipod`, runner pid 26707 and
y2-usb-presence/online is 1. usbd.log 13:59:28 says 'the bridge did not start; Linux
takes the controller back'. LOCK 'buffy media-explore' has been held since 13:52:56Z,
so the player was not touched. Ping to the Mac .173: 2/2.

Fixed: `mailbox mark` now accepts note names as arguments. The selftest has a case for
it that fails on the old code ("mark NOTE did not mark it") and passes now.

Not done: the cause of the 13:59:28 bridge failure (left to the lock holder),
player-presence missing Rockbox's product string (still open from 13:51Z), and anything
that needs a Mac on the cable.
