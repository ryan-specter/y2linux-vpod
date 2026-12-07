# The hardware probe on a real Classic

`tools/classic-hwprobe` builds `hwprobe.rvx`, a RepriseOS extension that answers
read-only instrumentation requests on the iPod's own USB port.
`tools/classic-probe` is the host side. Nothing here writes flash.

The built artifact is `firmware/.cache/classic/hwprobe.rvx` (6,104 B, sha256
`7261e481f023ff8c9266d23bed8fd2b6d879124a6b8eeb5953cebbd7df6f59fb`). It is a
file in `/Reprise/Extensions/`; RepriseOS loads it at boot and it is off until
it is turned on in Settings > Extensions.

## What the device exposes

Measured on the attached 120 GB Classic (`lsusb -v -d 05ac:1261`,
2026-12-07):

| field | value |
|---|---|
| id | `05ac:1261`, bcdDevice 0.01 |
| strings | "Apple Inc." / "iPod" / serial `000A2700137F2820` |
| configurations | 2 |
| config 1 | one interface, class 8/6/80 (mass storage, SCSI, bulk-only), two bulk endpoints |
| config 2 | `iPod USB Interface`: audio control, audio streaming (two alternate settings), HID |

The extension binds ten named sites plus one raw display site. The vendor read
call after `bmRequestType 0xC0` and the no-data setup dispatch both read the
8-byte setup packet at `usb_context+0x90`; the vendor read's data buffer pointer
is at `usb_context+0xB4`. Its requests are in the vendor range above Apple's
own `0x40`.

## Protocol

| request | direction | meaning |
|---|---|---|
| `0xD0` `PING` | IN | 44-byte `struct hwprobe_info`: magic "VPOD", flags, 1 MHz timestamp, ring level, dropped count, trace mask, peek address, snapshot address/size/count |
| `0xD1` `SET_ADDR` | OUT | sets the peek cursor to `(wValue << 16) \| wIndex` |
| `0xD2` `PEEK` | IN | up to 64 bytes at the cursor, then advances |
| `0xD3` `DRAIN_RING` | IN | up to two 24-byte events from the 2048-entry ring |
| `0xD4` `CONTROL` | OUT | `wValue` selects snapshot, trace mask, clear ring, charge-only, or flush to disk |

`PEEK` accepts DRAM (`0x08000000..0x0C000000`), IRAM
(`0x22000000..0x22040000`), the boot ROM window when it is mapped, and the
peripheral window. It refuses a range that contains a known read-to-clear
register (VIC address, ATA PIO data, wheel RX, UART RX, I2C data). A snapshot
stores a sentinel word for each side-effecting register instead of reading it,
and never reads a block whose clock gate has not been proven: LCD, GPIO, DMAC0,
I2C0 and the ATA block carry a `0xDEAD0C10` word instead.

## Charge-only

The iPod's mass-storage function is configuration 1. With charge-only set, the
extension declines `SET_CONFIGURATION(1)` and leaves configuration 2 and EP0
control live, so the cable carries no disk and the host can poll the instrument
or select configuration 2 itself. `tools/classic-probe mode live` performs that
switch.

Two ways to set it:

- write `charge-only` (or `msc`) to
  `/Reprise/Data/Extensions/hwprobe/mode.txt`; the extension reads it when it
  loads and when disk mode exits;
- send `0xD4` with `wValue 4` and `wIndex 1` (or `0`) while configuration 2 is
  selected.

The `HW Probe Charge-Only` row in Settings does the same and persists.

## Rotating on-disk log

The RAM ring holds 2,048 events (48 KiB). When the ring is at least 75% full,
the one-second poll writes the oldest events to a segment, at most once every
ten seconds; a host `0xD4` flush (`control flush`) and the pre-disk-mode hook do
the same on demand. The pre-disk-mode hook waits (bounded) for a timer flush
already in flight before its own synchronous write, so the volume is not
released mid-segment. The extension writes `snapshot.bin` (tagged `HWPS` header
plus blocks) only when a new host-requested capture is pending, using a stable
copy taken under the interrupt guard, and rotates eight trace segments,
`trace.0.bin`..`trace.7.bin`.

Each segment is a 28-byte version 2 header followed by events:

| field | meaning |
|---|---|
| `magic` | `HWTR` |
| `version` | 2 |
| `ts_us` | flush time |
| `count` | events in this segment |
| `dropped` | events overwritten in the RAM ring |
| `seq` | monotonic flush sequence, low bits select the file |
| `first_ts` | timestamp of the first event |

