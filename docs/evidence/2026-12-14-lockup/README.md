# The 20:07 lock-up, the two iPods on one Mac, and RepriseOS USB Debug

2026-12-14, 20:04Z to 20:35Z. Owner report: "as of 20:07 UK time the device is
completely locked up". The Y2 answered Wi-Fi SSH the whole time, so everything
below was read from the player or from the Mac while it looked dead.

Every claim names the command or the file it came from. Nothing here was
inferred from an earlier summary.

## 1. The lock-up is not a crash: the guest stopped answering its wheel

| Time (UTC) | Observation | Source |
|---|---|---|
| 20:05 | guest time `gt=689575ms` climbing, `presents 1562` unchanged | `/data/podium/run/runner.log` |
| 20:06 | panel shows the guest's Settings list with Wi-Fi highlighted and the right pane reading `Wi-Fi Networks` | `panel-2008.png` |
| 20:06 | `hold=1`, backlight 1 of 32 | runner status line, `/sys/class/backlight/y2-backlight/brightness` |
| 20:08 | `hold=0` after one `U` byte to `/data/podium/run/keys.fifo`, so the front end and its key path were alive | runner status line |
| 20:08 | eight `e` bytes (wheel down) changed nothing: same panel, `presents 1562` | `panel-after-down.png` |
| 20:08 | `pc=0be16e7a cpsr=00000033` (SVC, I and F clear), ~600 K instructions/s, IRQs climbing | runner status line |

So the machine was running, the front end was running, and the guest's UI task
had stopped reading the wheel. The guest had also asked for backlight level 0
(`backlight: level 0` in the runner log), which is why the panel looked black.

**A restart fixed it.** `/etc/init.d/S90conduit restart` brought up new
processes, the guest booted to its main menu, and one `e` byte moved the
selection from Music to Videos (`panel-after-restart.png` → `panel-one-down.png`).

### Why the wedge guard missed it

`firmware/poc/wedge_guard.h` had two signals: the runner's status log going
stale, and the guest's own clock (`gt=`) crawling below 10 % of wall time. In
this wedge neither fired: the log was written every 2 s and guest time advanced
at wall speed. The CPU was also under the 80 %-of-one-core busy test, so the
"no frame while busy" rule did not run either.

The state that *is* always true of a locked-up guest: it took a key and drew
nothing. That is now a third signal, `wedge_input_ignored()`.

## 2. Both iPods really are on the Mac, with the same serial

`ioreg -p IOUSB` at 20:18 showed two `05ac:1261` devices:

```
+-o iPod@01110000   "USB Serial Number" = "000A2700137F2820"  idVendor 1452  idProduct 4705
+-o iPod@01120000   "USB Serial Number" = "000A2700137F2820"  idVendor 1452  idProduct 4705
```

Undistinguishable by vendor, product and serial. libusb gives them apart:

```
$ tools/classic-probe rvud devices
1:5  iPod  serial 000A2700137F2820    no RVUD
1:4  iPod  serial 000A2700137F2820    RVUD v2
```

`1:4` is the desk iPod (it answers RVUD). `1:5` is the vPod guest (it answers
nothing, `LIBUSB_ERROR_PIPE`). This is why `classic-probe` grew `--bus-address`
and the `devices` action.

Both report the FireWire GUID `000A2700137F2820` as the USB serial string
because the vPod models the desk unit's identity: `firmware/runner/s5l8702.c`
`populate_identity()` writes that GUID into SysInfo `+0x38` and the SCfg table.
`/data/podium/apple-serial` holds `8M8371TA2C7`, which is the SysInfo serial,
not the USB string.

## 3. RepriseOS USB Debug on the vPod guest

The real iPod answers (`rvud info --bus-address 1:4`):

```
version 2  firmware 0x660eb6ff  core 0xa25dd9c6
transfer max 4096  display pipe 0x38900000  clock 1000000 Hz
heap 6823368/54288352 free  extension list 0x0be4db0c
extension name buffer 0x0be10930  flags 0x00000001  disk-mode
```

The vPod guest answers `LIBUSB_ERROR_PIPE`. Its Settings list, read from the
panel at 20:12, ends:

