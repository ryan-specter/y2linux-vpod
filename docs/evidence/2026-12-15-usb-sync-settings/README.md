# Y2 USB identity and Music Sync Settings on 2026-12-15

Build under test: `/data/podium/guest/runner-y2` md5
`a918041a7e37f89fe80f0e3be5bd0c8b`, built from committed tree plus the
`usb_bridge.c` change below. `/data/podium/flags/manual/debug_serial` is
removed, so the Y2 presents the real identity
`000A2700137F2820`. RepriseOS guest: `/data/podium/guest/classic/reprise.bin`
md5 `b090a433efc88dca390c9d3e2d5aff10`.

## Fix

macOS reads several standard descriptors as a 2-byte header and then the full
descriptor. The guest's DWC2 stack intermittently stalled the second
`GET_DESCRIPTOR` request; the Mac retried some descriptors and dropped others
(for example, the serial string 0x0303), leaving the Y2 without a
`USB Serial Number` in ioreg. `firmware/runner/usb_bridge.c` now retries a
stalled standard `GET_DESCRIPTOR` IN request once after 25 ms (only if the
stall came back within 1 s, not on a 5 s timeout). If the retry stalls too,
the stall goes to the host as before.

On the final boot the bridge log shows three retries that the host never saw:
`0301 2`, `0303 34` (the serial string) and `0200 32`; all three then returned
data. Log excerpt: `usb-bridge-retries.txt`.

Host tests: `sh firmware/poc/tests/test-usb-bridge-dwc2.sh` PASS (the bridge
control-read test, unchanged, exercises the DWC2 path).

## Observed host result

- ioreg has two iPod entries, each with
  `"USB Serial Number" = "000A2700137F2820"` (`host-state.txt`).
- `/Volumes/IPOD` is mounted (103.6 GB FAT32); `itunesdb=6d686264
  version=75000000`, `itunesprefs=disk-use-on`.
- Finder lists `Ryan's iPod` under Locations (`finder` row), and Music shows
  `Ryan's iPod`, `iPod classic · 103.55 GB (97.41 GB available)` with the
  107-track library (`music-y2-103gb.jpg`).
- With Music on that Y2 page, a physical click on **Sync Settings…** opens
  Finder's device page for `Ryan's iPod`, `iPod classic · 103.55 GB
  (97.41 GB available)`, Software Version 2.0.5, with the General / Music /
  Movies / TV Shows / Photos tabs and Sync button
  (`finder-y2-sync-settings.jpg`). This is the Y2 page, not the Classic's
  119.77 GB page.

## Caveat: both devices share one real serial

The real Classic is attached on the same bus with the same real serial
`000A2700137F2820`. When Classic has Disk Mode on / its volume mounted, macOS
Music binds the shared serial to Classic: Music then shows
`119.77 GB (118.87 GB available)` and Sync Settings opens the Classic's Finder
page. With Classic Disk Mode off and its volume unmounted (`classic-probe rvud
--bus-address 1:4 disk-mode off`; flags `0x00000000`), only `/Volumes/IPOD` is
mounted, Music shows the Y2's 103.55 GB figure, and Sync Settings opens the Y2
Finder page. Both cannot be managed separately in one Music session while
they present the same USB serial.

## Paired camera frame

`paired-camera-y2-connected-classic-charged.jpg` shows both units in the same
camera frame: Y2 on the right at `Connected / Eject before disconnecting.`,
Classic on the left (its RVUD UI text reads `Charged`; its panel is dim in the
dark room). The Sync Settings test is a Mac host UI test, not a Y2 on-device
GUI test; the Classic's corresponding host behavior could not be compared
simultaneously while its disk was disabled and both shared the serial.

## Final device state

Y2 guest running at `Connected`, `/Volumes/IPOD` mounted, `usb-present=computer`,
no debug serial flag; Classic Disk Mode off and unmounted. Lock released after
the note `comms/20261215T1948Z-buffy-usb-sync-released.md`.
