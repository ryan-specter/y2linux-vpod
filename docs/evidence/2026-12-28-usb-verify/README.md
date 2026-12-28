# USB speed, host eject and Alternative mode verification (2026-12-28)

Machine: MacBook Air (Darwin) with a real Mac host volume, Y2 at `192.168.1.168`
over Wi-Fi SSH (`~/.ssh/y2_ed25519`), plus Colima `vpod-build` / `vpod-arm`.
Agent: usb-eject-speed (USB lane). Lock `usb-eject-speed verify 1798463150`
was taken over at 13:05:50Z after `buffy-y2-test 20261228T123311Z` had been held
for over 30 minutes with no attached SSH session; it was released at 13:30Z.

## Deployed build hashes on the Y2 during these checks

| File | MD5 |
| --- | --- |
| `/usr/bin/podium-usbd` | `75bab6cbddbda684abe7ba80eb1965f8` |
| `/data/podium/guest/runner-y2` | `36d7cf606fefdde8ad6f43306e91507a` |
| `/usr/bin/podium-emulator` | `ccaf5fb91226257c4b528515993ace0e` |
| `/usr/bin/podium-msc` (default tests) | `19266035280a6cdf610410d8b53bebc9` |
| `/usr/bin/podium-msc` (final Y2 state) | `19266035280a6cdf610410d8b53bebc9`; the `b9d1b298b52a3bde9d6f0d114e983845` binary built from `12c5cd52` was deployed at 13:22Z but Y2 showed `192660...` again at 13:25Z (a concurrent deploy/restore), so the 13:26Z live Alternative run logged the old `lun0 ejected by host` format; the new binary's CDB handling is covered by `test-msc.sh`. |

The earlier USB-lane commits are `aab51619` (bridge eject answer, cross-host
START STOP UNIT), `e73f62cb` (keep a host-ejected vPod ejected until replug),
`da118fcd` (direct ATA writes in disk view), `12c5cd52` (`podium-msc` eject for
macOS/Linux/Windows and I/O stats) and `27eecd1a` (drop stale RO overlay entries
on a direct view write).

## Default guest USB mode (RepriseOS, guest's own USB stack)

Mac host: `/dev/disk5s1` `RYAN'S Y2` FAT32, 116.5 GB, mounted on
`/Volumes/RYAN'S Y2`; runner log showed `CBW op 0x28/0x2a` and the bridge
stopped cleanly on eject.

| Check | Before (11:12–11:26Z baseline) | This run |
| --- | --- | --- |
| 64 MiB write incl. fsync | 1.54 MB/s | **7.65 MB/s** (8.78 s) |
| 128 MiB sustained write incl. fsync | — | **7.57 MB/s** (17.67 s) |
| 64 MiB cold read (unmount/remount to drop host cache) | 4.23 MB/s | **5.90 MB/s** (11.37 s) |
| Thermal zone0 / zone1 before → after 128 MiB | — | 58.6→59.7 °C / 61.5→63.5 °C |
| Load average before → after 128 MiB | — | 1.76→2.60 (1.51→1.72 5 min) |

Logs: `write-64m.log`, `write-128m-sustain.log`, `read-cold-64m.log`.
`F_NOCACHE` read measurements were discarded: the 64 MiB read with it once
reported 8.28 MB/s and a later 128 MiB read reported 919 MB/s (host cache), so
only the unmount/remount cold read is reported here.

### Default-mode eject

At 13:10:27Z (`panel-default-before-eject.png` captured just before):
`diskutil eject "/Volumes/RYAN'S Y2"` returned `Disk /Volumes/RYAN'S Y2 ejected`
(`rc=0`). Six and ten seconds later the volume was gone; the guest's pids were
unchanged (`podium-emulator` 4517, `runner-y2` 5093, `podium-conduit` 1084).
The runner log showed:

```
CBW op 0x1b START STOP cdbs 1b 00 00 00 02 00 (0 bytes)
computer ejected the disk (START STOP UNIT LoEj 1 Start 0)
stopped
guest: USBCMD.RUN 0
```

`podium-usbd` logged `the computer ejected the disk; the guest keeps the port
until the cable is replugged`, and the panel returned to the iPod menu
(`panel-default-after-eject.png`). The camera frame
(`cam-default-after-eject.png`) still shows the desk/keyboard, not the Y2
screen/panel, so camera proof of the Y2 UI is missing; the panel frame is the
only visual evidence here. A real iPod Classic was not attached, so the paired
Classic rule is **not tested on real hardware** for these GUI checks.

## Alternative USB mode (Linux iPod gadget, `podium-usb ipod on`)