```
Legal
CFW Info
Extensions
Update RepriseOS
Reset Settings
```

No `USB Debug`. Rows added by other extensions (`Bluetooth`, `Night Shift`,
`Wi-Fi`, `Playback Log`, `Clicker`, `Extensions`, `Update RepriseOS`) are all
there, so extension rows work on this guest.

### What was checked about `usb-debug.rvx`

| Check | Result |
|---|---|
| Present on the boot volume | `/Reprise/Extensions/usb-debug.rvx`, 10524 B, mode 755 |
| Crash recorded | `/Reprise/Crashes` is empty |
| Container | `RVX0`, format 1, firmware `0x660eb6ff`, api **2.6**, 2 entries |
| Same api as working extensions | `dsp`, `equalizer`, `clicker-modes` are api 2.6 and their rows appear |
| Imports | 55, all from the core; the four `rv_debug_*` names are the only ones no other extension uses |
| Core exports those names | the FNV-1a hashes of `rv_debug_info`, `rv_debug_set_enabled`, `rv_debug_trace_slot`, `rv_debug_site_argc` are all in `reprise.bin` at file `0xa373a4`..`0xa3752c` |

So the file is in place, its API level is supported, and every service it
imports exists in the body. It still neither registers a row nor answers a
vendor request. **It is not starting.** The next measurement is Settings >
Extensions on the guest, which lists what the core actually loaded.

## 4. A computer on the port wedges the guest at boot

At 20:14, while a Mac was on the Y2's USB-C port:

```
usbd.log: computer connected: the guest's own USB (ipod)
usbd.log: the guest's USB refused the computer's disk commands; the guest keeps the port until it exits
usb-bridge.log: to guest: setup 00 09 / guest: ack 0
usb-bridge.log: request 80 08 0000 0000 1 / to guest: setup 80 08 / guest: data 1
```

The bridge forwarded SET_CONFIGURATION and GET_DESCRIPTOR and the guest answered
both. After the next restart the guest sat at `presents 3` for five minutes with
`pc=0818e63c cpsr=60000013` and never drew its UI. **Releasing the port**
(`podium-usb guest off`, UDC → `not attached`) did **not** recover it: the guest
stayed at `presents 3`.

That is the same class of failure as section 1 and the reason a vPod cannot yet
be handed to a computer: the guest's USB disk client takes the disk and the UI
stops. The guest never came back on its own.

**Not verified:** what the guest's own screen showed during that boot (the panel
was not captured at `presents 3`), whether the desk iPod's disk commands succeed
where the vPod's are refused, and any iTunes or Finder sync.

## 5. What changed in the tree

- `firmware/poc/wedge_guard.h`: `wedge_input_ignored(last_input_ms,
  last_frame_ms, now_ms, silent_ms)` — a key with no frame after it.
- `firmware/poc/podium-emulator.c`: `struct runtime` gains `last_input_ms`,
  `runner_key()` stamps it, and the guard restarts the guest after three
  2-second samples once a key has gone 20 s unanswered (about 26 s total).
- `firmware/poc/tests/test-wedge-guard.c`: six cases for the new rule;
  `sh firmware/poc/tests/test-wedge-guard.sh` prints `test-wedge-guard: PASS`.
- `tools/classic-probe`: `LibUsbClient.list()` and `open(bus=, address=)`,
  `rvud devices`, and `--bus-address BUS:ADDR` on every `rvud` action.

**Not built for the player in this pass:** the front-end change is source only,
because the x86-64 ARM toolchain in `firmware/.cache/tools` cannot run on this
Mac. The host test above compiles and passes; the deployed front end is
unchanged.

## 6. Captures in this folder

| File | What it shows |
|---|---|
| `panel-2008.png` | the locked-up guest: Settings with Wi-Fi selected |
| `panel-after-down.png` | eight wheel-down bytes later: identical, so input was ignored |
| `panel-after-restart.png` | after the restart: the guest's main menu |
| `panel-one-down.png` | one `e` byte: Videos selected, so input works again |
| `panel-settings.png` | Settings scrolled to the end: no `USB Debug` row |
