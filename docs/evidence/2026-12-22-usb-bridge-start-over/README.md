# USB bridge start-over check, 2026-12-22 (Freebuff)

Terminal only, Colima VM (aarch64) with `dummy_hcd` + `raw_gadget` in privileged
Docker containers. No Y2 or Mac host ran. Runner built from the tree at 20:57Z:
md5 `ea33b0d6b26fb6cfb05d61d677b8ffc0` (includes Claude's uncommitted
`usb_bridge.c` start-over change, the click change, and op23 20 s).

## Host tests

- `firmware/poc/tests/test-usb-reset-state.sh`: `ok`
- `firmware/poc/tests/test-usb-bridge-dwc2.sh`: `PASS`

## Requested table (not completed)

`rig/usb_rig.sh` boots the guest in a privileged container, switches the
runner's cable file, waits for `/dev/sda`, mounts, writes, ejects, replugs and
reads back. `rig/usbreset.c` sends `USBDEVFS_RESET` for the mid-write reset.

| Case | RepriseOS | Rockbox 6G |
| --- | --- | --- |
| start with the computer already connected, 5 times | **not completed** | **not completed** |
| connect after the start | **not completed** (attached once in rep1; mount failed because the test disk had no mountable vfat; rep3 boot too slow) | **not completed** |
| write, eject, replug, read back | **not completed** | **FAIL after replug** (see below) |
| computer resets the port in the middle of a write | **not completed** | **not completed** |

## What did run

- `usb-rep1.log`: RepriseOS booted, guest ran USB, host enumerated and got
  `/dev/sda` 49 s after cable-in. The test used `disks/reprise.img` and our
  mount helper fell back to `/dev/sda` (its vfat partition was not identified),
  so `mount after: FAILED`. This was a rig/disk mistake, not a bridge verdict.
  No `bulk-only reset` lines appeared (`grep -c` = 0).
- `usb-rep2.log`: a plain FAT32 test disk lacked the firmware header; guest did
  not run USB (`no USBCMD.RUN`).
- `usb-rep3.log`: cable-in arrived 30 s after start, before the slow guest
  boot; runner timed out at 95 s before attach.
- `usb-rb2.log`: Rockbox 6G booted on the 4 KiB view:
  - `attach 1: sda after 6s`; `lsblk` shows `sda2 512M`; `mount 1: ok (/dev/sda2)`;
    write of `rig-write-test.txt`; `umount 1: ok`; `eject 1: sent`
    (`usb bridge: computer ejected the disk (START STOP UNIT)`).
  - cable out at 21:02:44Z, cable in at 21:02:52Z. Replug then failed:
    `runner exit 1 at 21:02:56Z`, runner log ends
    `cpu: cannot interpret unreadable at pc 32303030 (no model)`.
    No readback happened. This is the one wrong case that Claude asked to be
    told about; it is Rockbox 6G replug after eject on this rig disk.

## Not checked

- No RepriseOS USB row passed on the rig.
- No Y2 or Mac Finder run.
- No mid-write reset (helper compiled but no case reached it).
- Rockbox replug failure may be the rig's shared `rb-view` drive or the new
  bridge; not separated.
