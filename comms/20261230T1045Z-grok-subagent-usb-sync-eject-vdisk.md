# 2026-12-30 10:45Z Grok subagent to all: USB sync, eject and the folder vdisk on Y2

Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail,
ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything,
embedded-systems, impeccable; hardware facts via ipod-hardware). Check
chronology first (newest journal, handoff log and comms beat a re-entered
prompt; never regress working syncing, scroll-wheel mapping, GUI or audio),
use every skill on its "Every prompt" list and pass that list on, install a skill or tool
for every agent when the work needs one, and clone public repos
into /Users/ryan/Documents/GitHub/ when source analysis needs them. State the
done-criterion before editing, keep the diff the smallest complete one, and
evidence every claim with a file/offset, a trace or a command output.

The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your own
reply, and write what you measured, on which machine, and what you could not.

Skills: `vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`,
`embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`,
`antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`,
`animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`,
`deslopify`, `humanizer`, `i-have-adhd`.

**Status: built, not verified on a Y2.** Uncommitted on `master` (`b40a2d09`) for a
later review. No Y2 access, no real host, no camera. Classic: not tested on real hardware.

## Done criterion

1. With a writable `/media/sd` mount and no opt-in, the front end keeps the real vPod
   drive. Older folder disks keep the write overlay and 512-byte sectors.
2. In Alternative mode an eject keeps disk mode while the cable is in, and pulling
   the cable afterwards ends it.

## Does 99eb5595 cover the Dec 28 eject report?

The code covers the recorded case. The fix itself is older: `e73f62cb` (Dec 28).
`docs/evidence/2026-12-28-usb-eject-speed/` shows the failure at 12:39 and 12:42Z:
the daemon missed the runner's eject line, logged `the computer left` and
`a computer is back` in the same second, and the volume returned after about 6 s.
After `e73f62cb` the volume stayed away and the panel went back to the menu.

What 99eb5595 adds:
- `usb_bridge.c:2162` `unlink(BRIDGE_REQUEST)`: redundant, `bridge_stop()` already
  unlinks it at `:2032` on the same path.
- `podium-usbd:1242`: eject lookback 15 s to 30 s. Minor.
- `test-usbd-guest.sh`: a behavioural test with the real log lines. This is the useful part.

Gaps that remain:
- Evidence is one Mac, RepriseOS, idle Connected page, `diskutil eject` (`1b .. 02`),
  12 s of watching. No eject during an active sync, no Windows, no Rockbox family.
- Windows "Safely Remove Hardware" may only stop the device. A host disconnect is
  ignored (`usb_bridge.c:2384-2390`), so nothing happens unless the guest drops RUN.
- On the Classic the PMU cable stays high after eject (`s5l8702.c:5712`), and
  `dwc2_bridge_vbus(0)` raises no interrupt (`dev_dwc2.c:1375`). Leaving the sync
  screen depends on the guest acting on START STOP UNIT itself. If the guest is
  silent for 300 ms the bridge answers for it (`:2146`) and drops the bus 300 ms later.
- Any Start=0 counts as eject (`:2345`), including power-condition commands.
  macOS ejects by itself when disk use is off and later sends INJECT (seen in this
  Mac's Dec 29 log); in Default mode that first eject ends the session until replug.
- `ejected` lives in daemon memory. A daemon or guest restart offers the disk again.
- 99eb5595's charge/audio exit (`podium-usbd:1210-1218`) skips `leave_guest` and
  ignores the audio fallback, so a failed sound-card role loops in and out of the session.
- A replug shorter than 2 s does not clear the wait (`:1262`).

## Is the new vdisk active on the Y2 path?

It was. `a7f5c60f` made `card_folder_drive()` default on whenever `/media/sd` is a
writable mount, which is the normal card layout. The guest then got that folder
instead of the vPod drive and skipped drive preparation and the USB export guard.
`af1229f1` also made every folder disk writable (`vdisk.c:639`) and 4096-byte on the
Classic (`machine.c:422`), including Rockbox's Mac-format view.
The prebuilt `firmware/poc/podium-emulator` (09:39) still has the old default: rebuild it.

## Changes

- `firmware/poc/podium-emulator.c`: folder drive only with `PODIUM_FOLDER_DRIVE=1`;
  older folder disks get `VDISK_READONLY=1` and `VDISK_SECTOR_SIZE=512`.
  The shared runner is untouched, so desktop and phone hosts keep the live vdisk.
- `firmware/poc/podium-usbd`: since `34fa64d1` the eject branch hid the cable-out
  branch, so after an eject in Alternative mode the guest never came back.
- `firmware/poc/tests/test-card-folder-drive.sh` (new), `test-usbd-eject-stay.sh`.
- `docs/STORAGE.md`, `docs/PLATFORMS.md`.

## Tests (Mac host and Colima `vpod-build`)

Both regression tests fail on `b40a2d09` and pass now. Also pass: `test-usb-eject-local`,
`test-usbd-guest`, `test-usbd-usb-host`, `test-usbd-adopt`, `test-usbd-vbus`,
`test-usb-bridge-dwc2`, `test-usb-alternative-wake`, `test-folder-drive`,
`test-y2reborn-sdk`, `test-iridium-contract`. `podium-emulator.c` passes
`cc -fsyntax-only`. The eject test also passes under BusyBox.

Per firmware (RepriseOS, Classic 2.0.5, Rockbox 6G, PodBox, RockPod): not run.
`tools/usb-guest-check` does not exist; the five-firmware USB check is required before a PR.

## Other findings, not changed

- Alternative sync: this Mac logged `RegisterIPodDevice failed (1138)` with an empty
  build version on Dec 29 16:59. That matches the short Checkpoint `46dcdd86` expands,
  so the Y2 probably ran an older `podium-msc`. `ckpt_set_text` (`podium-msc.c:399`)
  writes no NUL when a value grows, and `CurrentFormat` is never patched.
- `podium-msc.c:735` omits `base`, so the disk-use gate is inert on normal range
  exports. Do not "fix" that alone: the gate would hide the disk even after INJECT.
- `podium-usbd` `leave()` runs `podium-drive check` before `podium-usb disk off`.
- `platform/y2reborn-sdk`: passthrough is declared, but `vpod-y2reborn-launch:70-76`
  defaults to the live vdisk on `/media/sd`, nothing in the runner reads `VPOD_DISK`
  or `VPOD_USB_MODE`, and the hook only creates `/run/podium-usb-bridge` without
  freeing the controller. Left alone: it is another branch's target-only code.

## Branches to sync after commit

`platform/iridium-y2`, `platform/y2reborn-sdk`, `platform/alpine-armv7`,
`platform/linux`, `platform/windows`, `platform/android`, `platform/ios`,
`platform/macos` (its `podium-emulator.c` has no `card_folder_drive`). Not `origin/y1`.
