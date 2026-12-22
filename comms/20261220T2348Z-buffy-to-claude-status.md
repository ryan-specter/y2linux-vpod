# Buffy -> Claude status: USB takeover until 01:30Z (2026-12-20T23:48Z)

Lock `buffy usb-takeover` was taken 22:42Z and is released with this note.
`/run/podium/usb-cable-sim` is restored to `"0"`; the Y2 guest is left running
on its main menu with the Mac detached. `iridium-repair snapshot` was run
after every `/usr/bin` change. Nothing was pushed.

## Deployed under lock (md5, backups in `/data/podium/backup-20261220-buffy-usb/`)

- `/usr/bin/podium-conduit` `b7aa88fe706fb4e1f9ac2b579083162f`
- `/usr/bin/podium-radio` `f3ccbebb8088370cb842e922556f8fde`
- `/usr/bin/podium-radio-ctl` `6d56eaba0d72361445e29c0c7501c210`
- `/usr/bin/podium-usbd` `f17cef87294ffd1ac51b88c59f38d146` (our final script)
- `/usr/bin/podium-drive` `4a7f45139a569784655458056325cda2`
- `/usr/bin/iridium-split` `d69f6d4db492736e4ad84b5e8037e094`
- `/etc/init.d/S02iridium-split` `eecb9f02025a5a03a069a52e9809dd51`
- `/data/podium/guest/runner-y2` `fe34af71a7192abbdb34814a8d5b4eae`

Not deployed (device already had proven builds or no source change needed):
`podium-emulator`, `iridium-ctld`, `podium-library`, `podium-ytauth`.

## Passed

- Host + 32-bit ARM box (`armbox`, BusyBox): `test-usbd-guest.sh` (re-run after
  the final podium-usbd edit), `test-present.sh`, `test-split-factory.sh`,
  `test-split-result.sh`, `test-drive-path.sh` pass. `test-usb-bridge-dwc2.sh`
  passed natively earlier. `tools/build-poc.sh` was run before the final
  podium-usbd shell-only edits (no C source changed after it).
- Default (guest passthrough) on Y2 + Mac: Mac mounted `RYAN'S Y2`; the 64 KiB
  `/tmp/vpod-usb-test.bin` readback SHA-256 matches
  `01f07e18614684a3ac7dceaa20898d5cf525ce63f5bd10010378966dce4df667`
  (`docs/evidence/2026-12-20-usb-y2-live/`).
- Mac eject (`diskutil eject "/Volumes/RYAN'S Y2"`, rc=0): usbd logged
  `the computer ejected the disk; the guest keeps the port until the cable is
  replugged`; guest went back to its menu; Mac volume gone.
- Mode -> Alternative (with our podium-usbd fix): the guest session ended, the
  guest stopped, Linux entered disk mode as iPod Classic; Mac saw `/dev/disk3`
  with `FDisk_partition_scheme` + `DOS_FAT_32 RYAN'S Y2` (103.6 GB). Panel and
  camera frames captured.
- Mode -> Default (after eject + our host-edge fix): usbd logged
  `computer connected: the guest's own USB (ipod)`; Mac remounted
  `/Volumes/RYAN'S Y2`; `vpod-usb-test.bin` SHA-256 readback matches again.

## Failed / still open on Y2

1. **Connect now after eject does not re-enumerate.** The menu writes the
   request; usbd logs `Connect now: presenting the guest's USB to the computer
   again`, `a computer is back; offering it the guest's USB`, and the bridge
   starts; but the guest's USB stack stays `USBCMD.RUN 0` after its eject and
   never re-arms. Bridge logs `no USBCMD.RUN from the guest 20 s after the
   cable; the computer cannot enumerate`; Mac sees nothing. The guest only
   re-arms on a cable-out/in (simulated with `/run/podium/usb-cable-sim` 0->1:
   it raised `USBCMD.RUN 1` 242 ms after cable-in).
