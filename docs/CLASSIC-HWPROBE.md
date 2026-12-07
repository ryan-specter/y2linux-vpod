# The hardware probe on a real Classic

`tools/classic-hwprobe` builds `hwprobe.rvx`, a RepriseOS extension that answers
read-only instrumentation requests on the iPod's own USB port.
`tools/classic-probe` is the host side. Nothing here writes flash, and DFU is
not needed: the extension is a file in `/Reprise/Extensions/` and RepriseOS
loads it at boot.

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

Among its ten hooks, the extension binds the vendor read call after
`bmRequestType 0xC0` and the no-data setup dispatch. Both read the 8-byte
setup packet at `usb_context+0x90`; the vendor read's data buffer pointer is at
`usb_context+0xB4`. Its requests are in the vendor range above Apple's own
`0x40`.

## Protocol

| request | direction | meaning |
|---|---|---|
| `0xD0` `PING` | IN | 40-byte `struct hwprobe_info`: magic "VPOD", flags, 1 MHz timestamp, ring level, dropped count, trace mask, peek address, snapshot address/size/count |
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

## On-disk log

`0xD4` with `wValue 5` asks for a flush; the extension also flushes when the OS
enters disk mode, before the volumes are released. A flush writes
`snapshot.bin` (tagged `HWPS` header plus blocks) and `trace.bin` (`HWTR`
header plus events) in the extension's data folder. `classic-probe pull`
decodes both from a mounted volume. Each flush persists the oldest unread
events that fit in 8 KiB and consumes exactly the events it wrote; the rest
stay in the ring.

## Build and install

```sh
make -C tools/classic-hwprobe check
make -C tools/classic-hwprobe SDK=/path/to/rvx-sdk
python3 tools/classic-probe install --reboot
```

`install` copies to `/Reprise/Extensions/hwprobe.rvx`, checks the SHA-256,
writes `iPod_Control/Device/RepriseReboot1.req` when asked, and can eject.
RepriseOS loads extensions at boot, so a copy made while the OS is running is
not loaded until the next start, and an installed extension is **off until it
is turned on in Settings > Extensions**. The extension allocates a 48 KiB event
ring and an 8 KiB snapshot buffer; if either allocation fails it still loads,
but the affected path reports no data.

## Host commands

| command | |
|---|---|
| `ping` | identity, flags, ring and snapshot state |
| `peek ADDR LEN` | read a range now |
| `snapshot` | ask for a fresh MMIO/SysInfo snapshot and decode it |
| `stream` | poll the ring and print events |
| `mode live/msc/charge-only/normal` | switch USB configuration or charge-only |
| `control flush` | ask the extension to write its buffers |
| `pull` | decode `snapshot.bin` and `trace.bin` from a mounted volume |

## Measured status

- The extension builds and its host framing test (`make check`) passes.
- The attached unit's descriptors and both configurations were measured as
  above.
- A copy of an earlier build was installed in `Reprise/Extensions` while the OS
  was already running. A `ping` in that session returned
  `libusb error -9: Pipe error`: the stock vendor handler stalls a request it
  does not answer, and the extension was not loaded in that running session
  (extensions load at boot and are off until enabled).
- The rebuilt extension has not been copied yet: the unit was unplugged
  before the copy. It needs one reconnect, `install`, Settings > Extensions
  enabled, and a reboot.
- Not yet observed on hardware: the `PING` reply, charge-only blocking the
  mass-storage configuration, and a decoded on-device snapshot or trace.

## Limits

- EP0 polling is control-transfer paced; the ring is for boot, USB setup,
  wheel, UI, display, audio and player events, not a full bus capture. Bulk
  traffic needs the host-side USB/IP or usbmon path.
- The setup log covers requests that reach the no-data dispatch and vendor
  reads. A control transfer with a data stage is only visible if it reaches
  those paths.
- The extension is read-only by construction: no flash path, no NOR command,
  no firmware write. The only writes are `snapshot.bin`, `trace.bin` and the
  setting in its own data folder.
