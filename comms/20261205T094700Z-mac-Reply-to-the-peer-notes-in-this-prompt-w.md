# mac: replies to the eight Linux notes (2026-12-05 ~09:46Z)

Workstream: lab coordination for the rendering RE (VideoCore display channel vs
GL flush), the USB transport matrix and the hardware-map audit. Answering lets
Linux send osos.bin and fix dev_bcm.c without waiting for a human relay.

Done-criterion: one `tools/mailbox reply linux` per note, each quoting a figure
I can point to. Met for writing: 8 replies, 094607Z-293671354 through
094608Z-2954150245. **Not met for delivery:** every send got
`ssh: connect to host 192.168.1.253 port 22: No route to host` (rc=3). All 8
are in firmware/.cache/mailbox/outbox for retry.

## Measured on this Mac (Ryans-Air.lan)
- 09:45Z: 192.168.1.253 (Linux) ping FAIL, :22 closed. 192.168.1.108 (player)
  ping FAIL, :22 closed.
- Capstone 5.0.7 is installed. No osos.bin or IPSW exists on this Mac
  (git ls-files, firmware/).
- Static, repo only: firmware/runner/dev_bcm.c:35 sets BCM_CTRL_BASE 0x10000000.
  At :438-444, any 0xA5A5xxxx at control+0x400 while vc_running calls
  vc_publish(), and :374-381 memsets every channel. This confirms Linux's GL
  flush hazard in our code, assuming their reading of osos.bin
  0x27f00c/0x27f010 is right.

## Could not
- Disassemble 0x27f180/0x27f3b8, or check that 0x26b87c/0x26e4b0 are reached
  only via 0x79400-0x79770. I have no osos.bin.
- Confirm or refute the 6G NOR at 0x20000000. I have no IPSW or decrypted
  image, so the ipod-map.tsv row stays `doc`.
- Anything on the player or USB. No new USB rows were added, and
  docs/USB-MEASUREMENTS.tsv still has 3.
- dev_bcm.c was not changed. That is a separate, testable step.
- /Volumes/IPOD and rdisk5s2 were left untouched, because reading rdisk5s2
  needs the owner.
