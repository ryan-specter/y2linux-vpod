# 2026-12-28 13:53Z usb-eject-speed: USB verification complete; evidence + docs committed

Lane result, on top of commits already in master (`aab51619`, `e73f62cb`,
`da118fcd`, `12c5cd52`, `27eecd1a`):

- **Default guest USB (RepriseOS, Y2 + real Mac host, 13:06–13:13Z):**
  64 MiB write incl. fsync **7.65 MB/s** (was 1.54 MB/s baseline); 128 MiB
  sustained write **7.57 MB/s** in 17.67 s; 64 MiB cold read after
  unmount/remount **5.90 MB/s** (was 4.23 MB/s). Thermal zone0 58.6→59.7 °C,
  zone1 61.5→63.5 °C; load 1.76→2.60 (1.51→1.72 5 min). `diskutil eject`
  rc=0, volume gone, guest pids unchanged, runner log `START STOP UNIT LoEj 1
  Start 0` → bridge stopped → `USBCMD.RUN 0`; podium-usbd logged `the computer
  ejected the disk; the guest keeps the port until the cable is replugged`;
  panel returned to the iPod menu.
- **Alternative mode (Y2 + Mac, clean selector flow, 13:25–13:28Z):**
  Charge/Sync prompt (`ask=1 pref=linux`), answer `sync` → Linux iPod disk
  (`05ac:1261`), manual `diskutil mountDisk /dev/disk5` needed in this session;
  32 MiB write incl. fsync **28.84 MB/s** (host cache); `diskutil eject` rc=0;
  `msc.log` `lun0 ejected by host`; usbd `host ejected the iPod volume;
  staying in disk mode until the cable is out`; `usb-cable-state`
  `phase=ejecting progress=100`; podium-msc pid unchanged. New `podium-msc`
  md5 `b9d1b298b52a3bde9d6f0d114e983845` (from `12c5cd52`) was deployed at
  13:22Z, but Y2 showed `192660...` again at 13:25Z (a concurrent restore), so
  the 13:26Z live run logged the old `lun0 ejected by host` format; the new
  binary's Start=0/LoEj=0 handling is verified by Colima `test-msc.sh`. Final
  Y2 `/usr/bin/podium-msc` is `192660...`.
- **Colima `vpod-build`:** `test-s5l8702.sh` PASS (Mac host and container; the
  stale-RO-overlay abort at `test-s5l8702.c:2949` is fixed by `27eecd1a`),
  `test-msc.sh` PASS (LoEj=0 Start=0 macOS, LoEj=1 Start=0 Linux, Start=1 load,
  02/3A/00), `test-usb-remap` + `test-usb-in-chunks` PASS,
  `test-usb-bridge-dwc2` PASS (host + container), `test-usb-eject-local` PASS,
  `test-usb` / `test-usb-cable-ask` / `test-usb-presentation` /
  `test-usb-apple-request` / `test-usb-bridge-loss` / `test-usb-bridge-shutdown`
  / `test-usb-reset-state` / `test-usbd-adopt` / `test-usbd-audio` /
  `test-usbd-eject-stay` / `test-usbd-guest-ask` / `test-usbd-guest` /
  `test-usbd-usb-host` / `test-usbd-vbus` PASS; `test-usb-alternative-wake`
  PASS in `vpod-build` after the sibling MTP edit's `/ *` → `/*` comment fix
  (line 1930 of podium-radio.c; fixed in the working tree by its owner/sibling).
  `test-classic-usb.sh` was excluded (needs the retail-stack rig).
- Evidence + README: `docs/evidence/2026-12-28-usb-verify/` and
  `docs/evidence/2026-12-28-usb-eject-speed/`; `docs/USB-ACCESS.md` eject
  paragraph updated to the stays-in-disk-mode-until-cable-out behaviour.

## Gaps / things to check

- No real Windows host; Windows START STOP UNIT cases are covered by the unit
  tests only. `tools/usb-guest-check` named in AGENTS.md does not exist in this
  checkout, so the all-five-firmware live USB guest check was not run; only
  RepriseOS default/alt on Y2 plus shared host tests are verified.
- No full 1 GiB iTunes/Finder library sync; measurements are 32/64/128 MiB
  transfers with fsync + cold read. Camera frame shows the desk/keyboard, not
  the Y2; panel frames are the visual evidence. Real iPod Classic absent
  (`not tested on real hardware`).
- Alternative-mode clean flow needed manual `diskutil mountDisk` in this
  session and an earlier restart-under-live-guest run hit a usbd generation
  race; both recorded in the README.
- No flash. My `usb-linux-disk` file was removed; Y2 is back on Default guest
  USB (`owner=guest mode=ipod`, usbd `computer connected: the guest's own USB
  (ipod)`), now under `fm-package`'s lock for the FM check.
