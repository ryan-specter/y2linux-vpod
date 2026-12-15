# RepriseOS USB Debug on the real iPod, and the vPod's set

2026-12-14, Mac (host) and Innioasis Y2. The real iPod Classic is in
**Settings > USB Debug**, Debugging on and Disk Mode on, on the Mac's USB port.

## Live re-check, 19:05Z

The real iPod is on the Mac's USB port (ioreg `iPod@01120000`, no volume).
`rvud info` returns version 2, 31 extensions, display pipe `0x38900000`, heap
6,823,488/54,288,352 free. `rvud input 1 4` (Center) changes the Charged
screen to the Settings list; `rvud screen` reads `Legal`, `CFW Info`,
`Extensions`, `USB Debug`, `Reset Settings`, `Settings`. This is the same RVUD
path the vPod guest must expose through USB passthrough.

The Y2 is **not** on the Mac's USB bus: both UDCs are `not attached`, and
`podium-usbd` reports `USB connection: charge only`. The Y2 panel shows the
Iridium launch menu (iPod Classic 2.0.5, Rockbox 6G, Wi-Fi & Bluetooth, vPod
Drive, Apps & Software, Settings, Help) while `podium-emulator` (9246) and the
guest runner (13391) are alive; the guest is not the active display. The
physical action needed is the Y2's USB-C data port on the Mac.

The Mac camera capture did not produce a file (ffmpeg is present; no frame was
written), so the camera evidence for this check is missing.

## Real iPod identity

| Field | Value |
|---|---|
| USB ids | `05ac:1261` (Classic), `bcdDevice` 1 |
| Strings | Manufacturer "Apple Inc.", Product "iPod" |
| Config | 1, `bMaxPacketSize0` 64 |
| Serial | `000A2700137F2820` (from the USB device signature) |

`diskutil` showed no volume while INFO reported Disk Mode on. The data volume
did not mount on macOS; this is open (T0.20).

## RVUD protocol (extension 0.1.7)

`tools/classic-probe rvud info` (0xD0, 64 B) returns:

```
raw: 5256554402000000ffb60e66c6d95da20010000000009038e05f3c03f0d86800
     0cdbe40b000020005a004c005000580040420f003009e10b0100000000000000
version 2  firmware 0x660eb6ff  core 0xa25dd9c6
transfer max 4096  display pipe 0x38900000  clock 1000000 Hz
heap 6871280/54288352 free  extension list 0x0be4db0c
record offsets next/owner/file/live/peak/failure = 0/32/90/76/80/88
extension name buffer 0x0be10930  flags 0x00000001  disk-mode
```

The extension list is a linked list at `0x0be4db0c`; each record is 160 B,
`next` at +0, the id as text at +90, live/peak/failure heap bytes at
+76/+80/+88. `rvud extensions` walks it. The real iPod ran 31 extensions:

```
channels, dsp, homebrew, skip, surround, album-artists, appearance,
bass-enhancement, chapter-marks, chapter-menu, clicker-modes, compressor,
cover-grid, crossfeed, equalizer, eu-volume-limit, extension-info, fast-seek,
fatigue-reduction, file-info, iap-auth-bypass, library-sorting, lock-screen,
long-audio-fix, night-shift, playback-log, playback-queue,
progress-indicator, sleep-timer, sound-menu, usb-debug
```

`skip` and `lock-screen` are on the unit but not in this repository's catalog.

## Input and screen

- `rvud input 1 4` (Center) turned the charging screen into the main menu.
- `rvud input 2 48` + `rvud input 3 0` is a wheel touch at the same position:
  it wakes the panel without moving the selection.
- `rvud screen` (0xD7/0xD8) returned the live strings `Music`, `Videos`,
  `Photos`, `Podcasts`, `Extras`, `Settings`, `No Music` and `iPod`.

`tools/reprise-keepawake [seconds]` repeats the no-move touch every 45 s.

## vPod guest

- `/Reprise/Extensions` holds 16 `.rvx`: the 15 that booted before plus
  `usb-debug.rvx` 0.1.7 (10524 B,
  `55afa56dd6e6ceffae998f98f629bf81dbb17d2b72c52fa56a8b1c52081e19d9`).
- `/Reprise/Games` holds the 7 homebrew packages from `games/reprise`.
- `extension-manager.rvx` (2448 B) is the Extras app; the host side is
  `/usr/bin/iridium-reprise-extensions` and the Iridium menu rows are built
  into `firmware/poc/podium-conduit`.
- The Y2 panel brightness setting was `1` of 32 (Iridium > Brightness); it
  was raised to `32` for the debug run and set back to `2` for camera work so
  the panel does not overexpose the Mac's camera. The front end already maps
  the guest's backlight events to `/sys/class/backlight/y2-backlight`.

**Boot crash narrowed:** with the full set the guest died at
`0x08b3def0` (`FATAL: instruction cannot execute`, an `udf`). Booting the same
set with **`appearance.rvx` removed** reaches the menu (34 RVX, then 35 with
`usb-debug`), so the theme extension built here is the cause. It was removed
from `/usr/share/iridium/rvx` so the manager cannot reinstall it. The theme
still needs a corrected build (the real unit runs the official one).

**Right pane:** after boot the pane can be blank; one wheel nudge redraws it
(`No Music` with the note icon). The guest draws the pane in a later pass and
the panel holds the earlier frame, so this is a guest render/stale-frame issue,
not a missing asset.

## USB passthrough readiness (18:5xZ)

- The Y2's `raw_gadget.ko` is installed at `/data/podium/kmod/raw_gadget.ko`.
  `modprobe` cannot find it (it is not under `/lib/modules`), but `insmod`
  loads it: `/dev/raw-gadget` exists and `lsmod` lists `raw_gadget 16384 -2`.
  `firmware/poc/S90conduit` now loads it at boot (line 345); the device's copy
  has the same line.
- `podium-usbd` is running (pid 6581) and owns the port;
  `/run/podium-usb.owner` reads `owner=linux, mode=charge`. That is the "no
  computer" state.
- The musb UDC (`/sys/class/udc/musb-hdrc.4.auto`) reads **not attached**: no
  host is on the Y2's USB-C port. The Mac's USB tree at the same time had only
  two hubs and a Logitech receiver; the real iPod (`05ac:1261`) was gone too,
  so the input barrage could not run.
- The passthrough code is present: `machine.c` calls
  `usb_bridge_dwc2_install()`, `usb_bridge_dwc2.c` uses the raw-gadget API,
  and `usb_bridge.c` presents the guest's descriptors. It is not exercised
  until a computer is on the port.

## Front end and the always-on screen

The Iridium-drawn clock/`Hold` screen was removed: the deployed front end has
no "lock screen shown" string and the source is clean. The front end now only
sends the hold switch (`L`/`U`) to the guest, passes its backlight writes, and
lights the guest's own last frame on a wake press. It does not paint its own
always-on image. The RepriseOS `lock-screen` extension is still not in the
public catalog; when it is installed, its own frames are what the panel shows.

**Not verified:** the guest's `usb-debug` answers over USB passthrough, because
no computer was on the Y2's port. `skip` and `lock-screen` are not in the
public catalog; they can be copied from the real unit's `/Reprise/Extensions`
once its data volume mounts.
