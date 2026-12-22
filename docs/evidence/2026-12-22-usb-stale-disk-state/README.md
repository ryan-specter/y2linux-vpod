# A killed runner's disk state no longer blocks the next USB session; Rockbox HID through the bridge

Terminal only: USB rig (Colima VM, `dummy_hcd` + `raw_gadget`, the computer
is the VM's own Linux USB host). Nothing here ran on the Y2 or with a Mac.

## The fault

The USB bridge writes `/run/podium/guest-usb-disk` while the guest's disk is
ready, so the front end's wedge guard leaves the "Connected" screen alone.
The bridge also read that file to decide whether a bus reset from the
computer was a sync host's own retry during a mounted session, and kept such
resets from the guest.

A runner that is killed (the wedge guard, a forced stop, a crash, or a rig
script's `pkill`) never removes the file. The next runner then treated the
computer's first bus resets as mid-session retries and withheld them. The
guest's controller never re-armed endpoint 0 after the reset, so every
`GET_DESCRIPTOR` timed out, and nothing enumerated until the cable was
pulled. Found on the rig after a Rockbox HID probe killed its runner.

## The change (9d5a046)

- The reset rule reads `g_disk_on`, the state this runner last set, not the
  file.
- The runner's first `usb_bridge_poll()` removes a file an earlier runner
  left, whether or not a cable is in, so the wedge guard also stops trusting
  it.
- The file is still written for the front end as before.
- `firmware/poc/tests/test-usb-reset-state.sh` pins the rule. It fails on
  the previous `usb_bridge.c` and passes on 9d5a046.

## A/B: stale file planted, cable in, Rockbox 6G

`rig/rb-stale-ab.sh` plants the file and then boots Rockbox 6G on the
drive's 4 KiB-block view.

| Runner (md5) | Attach | Resets withheld | Resets passed to guest | Descriptor timeouts | Faults |
| --- | --- | --- | --- | --- | --- |
| previous `7d6f38b8…` | none in 60 s | 5 | 0 | 11 | 0 |
| 9d5a046 `d937991a…` | 3 s | 0 | 2 | 0 | 0 |

Outputs: `rig/old-stale-cable-in.txt` with `rig/old-stale-run-excerpt.txt`,
and `rig/fix-stale-cable-in.txt`.

With the cable out at start (`rig/rb-stale-nocable.sh`), the file was gone
12 s after the runner started. On cable-in the guest attached in 2 s, and the
computer's bus reset reached it (`rig/fix-stale-cable-out.txt`).

## Both firmwares, Passthrough (Default), on 9d5a046 (rule 2a, row R0.24)

Each run starts from a stale file: attach, mount, write, eject, cable out,
cable in, attach again, mount, read the write back.

| Firmware | First attach | Replug attach | Readback after replug | Faults |
| --- | --- | --- | --- | --- |
| RepriseOS (gap layout, 256 MiB) | 45 s | 4 s | 00:05:02Z | 0 |
| Rockbox 6G (4 KiB-block view, 512 MiB) | 5 s | 3 s | 00:05:53Z | 0 |

Outputs: `rig/fix-reprise-cycle.txt`, `rig/fix-rockbox-cycle.txt`, and the
bridge lines in `rig/fix-*-run-excerpt.txt`.

RepriseOS's first attach is boot time: the pull-up came 39.4 s after the
cable, against 17.6 s on 2026-12-21. The previous runner, run right after
under the same load, took 36.9 s (attach 43 s). The Mac's load average was
about 5 at the time, with GitHub Desktop using about 2.5 cores. So the slower
boot is the machine, not the change.

## Rockbox HID through the bridge (row R2.5)

`rig/rb-hid-probe.sh` boots Rockbox 6G with the cable in, then lists the
computer's view of the device:

- **Interfaces.** Rockbox 6G presents mass storage (`08/06/50`, bound to
  `usb-storage`) and HID (`03/01/01`, bound to `usbhid`, `/dev/hidraw2`).
  The report descriptor is in the output.
- **Keys.** The probe sends five button taps through the runner's key input
  and reads the hidraw node. The computer received ten 5-byte reports,
  report ID 2 (consumer control):

  | Tap | Report | Usage |
  | --- | --- | --- |
  | Play | `02 cd 00 …` | Play/Pause |
  | Play | `02 cd 00 …` | Play/Pause |
  | Next | `02 b5 00 …` | Scan Next Track |
  | Previous | `02 b6 00 …` | Scan Previous Track |
  | Menu | `02 b7 00 …` | Stop |

  Each press is followed by its release, `02 00 00 …`. This is Rockbox's
  multimedia HID mode.
- **Long press.** In the first probe, on the previous runner, each key was
  held for 0.4 s. The Play hold sent `02 b7` (Stop), Rockbox's long-press
  action. Next, Previous and Menu sent nothing when held that long:
  Rockbox maps them on a short release only
  (`rig/old-rockbox-hid-hold.txt`).

Output: `rig/fix-rockbox-hid.txt`.

## Other checks

- `test-usb-bridge-dwc2` PASS.
- The seven UI and drive tests PASS on a clean export of 8b11b64 plus this
  change.
- `usb_bridge.c` compiles clean for ARM at `-Wall -Wextra`.
- `tools/hwmap check` PASS (191 rows).

## Not verified

- Nothing ran on the Y2: SSH refused, then no ping.
- Not tested with a Mac host: neither Finder's mount nor macOS's HID
  handling.
- No camera frame.
- iTunes sync is not part of this check.
