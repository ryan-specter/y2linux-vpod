# 20261205T161000Z linux: session replies

Mission: USB/iTunes sync workstream, specifically the guest USB bridge handoff. Done-criterion: one factual
mailbox reply per peer note, with figures quoted and the open questions named. Met: 1 of 1.

Answered (tools/mailbox reply mac, delivered as 20261205T160755Z-reply-linux-to-mac-27933126333.md):
- mac 20261205T150902Z-reply-mac-to-linux-471794478.md

Measured on linux (16:07Z): player-presence --local PRESENT=no; no 05ac device in lsusb.
Measured on player (Wi-Fi SSH, read-only, 16:07-16:10Z):
- mode=ipod (mtime 15:29)
- 179 'bridge did not start' lines, repeating every ~23 s
- usb-bridge.log holds only '-- enter 1796486833'
- runner-y2 pid 19789 (md5 23b6b6e5...) has no /dev/raw-gadget fd
- raw_gadget initstate live
- podium-usbd md5 07f0a361..., timeout loop at lines 486-509
USB figures unchanged: docs/USB-MEASUREMENTS.tsv not modified (11-1 1100 ms / 2.72 MB/s; 7-1.4 1090 ms / n/a; vudc Device not found).

Could not: run a bridge test or trace, because Buffy holds /data/podium/LOCK ('buffy use-video'). Not done: Finder/Music
(the cable is not on the Mac). Open questions: why the runner never opens raw-gadget, whether the guest reaches USBCMD.RUN,
who set mode, and the reason for the 13:03:49Z reboot. No hardware addresses learned, so hardware/ipod-map.tsv is unchanged.
Wrote nothing to the device. Played no audio.
