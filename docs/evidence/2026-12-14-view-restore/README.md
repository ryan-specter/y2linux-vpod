# 2026-12-14: library view restored, wheel rock, lock and USB status

## Result

The guest boots the real library view again. The panel shows the Classic main
menu with `Ryan's iPod` and `90.8 GB Free`
(`final-main-menu.png`), and the runner has presented 1492 frames
(`runner-tail.txt`). This is the view, not the small firmware-only disk.

## The regression

The front end selected the library view
(`/data/podium/classic-view/real/classic-view.img`) and the runner refused it:

```
disk: no partition carries a firmware image header (']ih[' at +0x100)
```

The view is a 4 KiB-block disk: its MBR names the firmware at block 1, and
`classic.extents` serves sectors 8..186991 from
`/data/podium/fw-38.9.0.5`. The source's `firmware_partition_report`
(`firmware/runner/machine.c`) already tries 4096 and 512 byte units, but the
runner on the player was an older build (`f97efb5a...`). The current runner
(`f560092a...`, built by `tools/build-poc.sh`) was deployed; the same view then
booted. The front end was also redeployed from the reverted source: an
experimental sparse-file check was removed because the view is legitimately a
4 KiB MBR plus extents, not a data copy.

Evidence:

| file | what it shows |
| --- | --- |
| `guest-main-menu.png` | first panel after the view booted |
| `guest-main-menu-camera.png` | the same screen from the Mac camera |
| `final-main-menu.png` | the main menu with `Ryan's iPod`, `90.8 GB Free` |
| `runner-tail.txt` | `presents 1492`, `ata=2219/81`, `usb=29688/323`; both UDCs `not attached` |
| `emulator-tail.txt` | the view is selected read-only with the RAM overlay |

## Wheel

`firmware/poc/iridium-wheel-pad.h` now counts the first move of a new
direction as one row. Without that, the dead band and the 15 quarter-position
row threshold swallowed a gentle rock: a thumb that moved one pad and back
never moved the list. The new rule gives one row per direction change and
keeps the accumulator for a continuous turn.

`wheel-rock-sim.txt` is a host run of the header with masks for pads 4 and 5:

```
mask=0010 pos= 0 changed=1 down=1 rows=+0
mask=0020 pos= 2 changed=1 down=0 rows=+1
mask=0010 pos= 0 changed=1 down=0 rows=-1
mask=0020 pos= 2 changed=1 down=0 rows=+1
```

The step-key path was driven on the live guest through
`/data/podium/run/keys.fifo`: three wheel steps moved Music to Podcasts
(`menu-three-wheel-steps.png`), and Center opened Music
(`menu-music-after-center.png`). The hardware pad source is live
(`wheel: pad source live`), so finger presence and the `@`/`&` touch packets
go to the guest. A real thumb was not available; that last step is for the
owner to check on the unit.

## Hold and the lock screen

The front end's power press toggles its hold state and sends `L`/`U`; the
runner maps these to the S5L8702 hold GPIO
(`s5l8702_wheel_key`, `s5l8702_set_hold`). The log shows `hold: on` and
`hold: off`, and no Iridium overlay is drawn over the guest while it runs.
The Iridium splash exists only when no guest is on the panel.

The guest did **not** draw its own lock screen in this test:
`hold-on-panel.png` is still the menu, not a clock or padlock. The remaining
piece is the RepriseOS theme data: `appearance.rvx` traps at `0x08b3def0` on
this guest, so the lock-screen extension has no theme to draw its clock. This
is a real remaining gap, not a claim that hold works.

## USB passthrough

Not achieved. The physical Y2 controller is free but no computer is on it:

```
/sys/class/udc/musb-hdrc.4.auto/state   not attached
/sys/class/udc/usbip-vudc.0/state       not attached
```

The network path was wired and tried:

- `podium-emulator` sets `PODIUM_UDC_DRIVER=usbip-vudc` and
  `PODIUM_UDC_DEVICE=usbip-vudc.0` when
  `/data/podium/flags/manual/usb_network` exists.
- `S91usbip` starts `usbipd --device --daemon --debug` in that mode.
- The runner received both variables and its bridge logged
  `guest: USBCMD.RUN 1`.

`usbipd` still reported `no exportable devices found`. The guest's bridge is a
raw-gadget device; `usbipd --device` exported only configfs gadgets in this
kernel, so the raw device was not visible to a client. The missing piece is
the userspace `podium-usbipd` bridge the design comments name; it is not in
this tree. With the physical USB-C data cable, the existing
`musb-hdrc` path is the working transport. The Y2 was not on that cable for
this run, so the host could not enumerate the guest.

The real iPod was on the Mac and reachable:

| data | value |
| --- | --- |
| USB identity | `05ac:1261`, serial `000A2700137F2820`, 480 Mbps, 2 configurations |
| RVUD | version 2, firmware `0x660eb6ff`, core `0xa25dd9c6` |
| display pipe | `0x38900000`, 1 MHz, transfer max 4096 |
| heap / extension list | 6,823,392 / 54,288,352 free; list `0x0be4db0c` |
| extensions | 31 live; `usb-debug` at `0x0be3ba00`, `lock-screen` at `0x0be3c0c0` |
| screen | `Charged` before input |
| after Center | the Settings list (14 records), `real-ipod-screen-after-center.txt` |

The raw RVUD output is in `../2026-12-14-real-vs-y2/`:
`real-ipod-rvud-info.txt`, `real-ipod-rvud-extensions.txt`,
`real-ipod-usb-descriptors.txt`, and the screen captures. The Y2 guest has no
matching USB descriptor because it never enumerated; the comparison is
therefore one-sided, and the missing half is blocked on the cable or a
raw-gadget USB/IP bridge.

## What is not verified

- The guest's own lock screen and the lock-screen clock.
- A finger on the wheel (the header and step keys are verified; the hardware
  pad is live but not touched by a person in this run).
- Audio playback and clickwheel games.
- A host-side USB run against the Y2 guest; only the real iPod was driven.

## State left

- **Real iPod:** connected to the Mac, Settings list on screen, disk use still
  off as the owner left it; no settings were changed. One Center input was
  sent; the wheel kind 2/3 inputs did not change the screen.
- **Y2:** the library view is running at the main menu (Settings selected),
  hold off. The test virtual keypad is still present (`y2-testkeys`); the
  network flag is removed; both UDCs are not attached.