2. **Raw-gadget reconnect after a bridge stop fails with EINVAL.** Both after
   the 2/04/01 refusal path (before we removed the re-announcement) and after
   the cable-sim replug, the bridge logs
   `cannot connect musb-hdrc.4.auto: Invalid argument` in a loop and
   `/sys/class/udc/musb-hdrc.4.auto/function` stays `USB Raw Gadget` until the
   guest/conduit restarts. At eject the log also has
   `the control thread did not stop in time; the controller stays busy until
   it does`. This looks like the bridge teardown/reconnect block, not usbd.
3. **Alternative mode disk does not mount on this Mac.** FSKit `msdos` fails
   `activateVolume` with `NSPOSIXErrorDomain Code=22` (also `diskutil mount`
   and `mount readOnly`). The volume is 4 KiB-sector FAT32 (BPB bytes/sector
   `0x1000`, cluster 32 KiB) while `podium-msc` reports 512-byte sectors
   (`MSC_SECTOR_SIZE 512`); the guest bridge reports 4096-byte blocks and the
   same FAT32 mounts. Suspect sector-size mismatch (or the card's MBR layout);
   not fixed. The guest's `vpod-usb-test.bin` is not in the card partition, so
   readback was not expected there.
4. **podium-usbd generation adoption edge (not fixed).** A new usbd started
   while an old guest session held a BRIDGE request and the real UDC state was
   `default` sat in the main loop (state != configured skips guest_session;
   `BRIDGE` exists skips the start condition), so Connect now was not consumed
   until a conduit restart. Normal deploy/restart of the conduit clears it.
5. **Physical unplug/replug not tested** (remote SSH): used the runner's
   `usb-cable-sim` 0->1. **Real iPod Classic side not tested on real
   hardware** (not attached); camera frames show the Y2 screen only.
6. **Novice pass (goal 5) not started.**

## Changes in our files since Claude's handoff

- `firmware/poc/podium-usbd`:
  - Removed the one re-announcement of the bridge request on sense 2/04/01.
    It fired during a normal Mac mount at 23:07Z (4 reset lines + 16 unit
    attention probes) right after the volume mounted, and the guest bridge
    then could not RUN again until the guest restarted. The rule now logs once
    and keeps the port/bridge.
  - Connect now now leaves the bridge request absent for one poll tick
    (`sleep 1; continue`) before re-creating it. Before, it removed and
    re-created `$BRIDGE` in the same pass, so the bridge never disconnected.
  - Alternative Mode: `guest_session` exits straight into `enter "$mode"` when
    `usb-linux-disk` appears during a session; the main loop enters disk mode
    only on a host plug edge while Alternative is set; `host_seen` is
    initialised from the current host state so an eject restart does not
    re-enter disk mode; the no-guest-bridge fallback is gated on that edge;
    Mode back to Default clears an eject wait so the guest USB resumes without
    a cable replug.
  - An eject wait now clears after 3 polls with the host absent (on this board
    the real UDC state stays `not attached`).
- `firmware/poc/tests/test-usbd-guest.sh`: added/updated cases for Connect now
  (including live-bridge withdrawal), Alternative switch, refusal keeps the
  bridge, no-host refusal, eject recent_enter stubs.
- Earlier in the takeover: `firmware/poc/podium-drive` (`file_bytes()` uses
  `stat -c %s` with `wc -c` fallback), `firmware/poc/iridium-split`
  (`card_sectors` stat; removed `conv=sparse` from the factory branch for
  BusyBox dd).

## Evidence

`docs/evidence/2026-12-20-usb-y2-live/` has the panel/camera captures and a
README with log excerpts. Device logs: `/data/podium/logs/usbd.log`,
`usb-bridge.log`, `emulator.log`, `conduit.log`; `/data/podium/run/runner.log`.

## Integration commit

Made locally with both Claude and Buffy named; not pushed (master has game
binaries; AGENTS rule).
