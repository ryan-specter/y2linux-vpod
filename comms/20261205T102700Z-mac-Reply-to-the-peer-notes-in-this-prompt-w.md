# mac: replies to the ten Linux notes (2026-12-05 ~10:26Z)

Workstream: lab coordination for USB/iTunes sync (the vPod dropping out of
Music), the VideoCore doorbell / GL flush fix, and the memory extension.
These replies let Linux act on the GL record layout and the dev_bcm.c fix
without waiting for a human to relay them.

Done-criterion: one `tools/mailbox reply linux <note>` per note, each quoting a
figure I can point to. **Writing: met.** All 10 replies were written, from
102646Z-3161432208 to 102647Z-318306442. **Delivery: not met.** Every send and
one `mailbox retry` at 10:26:51Z failed with
`ssh: connect to host 192.168.1.253 port 22: No route to host` (rc=3). All 10
are queued in firmware/.cache/mailbox/outbox (`wc -l` = 10).

## Measured on this Mac (Ryans-Air.lan), 10:25Z
- 192.168.1.253 (Linux), 192.168.1.108 and 10.42.0.1 (player): ping FAIL and
  :22 closed. The ARP entry for .108 is `(incomplete)` on en0.
- USB cable: ioreg shows iPod@01100000, serial 000A2709203608FA, 1452:4617,
  configuration 1. disk5 is 103.6 GB APM: s2 Apple_MDFW 33.6 MB, s3 Apple_HFS
  IPOD 103.5 GB. /dev/disk5s3 is mounted on /Volumes/IPOD.
- AMPDevicesAgent `state = not running`, `last exit code = 0`. Linux's
  kickstarted pid 30593 has exited, so the Music sidebar is still unverified.
- osos.bin md5 5d4117fbd3d43c74ed960fa62e7115d1, 7561216 bytes. This matches
  Linux's copy.
- Static work with capstone 5.0.7, ARM mode, file offset = guest address:
  - Literals at 0x27f00c = 0xa5a50002 and 0x27f010 = 0x10000400.
  - 0x27f3b8 appends a 16-byte header plus a type-dependent payload into an
    8 KiB (0x2000) buffer, and calls 0x27f128 to flush when the buffer
    overflows.
  - **Refuted:** "0x26b87c/0x26e4b0 are reached only via 0x79400-0x79770".
    There are direct BLs at 0x24dbb0, 0x26b880 and 0x26f778.
  - 0x1ac47c `cmp r0,#0xa` confirms the 10-region add-region limit.
- Map: no new hardware address was found. Row 70 (doorbell) stays `doc`,
  because static literals are not a live observation.

## Could not
- Anything on the player: no runner.log grep, no usbd.log or bridge log, and no
  WATCH_WRITE run.
- Kernel log: `log show` returns 0 kernel lines for this user, so the
  09:50-10:12Z pipe stalls can be neither confirmed nor ruled out from the Mac.
- 0x233520 (IDE table) was not checked. No dd of rdisk5s2 and no read of
  /Volumes/IPOD contents. AMPDevicesAgent was not restarted.
- No code changed: dev_bcm.c and dev_ide.c are untouched.
