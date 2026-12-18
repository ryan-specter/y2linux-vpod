# USB rename and coherence fix (2026-12-17)

## Cause

Guest body: RepriseOS 0.5.5, md5 `b090a433efc88dca390c9d3e2d5aff10`. Patch words
are loaded-body offsets before the guest relocates the main image down by
`0xAF98`: for offsets at or above `0xAF98`, runtime address = offset +
`0x08000000` - `0xAF98`.

- The deployed `read10-direct-055.patch` (5 words, md5
  `7fec20b0745bed0e3adc3c99f8caa136`) forced READ(10) to the direct path at
  runtime `0x080EDFE0` (`ldrb r0, [r4, #1852]` -> `mov r0, #0`), but left the
  same cache-enabled test in WRITE(10) at runtime `0x080EE738` (offset
  `0xF96D0`). Host writes stayed in the USB slot cache while host reads went
  directly to ATA, so a rename or file write read back stale data and could
  appear as corruption.
- The SYNCHRONIZE CACHE handler at runtime `0x080F20F8` checked disk
  `vtable+0x14` and tail-called `vtable+0x68`, but never called the all-slots
  flush at runtime `0x080F1720`. The only caller of `0x080F1720` was the
  dispatch path at `0x080EDC38`.
- These are static findings from `firmware/.cache/dis/reprise-full.txt` and the
  earlier READ(10) failure evidence in `docs/evidence/2026-12-14-usb-read10/`.
  No runtime trace was captured for a host rename.

## Patch change

`firmware/patches/classic/read10-direct-055.patch` now has 10 words, md5
`e993b9278402026191d93cecf024024d` (2061 bytes). The existing 5 words
(READ(10) direct at `f8f78`, runtime `0x080EDFE0`, and the audio EOS guard at
`38360`/`38368`/`38370`/`8d58`) are unchanged. The new 5 words are:

```
f96d0 e5d4073c e3a00000   # WRITE(10) direct (runtime 0x080EE738)
fd0ac e5940000 e1a00004   # mov r0, r4
fd0b0 e5901000 ebfffd80   # bl 0x080F1720 (slots flush)
fd0b4 e5911014 e3a00001   # mov r0, #1
fd0b8 e12fff31 e320f000   # nop; original cmp r0,#0 at 0x080F2124 follows
```

The sync words replace the media check at runtime `0x080F2114` through
`0x080F2120`; the original tail call at `0x080F2128` still runs after
`cmp r0, #0` sees 1. The `bl` encoding was checked to resolve to runtime
`0x080F1720`.

The new self-check `firmware/poc/tests/test-classic-patch.py` applies the 10
words to RepriseOS 0.5.1, retail OSOS 2.0.5 and RepriseOS 0.5.5 and checks the
branch target. `firmware/make-flash-package.py` now stages the patch at
`/podium/guest/classic/image-patches/read10-direct-055.patch` in the data
image.

## Local checks

```
$ python3 firmware/poc/tests/test-classic-patch.py
PASS: reprise.bin: 10 words apply; sync bl -> 0x080f1720
PASS: osos.bin: 10 words apply; sync bl -> 0x080f1720
PASS: reprise-0.5.5.bin: 10 words apply; sync bl -> 0x080f1720
$ sh firmware/poc/tests/test-patches.sh
PASS: patch sets are all-or-nothing and never touch another build
PASS: test-patches
```

`python3 -m py_compile firmware/make-flash-package.py` passed. No full test
suite, ARM build or flash-image build was run for this change.

## Y2 deployment

At 17:07Z Y2 was reachable (`y2pod`, 192.168.1.248) with no `/data/podium/LOCK`
and the guest already running on the old 5-word patch.

- Backed up the old patch to
  `/data/podium/backups/usb-rename-fix-20261217/read10-direct-055.patch`
  (md5 `7fec20b0745bed0e3adc3c99f8caa136`).
- Wrote the new 2061-byte file to `.new`, checked local and remote md5
  `e993b9278402026191d93cecf024024d`, set mode 644 and renamed it into place.
- Restarted with `/etc/init.d/S90conduit stop`, then
  `setsid /etc/init.d/S90conduit start </dev/null >/dev/null 2>&1 &` under lock
  `buffy usb-rename-fix 1797527366`.
- New runner log (pid 14439, emulator pid 14143):
  `patches: 10 applied from /data/podium/guest/classic/image-patches/read10-direct-055.patch`.
  See `runner-boot.txt`.

Build hashes observed on Y2: `/data/podium/guest/runner-y2` md5
`b769fc65955b37ba5c24fc38835c7387`; `/usr/bin/podium-usbd` md5
`0a78c65b59d6b8c487f5bca81d9e0032`; guest body md5
`b090a433efc88dca390c9d3e2d5aff10`.

## Live USB result and gap

The guest booted and raised its USB controller (`guest: USBCMD.RUN 1 (7483 ms
after the cable)`), but the host-side bridge did not enumerate the guest:

- `usb-bridge.log` / runner log: `cannot connect musb-hdrc.4.auto: Device or
  resource busy (retrying in 1s)` and `Invalid argument (retrying in 2s/4s/8s)`;
  later `no USBCMD.RUN from the guest 20 s after the cable; the computer cannot
  enumerate`. See `usb-bridge.txt`.
- `/sys/class/udc/` listed only `usbip-vudc.0`; `musb-hdrc.4.auto` was absent.
  `dmesg` showed `UDC core: USB Raw Gadget: couldn't find an available UDC or
  it's busy`, `usb_gadget_register_driver returned -16`, and `udc usbip-vudc.0:
  failed to start y2: -19`. See `udc-state.txt`.
- `usbd.log` looped `computer connected: the guest's own USB (ipod)` -> `the
  bridge did not start; Linux takes the controller back` about every 60 s.
- At about 17:13Z Y2 stopped answering ping and SSH (`Host is down`, then `No
  route to host`). The `/data/podium/LOCK` file (`buffy usb-rename-fix
  1797527366`) was still present when the device became unreachable and must be
  removed when Y2 returns.

**Not verified:** no Finder, iTunes or Explorer rename was performed; no USB
volume enumerated on the Mac; no readback or guest cold-restart persistence
test; no camera frame or paired real Classic observation was captured
(terminal only: Y2 went offline before capture). No proof email was sent because
the milestone is not device-verified.
