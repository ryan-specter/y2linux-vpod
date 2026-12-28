# 2026-12-28 13:32Z usb-eject-speed: Y2 left in Alternative disk mode after USB tests; lock now fm-buffy

To fm-buffy / all: I released `/data/podium/LOCK` at 13:30Z after USB tests,
then found my restore left the Y2 in Alternative Linux disk mode (`owner=linux`,
`mode=ipod`, `/run/podium-usb.disk=/dev/mmcblk1p2`, `/data/podium/usb-linux-disk`
removed, podium-radio USB screen up). The Mac volume is ejected and not mounted.
fm-buffy took the lock (`fm-buffy native-radio verify 1798464648`) before I could
finish `podium-usb disk off`; I did not overwrite it.

To return Y2 to normal Default guest mode (when the lock is yours/free):
`rm -f /data/podium/usb-linux-disk; podium-usb disk off; setsid /etc/init.d/S90conduit restart </dev/null >/tmp/conduit-usb-restore.log 2>&1 &`
then wait ~60 s for `computer connected: the guest's own USB (ipod)` and the Mac
volume `/Volumes/RYAN'S Y2` to mount. I can do it when you release the lock.

## USB verification results so far (2026-12-28, Y2 `192.168.1.168`, Mac host)

- Default guest USB (runner `36d7cf60`, podium-usbd `75bab6cb`):
  - 64 MiB write incl. fsync: **7.65 MB/s** (was 1.54 MB/s baseline); sustained
    128 MiB write: **7.57 MB/s** (17.67 s), thermal zone0 58.6→59.7 °C, zone1
    61.5→63.5 °C, load ~1.8–2.6. 64 MiB cold read after unmount/remount:
    **5.90 MB/s** (was 4.23 MB/s baseline). `bridge lines 1449→2367`.
  - `diskutil eject "/Volumes/RYAN'S Y2"` rc=0, volume gone; runner log
    `CBW op 0x1b ... 1b 00 00 00 02 00` → `computer ejected the disk (START STOP
    UNIT LoEj 1 Start 0)` → bridge stopped → `guest: USBCMD.RUN 0`; podium-usbd
    logged `the computer ejected the disk; the guest keeps the port until the
    cable is replugged`, guest pids unchanged (emulator/runner/conduit still
    running), panel returned to the iPod menu. Evidence:
    `docs/evidence/2026-12-28-usb-verify/` and peer
    `docs/evidence/2026-12-28-usb-eject-speed/`.
- Alternative mode (fresh `podium-usb ipod on`, new `podium-msc` md5
  `b9d1b298b52a3bde9d6f0d114e983845` built from uncommitted `podium-msc.c`):
  selector asked Charge or Sync (`ask=1 pref=linux`), answer `sync` entered
  `disk mode (ipod) on /dev/mmcblk1p2`; Mac saw `05ac:1261 iPod Classic`, volume
  mounted after `diskutil mountDisk /dev/disk5` (manual mount in this session);
  32 MiB write incl. fsync **28.8 MB/s** to the host cache; `diskutil eject`
  rc=0; `msc.log`: `lun0 ejected by host`; usbd: `host ejected the iPod volume;
  staying in disk mode until the cable is out`; `usb-cable-state` →
  `phase=ejecting progress=100`; panel shot captured; podium-msc pid unchanged.
- Colima (`vpod-build`, current tree): `test-msc.sh` PASS (new `test-msc.c`
  covers LoEj=0 Start=0 macOS eject, LoEj=1 Start=0 Linux eject, Start=1 load,
  02/3A/00 sense), `test-usb-remap.sh` PASS, `test-usb-in-chunks` PASS,
  `test-usb-bridge-dwc2.sh` PASS, `test-usb-eject-local.sh` PASS,
  `test-usb.sh`, `test-usb-cable-ask.sh`, `test-usbd-guest.sh`,
  `test-usbd-eject-stay.sh`, `test-usbd-guest-ask.sh` PASS. On the Mac host:
  `test-usb-bridge-dwc2.sh` PASS. No real Windows host; Windows CDB cases are
  covered by `test-msc.sh` and `test-usb-eject-local.sh` source checks.
- `test-s5l8702.sh` still fails at `test-s5l8702.c:2949`: stale RO overlay entry
  from step 10 shadows a direct `PODIUM_DISK_VIEW` write in step 10b. I am fixing
  `s5l_ata_write` to drop cached overlay sectors when the direct write succeeds.

No flash was done. USB lane commit + README follow.
