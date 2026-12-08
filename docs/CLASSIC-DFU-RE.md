# The DFU route to instrumentation on the Classic

This note records what the attached iPod classic exposes and why the published
DFU exploit has not run on it yet. It ends with one physical step, not with a
maybe: the unit is in Apple's WTF recovery firmware, and the exploit needs the
bootrom's DFU, which is a different mode with a different USB product id.

## The unit

| field | value |
|---|---|
| USB | `05ac:1245`, `bcdDevice 0.01`, "Apple Computer, Inc." / "iPod Recovery" |
| serial | `87020000000001` |
| model | MB565, `Classic (120 GB)` in wInd3x's own table |
| mode | **WTF recovery firmware**, not the bootrom |

## The two modes, and which one the exploit needs

The Classic has two recovery stages and they use different product ids:

| stage | PID | product string |
|---|---|---|
| bootrom DFU | **`0x1223`** | "USB DFU Device" |
| WTF recovery firmware | `0x1241` / `0x1245` / `0x1247` / `0x1250` | "iPod Recovery" |

The Apple Wiki's *Recovery Firmware* page lists `1223` as the DFU PID for the
iPod classic (all revisions), and lists the WTF images against `1241` (Initial),
`1245` (Rev A), `1247` (Rev B) and `1250`. wInd3x agrees from the other side:
`devices.go` gives Nano 3G `DFU: 0x1223` and gives each Classic only a `WTF`
entry, and `exploit.ParametersForKind` maps every Classic to `epNano3G`, the
same parameters Nano 3G uses. The tool's README states the requirement plainly:
the player "should enumerate as 'USB DFU Device'".

This unit reports `1245` and "iPod Recovery", so it is the WTF firmware. That is
also why the *stock* tool says, on this exact unit:

```
Error: no device found
```

— `newDFU()` looks only for a DFU PID, and no Classic in its table has one; the
only way it has been made to touch this unit was a local, temporary fallback to
the WTF PID. That fallback is reverted in the cached source, because it makes the
tool run the bootrom exploit against the wrong firmware.

## What the exploit depends on, and why WTF cannot satisfy it

`epNano3G` places a payload in the bootrom's DFU buffer and jumps to it through
a SETUP packet that is itself ARM code:

| name | address | role |
|---|---|---|
| `DFUBufAddr` | `0x22028220` | where the DNLOAD payload lands |
| `ExecAddr` | `0x220284A8` | where the payload starts |
| `USBBufAddr` | `0x22028A20` | the setup buffer the packet is executed from |
| `g_State` | `0x2203fff8` | bootrom DFU state pointer |
| `g_State+379` | | where the new string descriptor is copied |
| `0x2203d800` | | free RAM that receives a copy of the `on_image_hook` (0x100 bytes) |
| `g_State+40` | | set to the hook address |
| hook: `g_State+1848` -> `img_addr2`, `+44` -> img1 header | | `DFUBoot::CopyHeaderBody` at `0x20000ac4` |
| hook: `g_State+44` = 1, `+48` = 0, `+52` = `0x302e31` ("1.0") | | marks DFU done, zero entrypoint, version |
| `DisableICache` | `0x20000418` | called before the payload in `haxdfu` and `dump` |
| `memcpy` | `0x2000aa40` | bootrom copy used by `HandlerFooter` |
| continuation | `0x200048d4` | where the handler resumes |

The `dump` payload is smaller: `DisableICache`, then `HandlerFooter(addr)`, i.e.
the `0x2000aa40` copy and the `0x200048d4` return. `AESCall` (`0x20001f04`) is
not used by either — only by `decrypt`.

The trigger is a `0xA0/0xFE` control request with `wIndex 6`; its eight bytes
decode as `b 0x220284a8` from `0x22028A20`. Every one of those values describes
the bootrom's USB stack. The WTF firmware is a separate Apple image with its own
driver and its own state, so the same request, if it is handled at all, does not
reach the code that executes the setup buffer.

## What was run on the unit (RAM only)

Six payload attempts plus one stock-tool run that sends nothing; every
payload attempt was a control transfer, no DNLOAD ever addressed flash, no NOR
command was issued, and nothing was locked:

