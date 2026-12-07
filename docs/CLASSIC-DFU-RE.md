# The DFU route to instrumentation on the Classic

This note records the first attempt to get code execution on the attached iPod
classic through its DFU recovery mode, so that memory, syscalls and APIs can be
mapped from the device itself instead of inferred from the image. It is a status
report, not a working procedure: the attempt did not succeed on this unit.

## The unit

| field | value |
|---|---|
| USB (recovery) | `05ac:1245`, `bcdDevice 0.01`, "Apple Computer, Inc." / "iPod Recovery" |
| serial | `87020000000001` |
| model | MB565 (`Classic (120 GB)` in the exploit's own table) |
| mode | the recovery mode Apple's descriptor calls WTF; the device is in it now |

The DFU interface is class `0xfe`, subclass `1`, protocol `2`, with a DFU
functional descriptor (`bmAttributes 0x03`: download and upload supported,
manifestation intolerant, will not detach, `wTransferSize 2048`).

## The toolchain

wInd3x (the published S5L8702 DFU exploit) built from source here:

```sh
firmware/.cache/tools/go/bin/go build -o firmware/.cache/tools/wInd3x-bin ./cmd/wInd3x
```

with Go 1.27.4 and libusb 1.0.30, both already present or unpacked into
`firmware/.cache/tools/` (no root). The unit's usbfs node carries an ACL for this
user, so no udev rule was needed.

## Two local changes it took to reach the device

Both are in the cached source only, not in this repository.

1. **Device discovery.** The tool's `newDFU()` looks up a *DFU* PID for every
   device, but no classic has one — the classic's recovery mode is listed only
   under `WTF` (`0x1241`, `0x1245`, `0x1247`, `0x1250`). Without a fallback the
   tool answers `no device found` on a device that is plainly attached. The
   fallback used was:

   ```go
   pid, ok := deviceDesc.PIDs[devices.DFU]
   if !ok {
       pid, ok = deviceDesc.PIDs[devices.WTF]
   }
   ```

2. **Post-RCE timeout.** The exploit leaves a 50 ms control timeout; the check
   after RCE was raised to 2 s to rule out a slow answer. It changed nothing.

## What happened

`wInd3x haxdfu` reports `Generating payload...`, then `Running rce....`, then
fails reading string descriptor 2 with `libusb: i/o error [code -1]`, in about
35 ms. Measured after each attempt:

- the device still enumerates as `05ac:1245` with the same serial;
- a fresh handle (a new `haxdfu` run, or `lsusb -v`) reads the **stock** product
  string, `iPod Recovery`, not the payload's `haxed dfu`;
- a `USBDEVFS_RESET` on the port re-enumerates the same device, still stock;
- the device continues to answer descriptor requests, so it is not wedged.

The 35 ms failure is a stall on the handle the exploit used, not a timeout: the
same transfer on a fresh handle succeeds immediately with the old string. So the
RCE stage reaches the device, but the payload either does not execute or does not
patch the descriptor table on this revision, and a re-enumeration does not reveal
a patched mode.

**Nothing was written to flash.** Every attempt is a RAM-only control transfer;
the unit's NOR was not touched, and the device was left in its normal recovery
mode. Attempts were stopped after five runs once the pattern was clear, because a
wedged recovery mode would need a physical replug and we cannot do that here.

## What this changes about the earlier verdict

The campaign's earlier conclusion was that the DFU port cannot run unsigned code
because the ROM verifies signatures. That is still true of the ROM's own loader,
but it is **not the whole boundary**: the exploit does reach the RCE stage on this
unit. The blocker is now the payload stage — a payload written against the
Nano 3G's bootrom state (it dereferences `0x2203fff8` for a state pointer and
calls fixed bootrom addresses such as `0x2000aa40` and `0x200048d4`) — not the
signature check. That is a much more tractable problem, and it is the one open.

## What would settle it

1. A dump of this unit's bootrom, to compare the DFU state layout with the
   Nano 3G's and correct the payload's fixed addresses. Getting that dump needs
   exactly the code execution this attempt did not achieve, so a second unit or a
   published dump of the same revision is the practical route.
2. A ClassicB/C unit (`0x1247`, `0x1250`) to see whether the payload works on a
   later revision of the same SoC, which would point at a revision-specific
   difference rather than a broken payload.
3. `makedfu` accepts `n3g`, `n4g` and `n5g` only; booting anything of ours will
   need a classic kind (and, for RepriseOS, the flat load described in
   `docs/CLASSIC-6G.md`: the body goes flat at `0x08000000` and starts with pc
   and sp zero, because the guest's own loader moves the IRAM segment itself.
   The boot-information block is not needed to reach the startup gate).

Until one of those lands, the device itself cannot supply the memory map; the
runner remains the only place the firmware executes, and everything mapped from
it so far is in `docs/CLASSIC-6G.md`.
