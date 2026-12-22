# The Classic 6G/7G firmware families, and what each one asks of the machine

`docs/CLASSIC-6G.md` is the hardware contract: the S5L8702's memory map, its
peripherals and the registers the machine serves. This page is the other half —
**which firmwares run on that hardware, how each one is built, and what each one
needs the layer to get right.** It exists because the three bodies fail in
different places, and a fix aimed at the wrong family wastes a session.

Every address below is a guest address unless a file offset is named. The two
10 MB bodies load at DRAM base from body offset `0xAF98`, so
`guest = 0x08000000 + file - 0xAF98`.

## The families, side by side

| | retail 2.0.5 | RepriseOS | Rockbox 6G |
| --- | --- | --- | --- |
| file | `osos.bin`, 10,634,496 B | `reprise.bin`, 10,719,044 B | `rockbox.bin`, 745,876 B |
| origin | Apple's shipped OS, decrypted | the retail body **plus** an appended payload | clean-room, built from source |
| kernel | RTXC 3.2b, 20 tasks | the same RTXC kernel | its own scheduler |
| loaded | flat at DRAM base | flat, plus the payload placed at `0x08b3c000` | flat at DRAM base, SP `0x22020000` |
| USB | its own stack, never reaches the core | same | its own DWC2 driver, drives the core |
| needs `Resources/Fonts` | **yes** | **yes** | no |

The first two are the same program. RepriseOS is not a rewrite: it is the retail
body with a payload appended after the stock image's end, so **anything true of
the retail OS's core is true of RepriseOS unless the payload changed it.** That
is why a single disk fix cured the panic in both.

## Retail 2.0.5

The body carries its own kernel tables. The task table is `name\0` + entry-pc
records at body `0x2aea34`, 20 entries, with a 30-record `{size, base}` stack
table at `0x082ae9bc`. Every one of the 20 tasks is entered exactly once in a
18 M-instruction run and then blocks, which is why a parked retail boot shows
only tick + I2C + PMU traffic. The stage that never begins is the application
one; `TPodMediaPlayer Task`, `TMusicLoadingTask` and `ArtworkLoadTask` live in
another string pool that nothing reaches.

Named tasks that matter to the layer: `ATAWorkLoopTask`, `DiskReaderTask`,
`USBDeviceTask`, `TouchwheelTask`, `HoldSwitchTask`, **`MikeyTask`**
(`0x08389f50`), `FirewireTask`.

## RepriseOS

**The payload is appended, not linked in.** The packaged image is a 0x800-byte
header plus the body; the payload begins at container `0xa24500`, which is body
offset `0xa23d00` — exactly the stock image's length. It links at `0x08b3c000`
and carries that base in its own literals, so the loader copies it there
verbatim (`place_cfw_payload()`). A body with no tail is reported as carrying
none.

Two consequences the machine must handle:

- **It is the first Thumb code the Classic machine runs.** The payload's ARM
  entry calls back into the OS and branches through a long-branch veneer at
  `0x08b3ecf4` (`ldr ip,[pc,#0]; bx ip`) into Thumb internals. A machine with no
  16-bit decoder stops dead at the veneer.
- **Its panic handler is what the owner sees.** The `OS PANIC / DATA ABORT`
  register dump is RepriseOS's, not Apple's — the retail OS shows a sad iPod.
  The handler masks I and F and spins at `0x08b3d750`, which is why a panicked
  guest reads `pc=08b3d750 cpsr=400000f3`, takes no further interrupts and
  ignores every key. A frozen interrupt count plus one drawn frame is the
  signature.

On the data volume it owns `Reprise/Firmware` (`reprise.bin`, `loader.bin`),
`Reprise/Extensions` (`.rvx`), `Reprise/Data` and `Reprise/Crashes`.

## Rockbox 6G

A different program on the same SoC, and the only Classic family that drives the
USB core itself. From the build's own linker map
(`firmware/.cache/rockbox/ipod6g/maps/rockbox.map`): `ata_init` `0x08081860`,
`ata_read_sectors` `0x08081380`, `audiohw_init` `0x0808216c`, `i2c_init`
`0x08077f1c`, `gpio_init` `0x080789e8`, `dma_init` `0x08078c84`,
`backlight_hw_init` `0x0807eeb0`, `button_read_device` `0x0807860c`.