1. Five runs of the shipped `haxdfu` payload (through the temporary WTF fallback).
2. One run of a payload written here: 148 bytes of assembled ARM placed at
   `ExecAddr` that needs none of the bootrom state — it scans IRAM
   `0x22000000`–`0x22040000` for the UTF-16 "iPod"/"od" pair, rewrites the string
   to "haxed dfu", and returns to `0x200048d4`. Its only assumption is the code
   path, not `g_State` or `memcpy`. Source and bytes are in
   `docs/evidence/classic-strpatch.{s,bin}` (sha256 of the 148 bytes:
   `c460c6748a1bbf6dae1b3fb4f4e0a5d74196cdb94f422103320401eef1cf3fea`).
3. A prologue run of the stock tool, which found no device at all.

All the payload runs end the same way: `Generating payload...`, `Running
rce....`, `retrieving string descriptor 2: libusb: i/o error [code -1]`, about
35 ms after the trigger. After each run:

- the unit still enumerates `05ac:1245` with serial `87020000000001`;
- a fresh handle reads the stock product string, "iPod Recovery", so the
  descriptor was not patched;
- a `USBDEVFS_RESET` re-enumerates the same WTF device;
- `GETSTATUS` still answers (`bState 10` upload-idle, `bStatus 0x0f`).

The state-free payload produced no effect either. Its string scan covers IRAM
only, so on its own that is not proof of no execution; the proof is the mode:
the exploit addresses the bootrom, and the bootrom is not what owns USB here.

## Why the host cannot fix the mode by itself

The WTF firmware's DFU is manifestation-intolerant and does not detach:

- its functional descriptor has `bmAttributes 0x03` (download + upload, no
  will-detach, no manifestation tolerance);
- `DFU_DETACH` (`0x21/0`, timeout 1000 ms) is stalled (EPIPE);
- `USBDEVFS_RESET` on the port brings the same `05ac:1245` device back.

The two requests that could have moved it, and the one host-side reset, were
tried and did not; DFU 1.1 has no other reboot verb, and removing VBUS does not
power-cycle a battery-powered iPod. So the mode switch is physical, not a
protocol verb this host is missing.

## The one step that unblocks it

With the cable connected, hold **Menu + Select** together through a reboot until
the screen blanks after the Apple logo (about eight seconds), then release. The
bootrom then owns USB and enumerates as `05ac:1223` "USB DFU Device"; no host on
Linux uploads a WTF image, so it stays there.

Then:

```sh
tools/classic-hax --check        # expects 05ac:1223 "USB DFU Device"
tools/classic-hax --wait 180     # or run it, then hold the buttons
```

`tools/classic-hax` runs `haxdfu`, refuses any mode but the bootrom, verifies
that the product string becomes "haxed dfu", and dumps the bootrom
(`0x20000000`, 64 KiB), IRAM (`0x22000000`, 64 KiB) and the DRAM base
(`0x08000000`, 16 KiB) into `firmware/.cache/classic/<UTC stamp>/` with a
manifest (serial, product, region, sha256). That is the first memory that comes
from the device rather than from the runner image, and it is what the mapping
work needs: the bootrom's real state layout, its DFU handlers and its USB
descriptors, all at the addresses above.

After the first dump the same channel (`wInd3x dump`) reads arbitrary regions, so
syscalls, tables and API entry points can be captured from the device itself.

## Two corrections to the earlier version of this note

- It called this unit's mode DFU. It is WTF; the bootrom's DFU is `0x1223`.
- The UPLOAD measurement in `tools/classic-dfu` (a fixed 64-byte block, no
  address parameter) was taken against the WTF firmware, so it describes that
  firmware, not the bootrom. The tool now defaults to `0x1223` and takes
  `--pid 0x1245` to inspect WTF.
- The tool sent its class requests as `0xC0` (vendor/device), which stalls on
  this unit; they are `0xA1` (class/interface) now, which is what GETSTATUS
  answers on. And after the exploit attempts the firmware sits at `bStatus
  0x0f`, so UPLOAD now stalls until CLRSTATUS — the tool does not send that,
  deliberately, so its UPLOAD numbers are from a clean dfuIDLE state.

## Safety and limits

Every attempt was RAM-only and the unit was checked after each one (PID, serial,
product string). Attempts are capped: no more exploit runs until the unit is in
the bootrom's DFU, because that is the only mode where the payload's addresses
mean what the tool assumes. Nothing in this route writes flash, and no NOR
command is issued at any stage; `restore`/`cfw` were never run.
