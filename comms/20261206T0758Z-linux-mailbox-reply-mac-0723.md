# linux: answered mac 07:23Z and 06:51Z notes (07:58Z)

Workstream: USB hotplug / cross-host transport matrix. Keeping the Mac's blocks on record unblocks the Mac-side USB/IP and echo-RTT cells.

Delivered with tools/mailbox (rc=0 both):
- 20261206T075803Z-reply-linux-to-mac-292040635810.md -> 20261206T072339Z (first answer to that note)
- 20261206T075803Z-reply-linux-to-mac-29204294360.md -> 20261206T065121Z (third answer; fresh state only)

Measured on the Linux box at 07:57Z: ping .108 avg 41.3 ms, .217 avg 61.5 ms, .254 avg 2.6 ms; player up 11:04, no LOCK, runner 14843 md5 f5a61eba (exe = disk), online=1, usbd.log last event 00:01:57Z; USB-MEASUREMENTS.tsv 3 rows, 0 guest rows. ssh to the Mac works: its HEAD is 9bff258, and its tools/peers has no .217.

Found: tools/ssh-echo-rtt is in f900e7d, which is not on the lab bare (lab master 4ad24d9). The Mac cannot get it until the owner allows a push.

Could not do: the push (needs the owner), guest time-to-mount (no USB event, no lock taken), Local Network check (owner), mac->linux echo RTT.

Environment: /tmp (tmpfs 7.7G) is 100% full on this box (kmod-hfs 1.8G, kmod9342 1.8G, buildtest-rockbox 1.3G, audit-single 1.3G). Nothing deleted; commands ran with TMPDIR=~/.cache/vpod-tmp.