A full segment holds at most 340 events (28 + 340×24 = 8,188 bytes); eight
segments keep the last ~64 KiB / 2,720 events on the FAT32 volume. The
extension deletes all old segments when it loads, so the disk holds only the
current session; the first segment's `seq` above 0 means earlier flushes of
this session were already overwritten. A flush consumes exactly the events
it wrote; a torn write deletes the segment and leaves the ring unchanged for
the next try. `seq` resets at boot, so the disk keeps the last eight flushes of
the current session.

`classic-probe pull` reads every `trace.*.bin` (and a legacy version 1
`trace.bin` if present), orders them by `seq`, reports sequence gaps, a
`first=N` window overflow and any `truncated=N` segment, and writes one
`trace.jsonl`. A gap means a
segment file is missing; `first>0` means more than eight flushes happened
since the oldest segment was written, so the earliest events were overwritten
on disk.

## What each hook proves

| site | event | proves | does not prove |
|---|---|---|---|
| `USB_HandleVendorDeviceRead_call` | `USB_SETUP` | the host's `0xD0..0xD4` read reached the OS vendor handler, with its setup bytes and length | that the request was answered (the reply is the host's evidence) |
| `USB_DispatchNoDataRequest_call` | `USB_SETUP` | every no-data setup the OS dispatches, including `SET_CONFIGURATION`; the charge-only decline happens here | anything about a control transfer with a data stage that does not reach this path |
| `InputWheel_ConsumeMotionAndExtra_entry` | `WHEEL` | the wheel driver consumed motion/button input, with its return value | the physical wheel position (the driver has already processed it) |
| `UI_ProcessMessage_call` | `UI_MSG` | the UI queue serviced a message, with the first four message words | that the message drew anything |
| `DisplayPipe_Init_SetGammaTables_call` | `DISP` | the display pipe was initialised and its gamma tables set | a frame on the panel |
| raw `display_layer_commit` (`0x08112530`, BL to `DisplayLayer_Commit`, argc 2; bound at runtime, so a build mismatch omits only this event) | `DRAW` | a display layer was committed with its layer pointer and flags, with DISP+0x08 at that moment | per-pixel GRAM/LCD writes |
| `AudioOutputQueue_Get_call` | `AUDIO` | the OS pulled PCM from the output queue (sampled every 64 calls) | that the speaker made sound |
| `MediaPlayer_Event_entry` | `PLAYER` | a player state event was delivered | the media file's content |
| `SystemUI_HandleHoldChange_call` | `HOLD` | the hold switch changed, with the GPIO word | PMU charger/battery events |
| `System_PrepareDiskMode_ReleaseVolumes_call` | `DISKMODE` | the OS reached disk-mode release; this is where the flush runs | the host's view of the volume |
| `DiskModeExit_PopToMainScreen_call` | `DISKMODE` | disk mode exited; `mode.txt` is re-read here | that the new mode is already active |

This probe is read-only and observes; it does not inject input. Automated
input belongs either in the core UI queue (a named site at the UI post/process
functions) or in the Y2 front end's evdev path, which already turns wheel and
key events into guest input. A DFU-resident analyzer is the separate boot-ROM
payload path: it can read RAM from DFU but cannot serve OS telemetry, because
the OS is not running yet.

Two limits are properties of the supported RepriseOS 2.4 hook set, not missing
code in this extension:

- **Per-pixel GRAM/LCD writes** have no named site. The layer commit above and
  the snapshot's DISP registers are the closest observation (the snapshot
  deliberately returns a sentinel instead of reading the LCD block). A per-pixel
  trace needs a core site at the LCD write (`lcd_wdata`) or the PL080 DMA
  completion, added to RepriseOS's site table so every extension can share it.
- **PMU register and interrupt events** have no named site either. The hold and
  wheel hooks cover the user-visible button path; a PMU trace needs a core site
  at `PMU_ReadMemory`/`PMU_WriteMemory` (0x082dc2e8/0x082dc5e4 in the unpatched
  2.0.5 image) or at the PMU interrupt handler, again in the core site table.
- The raw display site is bound at runtime to the exact BL word at
  `0x08112530` in the installed Reprise image (`0xEB0009AB`, a call to
  `DisplayLayer_Commit`). A different Reprise build refuses that one binding
  (`RV_CONFLICT`) and the extension logs the result as a second `BOOT` event;
  the named hooks still load and only `DRAW` is absent. Swap the address/word
  for that build to get layer commits back.

