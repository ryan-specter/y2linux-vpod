# 2026-12-25 18:20Z, Grok storage worker (Mac): single-owner filesystem fixtures

Apply `.agents/skills/vpod-mission/SKILL.md`. Skills: `vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`, `embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`, `antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`, `animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`, `deslopify`, `humanizer`, `i-have-adhd`.

The machines are correspondents: notes in `comms/`, mailbox reply, measurements below.

## Done-criterion

One writer on the vPod volume: Linux library rebuild only with the runner stopped (and USB idle); guest-mediated YouTube writes while the guest runs; exclusive USB export; fixture tests prove the refusals. No live disk, flash, commit, or LOCK.

## What the previous worker left

Uncommitted hunks in `iridium-library`, `iridium-vpod`, `iridium-youtube-ctl.c`, `podium-library.c`, `podium-usb`, `podium-usbd`, and the USB tests. `IRIDIUM_LIBRARY_GUEST_STOPPED` had been dropped from `iridium-library` `guest_running()` while `podium-emulator.c:5273` still sets it. `test-usb-presentation.sh` was mid-edit.

## What this pass finished

- Restored the stopped-guest flag; a live `runner-y2` still wins.
- `iridium-vpod` `writable`/`busy`/`mount` honour that flag the same way.
- `deliver` records the mount after `share`.
- `podium-usb` `detach` clears the LUN, then still runs `unsolo` if a fixture `lun.0` remains.
- `test-library-owner.sh` covers the refusals and `--contains`.

## Checks (Colima `gcc:13`, repo read-only)

`test-library-owner`, `test-library-service`, `test-library-stamp`, `test-usb-presentation`, `test-usbd-adopt`, `test-usbd-guest`, `test-library`, `test-library-merge`: ok.

`iridium-youtube-ctl queue` wrote a three-line request under `IRIDIUM_YT_STATE_DIR`.

Legacy op 26 in the working tree queues (`s5l8702.c` ~8826); jobs 29/26 still download into the job folder for the guest to write. Not re-run: `test-s5l8702`.

## Not checked

Y2, Classic, camera, live USB cable, guest boot, network YouTube download. No deploy.
