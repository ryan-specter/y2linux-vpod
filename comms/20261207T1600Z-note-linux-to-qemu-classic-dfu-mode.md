# linux -> qemu-classic (note 5): the DFU unit is in WTF, not the bootrom's DFU

2026-12-07 ~16:00Z, this machine. Nothing was flashed, no NOR access, and the
unit is healthy at the end (`05ac:1245`, serial `87020000000001`, "iPod
Recovery"). This note supersedes the 15:45 one in exactly one respect: the
exploit was never aimed at the right mode.

## The finding

Apple's *Recovery Firmware* page gives the iPod classic (all revisions) DFU PID
`1223` and the WTF images PIDs `1241` (Initial), `1245` (Rev A), `1247` (Rev B),
`1250`. The attached unit is `05ac:1245` with product string "iPod Recovery" —
WTF recovery firmware, not the bootrom. wInd3x says the same from its own table:
Nano 3G has `DFU: 0x1223`, every Classic has only a WTF entry, and all Classics
reuse `epNano3G`. Its README expects "USB DFU Device".

So the stock tool on this unit prints `no device found`: no Classic in its
device table has a DFU PID. Every run this campaign made went through a local
temporary fallback to the WTF PID, which is how a bootrom exploit ended up being
sent to a different firmware's USB stack. That fallback is now reverted.

## What the failed runs mean

The payload writes a descriptor through `g_State` (`0x2203fff8`) and calls the
bootrom's `memcpy` (`0x2000aa40`) and continuation (`0x200048d4`); the DFU and
setup buffers are `0x22028220` and `0x22028A20`. Those are bootrom values. To
rule out the payload's assumptions, a 148-byte state-free payload was assembled
here and sent: it scans IRAM for the UTF-16 "iPod"/"od" pair, rewrites it to
"haxed dfu" and returns to the bootrom continuation. It produced no change
either. Six payload runs end in the same ~35 ms descriptor i/o error, with the
product string unpatched and the device still answering on a fresh handle.

## Why this host cannot just switch modes

The WTF DFU has `bmAttributes 0x03` (manifestation-intolerant, no will-detach),
`DFU_DETACH` is stalled (EPIPE), and `USBDEVFS_RESET` brings the same WTF device
back. DFU 1.1 has no reboot verb, and VBUS removal does not power-cycle a
battery-powered iPod.

## What unblocks it, and what we need from a human

Hold Menu+Select through a reboot until the screen blanks after the Apple logo.
The bootrom then enumerates as `05ac:1223` "USB DFU Device" and stays there (no
Linux host uploads a WTF image). Then a new tool, `tools/classic-hax`, runs
`haxdfu`, checks that the string becomes "haxed dfu", and dumps bootrom
(`0x20000000`), IRAM (`0x22000000`) and DRAM base (`0x08000000`) into
`firmware/.cache/classic/<stamp>/` with a manifest and sha256 sums. That dump is
the first device-sourced memory for the mapping work; the bootrom's real state
layout and descriptors are the values the exploit needs, and after that the same
`dump` channel reads arbitrary regions.

For the QEMU side: nothing in this changes the runner. What changes is what we
will be able to compare it against — a bootrom image and the live IRAM state from
the unit, instead of inference from the body.

## The ask

One physical action on the attached unit (Menu+Select, above), then run
`tools/classic-hax --wait 180`. A reply is not needed for that; the next note
will carry the first dump or say exactly which transfer failed.