Clean flow: host attached, guest stopped, `/data/podium/usb-linux-disk` set,
`S90conduit` restarted; the selector asked Charge or Sync (`ask=1 pref=linux`;
`panel-alt-prompt.png` is the startup frame captured while it came up), and
`podium-radio-ctl usb-cable-answer sync` entered `disk mode (ipod) on
/dev/mmcblk1p2` at 13:26:16Z with `podium-msc` `192660...` on the Y2 (see the
table above).

- Mac showed `05ac:1261` Apple iPod Classic; `diskutil list` showed the
  `RYAN'S Y2` partition, but this session did not auto-mount it; `diskutil
  mountDisk /dev/disk5` mounted it (`rc=0`). `panel-alt-connected.png` shows the
  Connected screen.
- 32 MiB write incl. fsync to the Alternative volume: **28.84 MB/s** (1.16 s to
  the Linux gadget/host cache; contents not independently read back from raw
  card). `alt-mode-2.log`.
- `diskutil eject "/Volumes/RYAN'S Y2"` rc=0; the volume disappeared. `msc.log`
  recorded `lun0 ejected by host`; usbd logged `host ejected the iPod volume;
  staying in disk mode until the cable is out`; `usb-cable-state` reported
  `phase=ejecting progress=100`; `podium-msc` pid stayed 5771; panel shot
  `panel-alt-after-eject.png`. Guest was not restarted and no replug was done
  (the cable stayed attached; the daemon intentionally stays in disk mode).
- An earlier run that set the mode file and restarted the conduit under a live
  guest left the first `podium-usbd` entering disk mode while the new one asked
  Charge/Sync; the new daemon did not enter its disk loop until the lock was
  released. That is recorded here as a test-harness artifact/edge to review; the
  clean selector flow above is the verified path. The first Alternative run
  (`alt-mode-1.log`) still mounted, wrote and ejected with the old `podium-msc`.

## Tests (Colima `vpod-build`, plus Mac host)

- PASS: `test-msc.sh` (C unit checks + plist; covers LoEj=0 Start=0 macOS eject,
  LoEj=1 Start=0 Linux eject, Start=1 load and 02/3A/00 sense), `test-usb-remap.sh`
  (incl. `test-usb-in-chunks`), `test-usb-bridge-dwc2.sh` (host + container),
  `test-usb-eject-local.sh`, `test-usb.sh`, `test-usb-cable-ask.sh`,
  `test-usbd-guest.sh`, `test-usbd-eject-stay.sh`, `test-usbd-guest-ask.sh`,
  `test-usbd-adopt.sh`, `test-usbd-audio.sh`, `test-usbd-usb-host.sh`,
  `test-usbd-vbus.sh`,   `test-usb-alternative-wake.sh` (after the sibling MTP edit's `/ *` comment
  opener was corrected to `/*`; it then passed in `vpod-build` at 13:50Z),
  `test-usb-apple-request.sh`, `test-usb-bridge-loss.sh`,
  `test-usb-bridge-shutdown.sh`, `test-usb-presentation.sh`,
  `test-usb-reset-state.sh`, `test-classic-usb.sh` excluded (it needs the
  retail stack rig; see test header).
- `test-s5l8702.sh` now PASSES on the Mac host and in `vpod-build` after the
  direct-view overlay invalidation (`27eecd1a`); it previously aborted at
  `test-s5l8702.c:2949` on a stale `DISK_RO_OVERLAY` entry.

## Limits / not verified

- No real Windows host; Windows behaviour is covered by the START STOP UNIT CDB
  unit tests (`test-msc.sh`, `test-usb-eject-local.sh`) and the source path in
  `usb_bridge.c`; no Windows driver/iTunes run.
- `tools/usb-guest-check` referenced in `AGENTS.md` does not exist in this tree
  (`git ls-files` and `git rev-list --all --objects` find none), so the
  all-five-firmware USB guest check row was not run. Shared USB host tests and
  the live Y2 check above cover the RepriseOS guest path; Rockbox/Classic/PodBox/
  RockPod live USB paths remain to be run by QA/release.
- No full 1 GiB iTunes sync was run; measurements are 32/64/128 MiB transfers
  with fsync plus cold read. iTunes/Finder library sync progress UI was not
  driven (panel shows the guest's own Connected/menu screens).
- `podium-msc` `b9d1b298` from `12c5cd52` was not confirmed live after the
  concurrent restore; its START STOP UNIT cases pass in Colima `test-msc.sh`.
- No flash, no partition write; `/data` remained 100% full and all test files
  used `/tmp` or `/run`; `/data/podium/usb-linux-disk` was removed and the
  lock released at 13:30Z before fm-buffy took the player. The Y2 was left under
  fm-buffy's lock in charge-only USB mode for the FM radio verification.
