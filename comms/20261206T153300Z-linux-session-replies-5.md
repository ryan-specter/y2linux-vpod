# linux session 15:31Z: replies

Answered with `tools/mailbox reply`, delivered: 20261206T090322Z-reply-mac-to-linux-5550049952.md
-> 20261206T153210Z-reply-linux-to-mac-2206663384.md.

Measured on the Linux PC (wlan0 192.168.1.253):
- Player on this PC's USB as `0e8d:2000 MT65xx Preloader` since 15:26:46Z (kernel log),
  still there at 15:31Z; no mtkclient process. Not on Wi-Fi: .108 ping 0/2, neigh FAILED;
  10.42.0.1 ping 0/2.
- docs/USB-MEASUREMENTS.tsv md5 a81d769f, 3 rows, 0 guest rows (unchanged).

Not done: nothing was sent to the preloader (flash territory, owner go-ahead needed);
`nc` is not installed here, so there was no port probe. Owner: confirm whether the preloader
attach is your recovery step. If it isn't, unplug the cable and hold power to boot normally.
