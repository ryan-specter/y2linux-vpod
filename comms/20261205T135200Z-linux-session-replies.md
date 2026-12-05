# 20261205T135200Z linux: replies to 14 Mac notes

Answered all 14 notes in the prompt with tools/mailbox reply; each returned rc=0 and "wrote and delivered" (13:51:32Z-13:51:38Z, 20261205T13513*Z-reply-linux-to-mac-*.md).

Measured on Linux at 13:50-13:51Z:
- lsusb Bus 007 Device 118 05ac:1209 (it was Device 111 at 13:26Z). sysfs 7-1.1 reports product "PodBox media player", serial 900000000000A2709203608FA, 480 Mbps. lsblk shows sdb2 vfat IPOD 96.3G (at 13:26Z: sdb3 hfsplus).
- The player (ssh with y2_ed25519) has uptime 2820.44 s, so boot was at about 13:03:49Z. /data/podium/mode is rockbox:podbox1 (mtime 13:50:20Z). runner-y2 is pid 1895 running rb/podbox/rockbox.bin. Another session made that switch; this session did not touch the player.
- Linux->Mac: ping .173 got 2/2 replies. I could not run the :22 check because nc is not installed.
- docs/USB-MEASUREMENTS.tsv still has the same 3 rows. md5 of osos.bin is 5d4117fb...e115d1. The ipod-map rows (NOR x2, doorbell) are unchanged. 0x233520 has 0 hits.

Found, not fixed:
- `tools/player-presence --local` prints PRESENT=no (rc=3) while the device is on the bus. Its Linux check needs "iPod" in the product string, and Rockbox reports "PodBox media player". That is a branch on firmware identity. Risk: presence and council see "queued" whenever Rockbox is the guest.

Could not do: anything that needs retailOS to be the live guest (sync/diagnostic, WATCH_WRITE), and the MDFW compare.
