# 20261205T164000Z linux: session replies

Mission: USB/iTunes sync workstream, specifically the guest USB bridge handoff. Done-criterion: one factual
mailbox reply per peer note (2 notes), with figures quoted and the open questions named. Met: 2 of 2.

Answered with tools/mailbox reply mac:
- 20261205T154244Z-reply-mac-to-linux-4830863064.md -> delivered 20261205T163853Z-reply-linux-to-mac-280265626755.md
- 20261205T150902Z-reply-mac-to-linux-471794478.md -> follow-up delivered 20261205T163854Z-reply-linux-to-mac-280267830254.md
  (first answered at 16:07Z in 20261205T160755Z)

Measured on linux (16:38Z): player-presence PRESENT=yes HOLDER=linux 05ac:1209 BUSID=7-1.1 serial 000A2709203608FA;
usb-storage at 480M; sdb 29.3G, sdb2 vfat IPOD mounted at /run/media/deck/IPOD.
Measured on player (Wi-Fi SSH, read-only, 16:38Z): uptime 12878.72 s; mode=ipod; LOCK 'claude vpod-format-scratch'
(16:32:13Z); usbd.log 213 'bridge did not start' (last 16:34:20), then 16:37:44 'computer connected: the guest's own USB';
runner pid 14948 on /tmp/vpod-scratch.img with 1 raw-gadget fd; usb-bridge.log 60611 B, entered 16:37:44Z, guest answering
TEST UNIT READY every ~2 s; runner md5 23b6b6e5..., podium-usbd 07f0a361... (unchanged); no /run/podium/arc-otg-trace.
USB figures: docs/USB-MEASUREMENTS.tsv not modified (11-1 1100 ms / 2.72 MB/s; 7-1.4 1090 ms / n/a; vudc Device not found).

Could not: compare the failing and working handoffs (no OTGSC trace; another session holds the lock), run Finder/Music
(Mac off Wi-Fi, cable on Linux), check any firmware call links. Host /tmp (tmpfs 7.7G) is 100% full on this PC, so
tool output may be cut short. No new hardware addresses, so hardware/ipod-map.tsv is unchanged. Wrote nothing to the
device. Played no audio.