It needs no resource volume: its fonts ship in `/.rockbox`. So a disk that
panics retail and Reprise boots Rockbox 6G fine — which makes Rockbox the
control when a disk is suspect.

## The forks in this tree are **not** Classic builds

`firmware/.cache/rockbox/forks/podbox` and `.../rockpod` both hold
`rockbox-ipodvideo-5g.zip`, and each zip installs `.rockbox/rockbox.ipod` — the
iPod Video install format. **PodBox and RockPod as held here target the PP5022
(Video/5G), not the S5L8702.** They are evidence about the Video machine and say
nothing about Classic hardware. A Classic-targeted fork would ship a
`rockbox.bin` for `ipod6g`, as the stock 6G build does.

RockPod itself does target the Classic: its source builds `ipod6g` by
default. A build made from it on 2026-12-22 booted on the Classic machine and
passed USB storage and HID through the bridge on the USB rig
(`docs/evidence/2026-12-22-rockpod-classic-usb/`). It presents two USB
configurations (storage + HID, and USB Audio), and its INQUIRY carries the
drive's own identity (`APPLE HD`) rather than `Apple`. No Classic PodBox build
has been found.

## The Mikey chip, and why it is a firmware fact

The headset remote / accessory IC sits on I2C bus 0 at 7-bit address `0x72`,
eight registers: `0x00` mode (`0x07` mic bias only, `0x2F` remote reporting),
`0x04` centre button, `0x05` volume and accessory identification (`0x30` on
entering `0x2F`, `0x04`/`0x08` Vol+ press/release, `0x01`/`0x02` Vol-),
`0x06` the release-edge register paired with `0x05`. Full contract in
`docs/CLASSIC-6G.md` §4.

It is a firmware fact as much as a hardware one because **only the retail family
has a task for it** (`MikeyTask`, `0x08389f50`). Rockbox 6G reads its buttons
through its own `button_read_device` and never programs `0x72`. So a change to
the `0x72` model can only be proved against retail or RepriseOS; a Rockbox run
is not a test of it.

## What each family needs from the disk

This is the part that bit hardest, and it splits exactly along the family line.

Retail and RepriseOS mount **resource volume 4** — the fonts — from the firmware
partition the disk's own MBR names:

- `find_firmware_partition` (`0x80a91b0`) reads sector 0, requires `0xAA55`, and
  takes the first MBR entry whose type byte is `0x00` or `0x3F`;
- `find_image` (`0x806ec1c`) reads one block there and requires `]ih[`
  (`0x5B68695D`) at `+0x100`;
- blocks are **4096 bytes**, so a start of 63 is ATA LBA 504 and a volume at
  block 23436 is ATA LBA 187488. An earlier pass recorded the guest "probing LBA
  131576" against a volume "built at 187048"; both are block numbers times 8.

With no `]ih[` the directory is never read, there is no `rsrc` image, the font
directory cannot be opened, the registry at `0x089d4f2c` ends `flag 1, head 0`,
the lookup returns null and the OS dereferences it at `0x0817b444`. That is the
panic above. `tools/make-firmware-disk.py` writes a disk that satisfies the
parse; `tools/classic-disk-repair` fixes one that does not.

Rockbox 6G needs none of it, which is the quickest way to tell a disk fault from
a firmware fault: **if Rockbox boots and Reprise panics, suspect the disk.**

## How to tell which family you are looking at, from one status line

| reading | family and state |
| --- | --- |
| `pc=08b3d750 cpsr=400000f3`, irq frozen | RepriseOS, panicked (I and F masked in its handler) |
| `pc=22003b70 cpsr=60000013`, irq climbing | retail or Reprise, healthy kernel idle |
| `pc=08083844`, ~110 K insn/s, `sleep` ≈ `irq` | Rockbox 6G, asleep waiting on something |
| `8 interrupt mask functions paravirtual` | a retail-family body (6 patterns + the Classic pair) |
| `3 interrupt mask functions paravirtual` | Rockbox 6G |