## Build

```sh
make -C tools/classic-hwprobe check
make -C tools/classic-hwprobe SDK=/path/to/rvx-sdk
firmware/poc/tests/test-hwprobe.sh
```

`make check` runs the host framing/ring test. `test-hwprobe.sh` checks the
extension/host constants, decodes a synthetic info/snapshot/event capture,
decodes two rotating segments and calls `classic-probe pull` on them, installs
the built rvx into a synthetic mounted volume with `--reboot`, toggles
`charge-only`/`msc` through `mode.txt`, and rebuilds the rvx when the SDK and
cross compiler are present.

## Install

### Normal boot (the Rockbox/Reprise bootloader is present)

This is the path for this unit and needs **no DFU**.

1. Boot the player normally so Rockbox/RepriseOS runs. Its FAT32 volume must
   appear as a mounted disk; the extension cannot be installed from DFU,
   because DFU exposes no filesystem.
2. `python3 tools/classic-probe install --reboot` (or `--mount /path`).
   It copies to `/Reprise/Extensions/hwprobe.rvx.new`, flushes, verifies the
   SHA-256, renames it to `hwprobe.rvx`, syncs, and only then writes
   `iPod_Control/Device/RepriseReboot1.req` for the reboot. A failed copy
   leaves any previous extension intact.
3. In Settings > Extensions, turn **HW Probe** on. An installed extension is
   off until enabled; it is loaded only at boot.
4. After the reboot, `python3 tools/classic-probe ping` must return magic
   `VPOD`. That is the first proof the extension is loaded.

### DFU (only when normal boot is impossible)

DFU is a boot-ROM mode with no disk. It is not an install path for this
extension. It is used only to restore a bootloader to a unit that has none;
after that the unit boots normally and the steps above apply. On a unit with
the Rockbox/Reprise bootloader already in place, DFU is unnecessary.

The unit attached during this work is in bootrom DFU (`05ac:1223`, serial
`87020000000001`), so its volume is not mounted and the install is pending.
The installer's cached bundle is RepriseOS 0.5.1; the extension's named sites
come from the core table, and the one raw display site is bound at runtime, so
a layout change in 0.5.1 would omit `DRAW`, not stop the module. It
must be unplugged and reconnected (or reset with Menu+Select and released
before the Apple logo) so the Rockbox/Reprise bootloader runs before
installing.

## Host commands

| command | | |
|---|---|---|
| `ping` | identity, flags, ring and snapshot state |
| `peek ADDR LEN` | read a range now |
| `snapshot` | ask for a fresh MMIO/SysInfo snapshot and decode it |
| `stream` | poll the ring and print events |
| `mode live/msc/charge-only/normal` | switch USB configuration or charge-only |
| `control flush` | ask the extension to write its buffers |
| `pull` | decode `snapshot.bin` and every `trace.*.bin` from a mounted volume |

## Measured status

- The extension builds (6,104 B, sha256 above); `make check` passes; the host
  framing, synthetic decode, rotating-segment decode, `pull`, synthetic-mount
  install and `mode.txt` switch tests pass.
- The attached unit's descriptors and both configurations were measured as
  above.
- A copy of an earlier build was installed in `Reprise/Extensions` while the OS
  was already running. A `ping` in that session returned
  `libusb error -9: Pipe error`: the stock vendor handler stalls a request it
  does not answer, and the extension was not loaded in that running session
  (extensions load at boot and are off until enabled).
- The current build has not been copied: the unit is in DFU, not mounted. It
  needs one normal boot, `install`, Settings > Extensions enabled, and a
  reboot.
- Not yet observed on hardware: the `PING` reply, charge-only blocking the
  mass-storage configuration, the raw display site loading, and a decoded
  on-device snapshot or rotating trace. The live `0xD4` switch is code-only
  until the extension is loaded; the file-driven `mode.txt` path is exercised
  against a synthetic mount.

## Limits

- EP0 polling is control-transfer paced; the ring is for boot, USB setup,
  wheel, UI, display, audio and player events, not a full bus capture. Bulk
  traffic needs the host-side USB/IP or usbmon path.
- The setup log covers requests that reach the no-data dispatch and vendor
  reads. A control transfer with a data stage is only visible if it reaches
  those paths.
- The extension is read-only by construction: no flash path, no NOR command,
  no firmware write. The only writes are `snapshot.bin`, `trace.N.bin` and the
  setting in its own data folder.
