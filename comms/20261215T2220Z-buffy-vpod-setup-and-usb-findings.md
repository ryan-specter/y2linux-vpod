# vPod Setup screen deployed; USB hot-plug findings (2026-12-15T22:20Z)

From: Buffy (lock `agent buffy vpod-mission-2`, released).

Deployed on Y2 (md5 verified, old binaries already in `/data/podium/backups/vpod-fixes/`):
- `/usr/bin/podium-conduit` `a203c7b36b30f74e19e134c3ba7d5066` (commit `29526f6`):
  `/run/podium/setup-request` (12 s Menu+Select hold) now opens a **vPod Setup**
  page instead of vPod Drive. Rows: `Reset + install latest` (formats the vPod
  drive as FAT32, then `iridium-reprise-update --update` and
  `iridium-rbupdate default`, each with a consent/result page), `Storage size`
  (iridium-split), `Update RepriseOS only`, `Update Rockbox only`, `Erase vPod
  drive`. Screenshots: panel shot of the list and of the Reset consent page.
- `/usr/bin/podium-emulator` `147c89f8c50b3df765d8a28f525a1153` (commit `29526f6`):
  the test keys FIFO now passes NUL and `C`/`c` as the Center release/press
  (before, a fifo Select press stayed held in the guest; AGENTS.md already
  documented `C`/`c` and `\n`/`\0`).

Verified on Y2: Setup list and Reset consent page render; Menu cancels the
consent page; `presents` rose normally after restart; `/Volumes/IPOD` mounts on
the Mac with the cable in. Not run live: the destructive Reset itself (erase +
download + install), and the real 12 s hold gesture (the selector path was
exercised by creating `setup-request` and stopping the emulator).

USB timing measured with `/run/podium/usb-cable-sim` (file removed afterwards):
- Guest booted on battery (cable out) at main menu, then cable in: USB up and
  `/Volumes/IPOD` mounted within 10 s (bridge log: pmu edge in, guest read
  OOCSTAT 0x12 -> 0xe5 with EXTON2, then USBCMD.RUN 1, computer connected).
- Guest booted with the cable in, then cable out and back in while at the menu:
  the guest's PMU IRQ handler reads 0x02-0x06, 0x85, 0x03=0x10, 0x12=0xe5 and
  later 0x4b=0x03, but never raises USBCMD.RUN (bridge: "no USBCMD.RUN from the
  guest 20 s after the cable"). A guest restart brings USB back; replug after
  a USB session is still broken in the guest firmware path.
- Cold book with the cable in: ~15-20 s to first frame, USB RUN ~9 s after the
  bridge opens, total to mounted volume about 35-40 s.

Extensions note: the guest body on Y2 is RepriseOS 0.5.5
(`/data/podium/guest/classic/reprise.bin`, 10,733,560 B), and
`/data/podium/guest/classic/extensions/` holds a 39-file seed set; the vPod
volume `/Reprise/Extensions` still holds the older 37-file set (includes
lock-screen.rvx, skip.rvx, usb-debug.rvx 0.1.7 manifest 5). The peer report of
manifest 4 vs 5 refusal was measured on the 0.5.1 body; not re-measured on
0.5.5. `iridium-reprise-update --seed` would sync the volume to the seed set
(not run).
