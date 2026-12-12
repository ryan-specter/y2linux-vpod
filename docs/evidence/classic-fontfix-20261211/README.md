# The Classic boot panic, fixed and seen running on the player

Date: 2026-12-11. Captured from `/dev/fb0` on the Y2 (480x360, 32-bit) over
Wi-Fi SSH, converted BGRA->RGB. These are the guest's own frames, not camera
photographs.

## The four frames

| file | what it shows |
| --- | --- |
| `01-panic-before.png` | `OS PANIC / DATA ABORT`, PC `0817B444`, EXLR `0817B44C`, `DFAR 00000000`, `CPSR 60000013`, R0-R3 all zero |
| `02-welcome-language.png` | the first-run Language list and Welcome panel, after the disk was replaced |
| `03-main-menu.png` | the iPod main menu, reached by injected input |
| `04-wheel-scrolled.png` | the main menu with the last row selected, after injected wheel steps |

## The fault, from the guest's own code

The panic PC is the second of two loads that call a virtual method:

```
817b438: ldr r0, [sp]          ; r0 = the object the lookup returned
817b43c: bic r0, r0, #1        ; bit 0 is a tag bit
817b440: ldr r1, [r0]          ; r1 = its vtable
817b444: ldr r1, [r1, #40]     <- PC: vtable[10]
817b448: blx r1
```

`R0 = 0` on the panic screen, so the lookup returned nothing and the caller
dereferenced it without a null check. The literals immediately after the
function are `'FONT'` and `'Str '`.

The lookup is `0x826c0f4`. It zero-fills a `{pointer, flag}` pair, calls the
real lookup `0x826ba3c` only when its argument is non-zero, and copies the pair
back — so "not found" is returned as `{0, 0}` and the caller panics on it.

`0x826ba3c` runs a one-time registry init at `0x826bcbc` behind a flag byte at
the registry global `0x089d4f2c`. That init calls `0x8069394`, which for input
`1` sets kind `4` and the path string at guest `0x083ee82c`:

```
reprise.body / osos-2.0.5.body, file offset 0x3f97c4: "Resources/Fonts"
```

The registrar `0x826bbd0` opens a directory iterator on that path
(`0x81e5888`), skips names beginning with `.`, and registers each entry. The
registry global ends `flag 1, head 0`: the init **ran** and found **nothing**.

## Why it found nothing

`Resources/Fonts` is on resource volume 4, which the OS mounts from the
firmware partition the disk's own MBR names. Measured on the player's disk at
the time of the panic:

```
device classic-disk.img   part1 type=0x0c start=16510   part2 type=0x3f start=63
byte 0x3f100 (block 63 x 4096 + 0x100):  08 00 03 bc      <- not ']ih['
```

The OS requires `]ih[` (`0x5B68695D`) at `+0x100` of the firmware partition's
first block. Without it the image directory is never read, there is no `rsrc`
image, the font directory cannot be opened, and every font lookup returns the
null that `0x817b444` dereferences.

A disk built by `tools/make-firmware-disk.py` carries it:

```
new disk, byte 0x3f100:  5d 69 68 5b                      <- ']ih['
image directory at ATA LBA 544:
  entry0: dev='ATA!' type='rsrc' offset=0x6000  len=83886080   payload contains 'FONT'
  entry1: dev='ATA!' type='osos' offset=0x5007000 len=10633571
  entry2: dev='ATA!' type='aupd' offset=0x5a2d000 len=1165491
  entry3: dev='ATA!' type='hash' offset=0x5b4b000 len=4096
```

Blocks are 4096 bytes, so a start of 63 is ATA LBA 504 and the data volume at
block 23436 is ATA LBA 187488. That unit is why an earlier pass recorded the
guest "probing LBA 131576" against a volume "built at 187048": both are block
numbers multiplied by 8.

## What ran on the player

Disk built with `tools/make-firmware-disk.py --minimal-data --rvx
firmware/guest/classic-2.0.5/extensions` (364,429,312 B, md5
`1492e1db010252b6dbd87724532c2fa2`), transferred and verified by md5 on the
device, installed as `/media/sd/.vpod/classic-disk.img`.

The runner's status line changed from the panic spin to a live kernel:

| | before | after |
| --- | --- | --- |
| pc | `08b3d750` (CFW payload) | `22003b70` (IRAM kernel idle) |
| cpsr | `400000f3` — SVC, **I and F set** | `60000013` — SVC, **I and F clear** |
| irq | frozen at 5,287 | 37,174 -> 38,601 and climbing |
| sleep | frozen at 1,696 | 21,421 -> 22,575 and climbing |

With `iridium-testkeys` started **before** the front end (the front end scans
input devices once, at startup), injected wheel steps moved the first-run
Language selection, a Select advanced the wizard, and the guest reached its main
menu. Fonts render in several scripts on the Welcome screen (Latin, 日本語,
Čeština, Ελληνικά), which is the font registry doing the job it could not do
before.

## What is not fixed

- ~~**One wheel step is not one row.** Five injected steps moved one row on the
  main menu, and `up` is not a word the injector accepts (the wheel words are
  `left` and `right`).~~
  **Corrected 2026-12-11: both halves of that sentence were wrong, and the
  measurement behind it did not touch the wheel.** `up` *is* a word — the
  injector's table is `up down pageup pagedown enter menu left right play
  power` (`firmware/poc/iridium-testkeys.c:39-44`). And `left`/`right` are not
  wheel words at all: `firmware/poc/podium-emulator.c:2071-2072` maps them to
  `'B'`/`'F'`, which `firmware/runner/s5l8702.c:2346-2349` puts in the Rew/Fwd
  **button** bits of the packet with `touch` clear, so the guest's parse takes
  its release branch and *clears* the ring position rather than moving it. The
  words that mimic the real wheel are `up` and `down` (one notch each), matching
  the hardware driver's own scroll codes. The "five steps, one row" figure is
  therefore not a measurement of the wheel and is withdrawn; the rate question
  is still open, but it has to be re-measured with `down*N`/`up*N`.
- **The language ended up Danish**, because the three blind steps used to prove
  input landed on `Dansk` before Select. Changing it back needs the wheel-rate
  issue above, or a fresh data volume.
- **The fix did not survive on the device**, and not because it regressed: a
  concurrent session took the device lock ten minutes after this one
  (`buffy classic-disk-repair-device`), moved this disk aside as
  `classic-disk.img.rebuilt-20261211`, restored the previous image, and began
  installing its own. At the end of this pass the live disk again has
  `08 00 03 bc` at `0x3f100` and the guest is again parked at `08b3d750`
  with interrupts masked. The frames above were taken while the correct disk
  was in place.
- `classic-disk.img.panic-backup` (the pre-existing image, 2026-12-10 20:50)
  is left on the card by this pass.
