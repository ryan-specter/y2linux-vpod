# iPod Classic 6G / 7G (S5L8702) Hardware Contract

Target specification for bringing up Classic 6G / 7G firmware (`0x05ac:0x1261`)
in the vPod runtime alongside the existing PP5022 (`5G`/`5.5G`) machine model.

> [!NOTE]
> Historical record. The standalone `vpod-classic` CLI and
> `tools/test-vpod-classic.sh` were removed on 2026-12-10. The only Classic
> machine is `firmware/runner/s5l8702.c`; the live UI gate is
> `tools/test-classic-ui`. Commands and measurements below that name
> `vpod-classic` are the bring-up record and no longer run. The current
> hardware map is `hardware/ipod-map.tsv`.
>
> The register base addresses and IRQ assignments below are the ones the vPod
> Classic machine implements, and both shipped images run on them (section 3).
> Codec part numbers and the accessory-chip registers still need confirmation
> against physical hardware.

## 1. CPU & Memory Map

| Region | Address Range | Notes |
|---|---|---|
| BootROM | `0x00000000`–`0x0000FFFF` | 64 KiB mirrored ROM; enters USB DFU (`0x05ac:0x1223`/`0x1224`/`0x1225`) when Menu+Select is held ~12–15 s |
| Mobile DDR SDRAM | `0x08000000`–`0x0BFFFFFF` | 64 MiB DRAM (32 MiB on Nano 3G) |
| SPI NOR Flash | `0x20000000`–`0x200FFFFF` | 1 MiB NOR holding `SysCfg` (`'SCfg'`, `HwId`, `Regn`, `Codc`), `IMG1`/`IMG2`, and Disk Mode |
| Internal SRAM | `0x22000000`–`0x2203FFFF` | 256 KiB SRAM holding RTXC kernel state, thunks, and audio mailboxes |
| Peripheral MMIO | `0x38000000`–`0x3FFFFFFF` | 128 MiB SoC peripheral register window |

- **CPU**: Single ARM926EJ-S (ARMv5TEJ). Its boot path enables the MMU and both caches (control register `0x00001005`) and installs a table of identity sections at `0x2200c000`, so translation is on but changes no address; see section 3. Unlike PP5022, there is no secondary COP core or inter-core mailbox.
- **Firmware Container & Encryption**: `osos` images use `IMG1` (`0x8702`) wrappers encrypted with AES-128-CBC under the chip family GID key in the hardware AES engine (`0x38C00000`). The companion `rsrc` (`crsr`) resource FAT filesystem is unencrypted. Plaintext decryption runs on physical S5L8702 silicon during owner bring-up.

## 2. SoC Peripherals vs. PP5022

| Block | PP5022 (`firmware/runner/`) | S5L8702 Hardware Target |
|---|---|---|
| **Interrupt Controller** | PP502x 2-bank INTC (`0x60004000`) | Dual ARM PrimeCell PL192 VIC (`VIC0` `0x38E00000` IRQs 0–31, `VIC1` `0x38E01000` IRQs 32–63); known VIC0 lines: EXT0–3 (0–3), TIMER32 (7), TIMER (8), SPI0–2 (9–11), LCD (14), DMAC0 (16), DMAC1 (17), USB_FUNC (19), NAND (20) |
| **DMA** | Custom dual 8-ch (`0x60008000`/`0x6000a000`) | Dual ARM PrimeCell PL080 (`DMAC0` `0x38200000`, `DMAC1` `0x39900000`), LLI linked-list DMA |
| **Timers & Clocks** | `0x60005000` / `0x60006000` | Timers at `0x3C700000` + `CLKCON` clock/power gating |
| **GPIO & I2C & SPI** | Ports A–L (`0x6000d000`), I2C (`0x7000c000`) | GPIO around `0x3CF00000`; I2C at `0x3C600000` (`IICCON[13:8]` IRQ enable, `IICSTA2[13:8]` W1C); SPI0–2 (IRQs 9–11) |
| **Display Pipeline** | Broadcom BCM2722 (`0x30000000`) | Integrated 2D Layer Compositor (`0x38900000`, reading DRAM layer descriptors + alpha) + LCD controller (`0x39200000`, IRQ 14), 320x240 native panel scaled 1.5x to Y2 480x360 |
| **Audio Codec & DSP** | WM8758 (`0x1A`), CPU software decode | Cirrus Logic CS42L55 (`338S0394`) at 7-bit I2C `0x4A` (vs. WM1870 at `0x1A` on Nano 3G), fed by I2S (`0x3CA00000`) + PL080 DMA; MeCCA/SM1 DSP (`0x38500000`/`0x39000000` + SRAM mailboxes) handles hardware decode on device and maps to host PCM decoding in vPod |
| **PMU & Clickwheel** | PCF50605 (`0x08`), clickwheel on I2C page | NXP PCF50635 at I2C `0x73` (power rails, charging, RTC, battery ADC, hold switch, WLED backlight); dedicated clickwheel controller at `0x3C200000` |
| **Storage** | PP502x IDE (`0xC3000000`) | ATA / CE-ATA host controller (`0x38700000`, LBA48) on Classic 6G/7G (Nano 3G uses raw MLC NAND + encrypted FTL/VFL instead) |
| **USB OTG** | ARC/ChipIdea (`0xC5000000`) | Synopsys DesignWare DWC2 OTG (`0x38400000` / `0x38600000`–`0x38800000`, VIC0 IRQ 19) bridged to `/dev/raw-gadget` |
| **Crypto / RNG** | None | SHA-1 (`0x38000000`), AES (`0x38C00000`), RNG (`0x3C100000`) |

## 3. The vPod Classic machine

The production S5L8702 machine is `firmware/runner/s5l8702.c` (this section
records the earlier standalone bring-up CLI of the same machine). It is part of
vPod, not a second emulator: the body is placed at DRAM base and executed by the same ARM
interpreter the PP502x machine uses, so the machine builds and runs on any host
and can be measured without the player. It is the guest's own loader that moves
code into IRAM — see the load-model section below, which is the correction that
made the boot path reach its gate.

Implemented here, with what exercises each block. The flat run reaches the
startup gate and then drives the VIC, timers, I2C/PMU, ATA and DMA paths from
the guest itself; `vpod-classic --selftest` also drives them through the same
entry points, so a block is checked even when the guest does not reach it.

| Block | What the machine does | Exercised by |
|---|---|---|
| Load model | the whole body at DRAM base with pc at offset 0 and every other register zero (`--flat`). The guest's own loader copies the IRAM segment; the machine does not place it | both images, every run |
| Memory | 64 MiB DRAM plus its uncached alias at `0x88000000`, 2 x 128 KiB IRAM, page 0 aliased to IRAM, 1 MiB NOR window | both images, every run |
| CP15 | ARM926EJ-S system registers: c0 identification, c1 control, c2 translation table base, c3 domain access, c5/c6 fault status and address, c7/c8 maintenance (accepted, no effect), c9 TCM, c13 PID and context. A register outside that set is refused by name, never answered with a zero | both images, every run |
| VIC0 / VIC1 | PL192 register set, software interrupts, per-source vectors, the register at `+0xF00` (read returns and latches the number of the serviced source, write acknowledges it), VIC1 daisy-chained into VIC0 line 31 | self-test, both flat runs |
| Timers | 9 channels (A-D 16-bit, E-H 32-bit, and channel 8's registers), prescaler, DATA0 match, level IRQ 8 and 7 | self-test, both flat runs |
| I2C0 + PMU | byte-level controller with byte-done in `IICCON` bit 4; PCF50635 register file, hold switch off, battery ADC ready | self-test (write and read-back of `GPIOSTAT`) |
| ATA | task file, IDENTIFY, PIO read/write, IRQ 29, disk-backed | self-test (IDENTIFY words, sector 0 against the image) |
| PL080 DMA | channel copy, terminal-count status, `INTTCCLEAR`, IRQ 16 / 17 | self-test |
| Edge/pending block at `0x38e02000` | write-1-to-clear of a serviced source per controller: `+0x08` VIC0, `+0x0c` VIC1 | every interrupt |
| Memory interface unit `0x38100000` | config word at `+0x00` that returns what was written; the boot read-modify-writes bits `[2:0]` of it | both flat runs |
| Clock divider `0x38500000` | divider register at `+0x1000`, written once before the GPIO clock mux | both flat runs |
| Serial port `0x3cc00000` | control, config, interrupt, divisor and FIFO registers held as written | both flat runs |
| EIC `0x39a00000` | status words held as written; read in the tick path | both flat runs |
| Click wheel `0x3c200000` | scan handshake (`+0x14`, `+0x0c`, `+0x04`, `+0x18`) and the register file behind it; reports a completed scan with no movement | both flat runs |
The first access the machine cannot serve is evidence, not a crash: the run
prints the last 64 interpreted PCs and the register set at that moment, then
the addresses in first-touch order.

### The load model, and why the earlier wall was ours

The body carries its own loader. The code at body offset 0 copies the IRAM
segment out of DRAM base and jumps to it; the machine is not supposed to place
that segment. Until 2026-12-07 this machine did place it — the first `0xAE48`
bytes at IRAM `0x22000000`, the rest at DRAM base — which is a different
program: the guest's copier then reads its source from DRAM offset 0xAE48
instead of offset 0.

That is the whole difference. In the flat model both images execute the
startup gate at `0x083899b8`, take interrupts and turn the MMU on; in the
scatter model both die at instruction 151,533 using the four bytes `"DS 1"` of
the RTXC banner at `0x220089d0` as an object pointer, which is what the earlier
sections of this document describe. Nothing about the images was wrong and no
boot-path state was missing: the loader was.

The scatter model is kept as `--flat`'s opposite number so a change that
degrades it is visible, and because its numbers are the ones the older
sections quote.

### What the images do today

Measured with `tools/test-vpod-classic.sh` on 2026-12-07. Both bodies are
identical to the instruction at every checkpoint, so one column is enough.

| measurement | value |
|---|---|
| flat run, 3,000,000-instruction budget | 3,000,003 instructions executed |
| startup gate `0x083899b8` first executed | instruction 2,414,428 with the boot-info block, 2,449,111 without it |
| IRQs taken in that run | 14 |
| CP15 control register at the end | `0x00001005` — MMU, D cache and I cache enabled |
| translation table base | `0x2200c000`, in IRAM0 |
| 1 MiB sections mapped identity | `0x08000000`, `0x22000000`, `0x38300000`, `0x38100000`, `0x38700000`, `0x38e00000`, `0x39900000`, `0x39a00000` |
| NOR at `0x20000000` | a fault: the guest never maps NOR |
| budget ends at pc | `0x22003b70`, inside the idle loop |
| milestone run, 10,000,000-instruction budget | 189 IRQs, every one read and acknowledged; no address the machine does not model |
| milestone run ends at pc | `0x083d2460` |
| scatter run, 2,000,000-instruction budget | 2,000,007 instructions, first unmapped access at 151,533 |

Identity mapping is the condition that makes everything below the gate
readable: with the table the guest installs, every address this machine serves
is also the address the guest meant, so a peripheral window it cannot model is
a real gap in the model and not a translation artefact.

The flat passes in `tools/test-vpod-classic.sh` carry `--bootinfo`, which
presents the SysInfo block the boot ROM fills. Without it the guest's own
allocator reads the DRAM size as zero and faults at instruction 2,449,175, one
instruction past the gate; with it the same image runs on past peripheral init.
It is part of the machine, not a trace option.

### The interrupt wall, and what it actually was

The storm is gone, and its cause was a wrong answer, not a missing block. The
IRQ dispatcher at IRAM `0x4e1c` reads the register at `VIC+0xF00` into `r5`
(`ldr r5,[r4]` at `0x4e50`), shifts 1 by it (`lsl r0,r0,r5` at `0x4e6c`), and
indexes a four-byte-per-entry handler table with it (`add r0,r0,r5,lsl #2` at
`0x4e54`). The machine was answering that read with the programmed vector
address, which the guest's own VIC setup has zeroed (`0x38e00100` onward, at
`0x4ec0`..`0x4eec`), so `r5` was always 0: every interrupt dispatched to
handler 0, retired source 0 and left the real source asserted. 46,302
interrupts in 20,000,000 instructions, one per dispatch batch, was that loop.

What the register returns here is the number of the source being serviced, and
the read latches it so the acknowledgement retires the line that was actually
served:

- read `VIC+0xF00` → the highest-priority enabled source that is asserted, or
  32 when none is (priority is the low five bits of that source's `VECTCNTL`
  where bit 5 arms it, lower first; otherwise by line number);
- write `VIC+0xF00` → acknowledge the latched source (the guest writes
  `0x01010101` there at `0x4e78`);
- write `0x38e02008` bit *n* → retire VIC0 source *n*; `0x38e0200c` does the
  same for VIC1 (the guest writes `1<<source` at `0x4e70`, and the block behind
  the two controllers is documented in the SoC map as the edge/pending block).

Measured, on both images, in the 10,000,000-instruction milestone run: **189
IRQs, 189 reads of `0x38e00f00`, 189 writes of it, 189 writes of
`0x38e02008`** — one source read, one acknowledgement and one per-source clear
per interrupt. That equality is now an assertion in
`tools/test-vpod-classic.sh`, so a return of the storm, or an acknowledgement
that stops retiring the line, fails the test instead of merely looking odd in a
report.

The second half of the same fix: the timer block has **nine** channels, not
eight. The guest's tick dispatcher at IRAM `0x26d4` builds each control address
as `0x3c700020 + n*0x20` for `n = 4..7`, and the last of those is `0x3c700100`
— channel 8's control register. Channel 8's registers exist and read back; its
status is not signalled, because the same routine's clear mask is
`4 << ((n-3)*8)` (`0x26e8`..`0x26f4`), which is zero on that iteration: a status
bit the image has no way to clear must not be raised.

### Where the guest gets to

**The idle loop**, `0x22003b58`..`0x22003b80`: four nops, `mcr p15,0,r0,c7,c0,4`
(drain write buffer), four nops, branch back to `0x3b5c`. The flat 3,000,000
run ends there, and every interrupt returns into it. That is the milestone the
gate leads to: the guest has finished its early peripheral work and is waiting
for work rather than spinning on a device.

**The click-wheel event wait**, `0x08364350`..`0x08364384`: the driver writes
bit 0 of `+0x14` to start a scan, polls it for the controller to clear it
(`0x08364350`), polls bit 0 of `+0x0C` for a result (`0x0836435c`), reads the
position from `+0x18` and returns. The 10,000,000 run reaches it and stops
there, reading the wheel status 34,140 times. The scan handshake is modelled
(`+0x14` bit 0 completes at once with no movement, `+0x0C` bit 0 as the ready,
`+0x04` bit 0 answering with `+0x0C` bit 3, position 0), which is what took the
loop from 401,974 writes of `+0x14` in 8,000,000 instructions to 16 in
10,000,000: a controller that accepted a start and never reported back was not
a machine the image could drive.

This is the state the mission wants the machine in — parked in the wheel
driver, waiting for input, with the input path identified down to the register
(`+0x18` position, `+0x0C` bit 0 ready) an injected event would use.

### The screen path, and the disk it needs

The machine now has a panel behind its LCD port, because the port's status
contract was wrong in a way that made a picture impossible.

**The status contract was wrong.** The LCD port's read handler answered every
offset with `0xffff`, so bit 4 of `+0x1C` — the write-FIFO busy flag — read as
set and could never clear. `+0x1C` now reads `0x0106` and the low two bits of
`+0x8C` read zero, which is the panel's own idle state; the self test asserts
both (`panel: status reads 0x0106 (idle, write FIFO clear)`).

What has **not** been observed is the driver polling that bit: over a 4.0
billion-instruction run the image's only panel accesses are four writes
(`+0x00`, `+0x88`, `+0x20`, `+0x7C`) and no read of `+0x1C` at all. So the fix
is a contract corrected to the part's idle state, not a proven cause of the
missing picture; the measurement that would show it is the driver's own first
read of the status port, which no run has reached.

**The panel model.** `panel_cmd()`/`panel_data()` implement the panel's command
set — the part's contract, not a stream this image has been seen to send: the
image has written no command byte yet. A command byte goes to `+0x04`, parameters and pixels at `+0x40..0x5C`,
`0x2A`/`0x2B` window set from big-endian byte pairs, `0x2C` memory write, `0x28`
/`0x29` display off/on. Pixels are 16-bit RGB565 into a 320x240 image, one
pixel per access. A window whose last cell has been written completes a frame:
it is counted, announced (`panel: frame N ... lit M`) and, with
`VPOD_FRAMES=<dir>`, written out as a PPM — the picture a host can look at. An
unknown command swallows its parameters rather than treating them as pixels,
because a parameter count we do not know is not a pixel stream.

The self test drives the whole path through the same entry points: a 2x2 window
written as four pixels must land at the right cells and complete exactly one
frame.

**The disk was unreachable, for three separate reasons.** The first is the data
register: `+0x54` is 16 bits wide with the upper half reserved, so one cycle
hands over exactly one word whatever the bus width. The model served two words
for a 32-bit access, while the driver's IDENTIFY loop stores one word per
access, so its table was shifted by a word, words 60/61 read as zero, its
`total_sectors` stayed 0 and every transfer was refused by the range check
before a sector was read. The register now takes one word per cycle
(`ata: a 32-bit data read still takes one 16-bit word`) and `+0x7c` hands back
the latched word and is consumed by the read that takes it.

The second is the sector size. The drive's logical sectors are 512 bytes — the
unit the volume's own BPB declares and the driver's default — so `IDENTIFY`
word 60 counts 711,336 sectors, word 106 stays 0 and word 117 counts 256 words,
and the image's partition table names the FAT32 volume at LBA 187048 x 512 =
byte 95,768,576. Declaring 4 KiB instead (`word 106 = 0x5000`, `word 117 =
2048`) stops this driver after its two IDENTIFYs on the same image and the same
budget, so the 512-byte declaration is the one it accepts; the self test reads
that boot sector through the task file (`ata: LBA 187048 x 512 is the FAT32
boot sector`).

The second is the register map. The controller is not a task file at `+0`:
control is `+0x00`, soft reset `+0x0C`, the interrupt latch `+0x10` (write one
to clear), its mask `+0x14`, config `+0x18`, the device registers from `+0x54`.
With the latch at `+0x00`, as the model had it, the driver's enable read
answered with a zero; the map is now the hardware's layout, and the driver
still issues no command, so the read is corrected but not the cause of the
missing probe. `VPOD_ATA_TRACE=1`
now names the driver's whole sequence — enable, clock-down, disable, soft reset,
enable, config — which the model answers as the hardware does.

**The third part of the contract: a register read is a bus cycle.** The eight
device registers at `+0x54` are not directly readable on this part. A read of
one starts a cycle, and the answer turns up in `PIO_RDATA` at `+0x7C`, announced
by bit 0 of `PIO_READY` at `+0x78`; bit 1 of the same register says a cycle may
start. The machine raised bit 0 for sector data only, so a driver that follows
the documented order — wait for bit 1, read the register, wait for bit 0, take
the answer from `+0x7C` — would spin on the first **status** read, which is the
first thing a disk driver does. It now latches every register read's answer and
publishes it through `+0x7C`, and still returns the value from the read itself
so a reader that takes either path sees the same bytes. `tools/test-vpod-classic.sh`
drives all four steps and asserts that the answer is taken once, not reported
again on the next poll.

That is a corrected contract, not a proven cause: no run has yet reached a
status read, because the boot stops earlier, in its own driver table. The
measurement below is what moved the search there.

**What that added up to, measured.** With the disk, the panel, the corrected
ATA block and 100 seconds of guest time (4.0 billion instructions, 102,415
interrupts) the guest still writes no pixel: `panel: frame` never appears. It
also issues **no ATA command at all**, and its own semihosting debug channel —
127 `svc #0x123456` sites, now trapped so they reach the host — never executes
a single line. So the boot is not failing at the screen and not failing at the
disk: it finishes its peripheral init and sits in its idle loop (`0x22003b70`)
with a working tick, never starting the code that would mount the volume and
draw. That is the next wall, and it is named in the list below.

### What is still open, named and located

0. **The boot's own UI never starts.** Measured, not guessed: in 4.0 billion
   instructions the guest issues no ATA command, no panel command after its
   four init writes, and no semihosting line, while its tick runs (102,415
   interrupts, most of them returning into `0x22003b70`). The semihosting
   sites are trapped now, so the first `guest:` line will say where the boot
   thinks it is; none has appeared, which means the code that prints is never
   entered. Probing the boot block changes the path — with `VPOD_HWVR=0x00130100`
   the run ends at `0x0835e958`, which is data, so that value sends this body
   into a fault rather than further — and the default `0x00130300` idles. The
   candidates are the peripherals the boot checks and this machine answers with
   zeros (the SHA1 block at `0x38000000`, USB OTG at `0x38400000`, the display
   controller at `0x38900000`), and the next step is to model one of them and
   watch for the first `guest:` line, not to guess at the UI's own code.

   **Corrected 2026-12-07 by the peripheral read trace.** The candidate list
   above was a guess and the trace does not support it: `VPOD_TRACE` now names
   every distinct read the guest makes of the `0x38000000`..`0x3FFFFFFF` window
   (41 addresses over the boot) and neither the SHA1 block nor USB OTG is read
   at all, while the display path is *written* (the LCD block at `0x38300000`
   and the DISP layers at `0x38900000`) and DMAC0's terminal-count interrupts
   are serviced (VIC0 line 16, 85 of them in 24 s). The block the boot leaves
   half-finished is the disk: it reads the controller's control register
   (`+0x00`) and soft-reset register (`+0x0C`), writes `+0x00`=1, `+0x00`=0,
   `+0x0C`=1, `+0x0C`=0, `+0x00`=1 and `+0x18`=0x40, and then reads no status
   register and issues no command. The wait that follows that config write is
   where the next session should start, and the same run shows the guest is not
   computing meanwhile: no byte of 64 MiB of DRAM changes over 6 s.

   **Narrowed 2026-12-07 to the guest's own device table.** Over 120 M
   instructions with the disk attached, the whole of the boot's ATA traffic is
   **eleven accesses**: `+0x00` three reads and three writes, `+0x0C` two reads
   and two writes, `+0x18` one write. There is no task-file cycle (`+0x54` and
   above never appear in the service map) and no `PIO_READY` read, so no status
   is ever asked for. The power-up routine that makes those writes is at
   `0x08362C94`: it reads `+0x00`, sets bit 0, delays, clears bit 0, delays,
   runs the soft reset (`0x08362A30`), sets bit 0 again and finishes with
   `+0x18` = 0x40 — a power and clock sequence, not a probe.

   The disk path that would follow it is reached and then declines. The routine
   at `0x08362D18` is entered once, at instruction 7,928,219 (`VPOD_BT`), with
   `r0 = 0` and `lr = 0x0827A590`. It is a **lookup by device id**: it walks a
   table at `0x089D8AA4` whose entry count is the word at `0x089D8A94`,
   compares the signed byte at each entry's `+4` against the id, and on a hit
   takes the entry in `r4`. Two failure returns follow — `5` when no entry
   matches, `14` when `[entry + 0x44]` is non-zero — and only then does it set
   `[entry + 0x4C]` and call the transfer at `0x08362DEC`.

   **Corrected again, 2026-12-07: it does return, and the boot parks.** A
   coverage trace that stamps the first execution of each 4 KiB image page
   (`VPOD_COVER_LOG`) shows the guest entering its last new page at
   17,196,079 instructions (`0x08063000`) and never entering another one over
   runs of 25 M, 40 M and 100 s of guest time. So the lookup completes; what
   follows is a boot that has finished its own init and parks in the kernel
   idle at IRAM `0x22003b70` (called from `0x08003a38`), with only the tick,
   I2C0 and one wheel event ever serviced. The ATA driver is registered - VIC0
   line 29 is in the kernel's enable mask `0x21a3010f` - it powers the block
   (control `0x00`, soft reset `0x0C`, config `0x18` = `0x40`), and it leaves
   the controller's own mask at zero (`IRQSTAT 0x00000000`, `IRQMASK
   0x00000000`), which says it never armed an interrupt and never issued a
   command. The disk is powered and idle, the LCD block is powered
   (`0x38300000` five setup writes) with no panel command ever sent, and the
   USB window `0x38400000` is never touched. The guest's own semihosting
   channel never prints. So the missing piece is one boot step that neither the
   disk nor the display has reached, and the counters above (`guest ata
   commands`, `usb window accesses`, `panel commands`, `pixel writes`) are now
   printed by every run and gated by `VPOD_CLASSIC_REQUIRE_GUEST=1`, so the
   first run that gets past it will say so.

   **What is measured is the negative:** in 20 M instructions neither the
   transfer at `0x08362DEC` nor the error return at `0x08362E9C` executes. So
   the routine is entered and does not leave by either path inside that window,
   which is the sharpest statement this run supports. The next instrument is a
   register trace at `0x08362D18` plus a dump of the table at `0x089D8A94`, to
   read the count and the id stored in each entry; that, not another device
   model, is the next step. One open question has to be settled with it:
   whether the bytes at `0x08362D18` are being executed as ARM (they
   disassemble as a clean AAPCS prologue) or as Thumb, because the two readings
   of the same window give different control flow and only the executed state
   decides which is real.

1. **The region is real code, and it comes from the body.** The `bl` at
   `0x0817a88c` encodes `0x08b3d788` directly; four more call sites target the
   same neighbourhood, and disassembling it shows a function prologue, so it is
   code the OS calls by absolute address. It was never a corrupted register and
   never a device read: the firmware body carries the bytes appended after the
   stock OS image, and the loader copies them to the address they link at.
   The arithmetic is exact. The packaged image is a 0x800-byte header plus the
   body, and the header records the body length; the payload begins at container
   offset `0xa24500`, which is body offset `0xa23d00` — the stock image's own
   length. `body[0xa23d00:]` appears verbatim in the packaged file at
   `0xa24500`, so the tail is not something to be decompressed or rebuilt: it
   is a second segment that a loader places. It links at `0x08b3c000`, just
   above the OS BSS end `0x08b3b1b0`, and carries that base in its own literals.
   The machine now does what the loader does: `place_cfw_payload()` copies the
   tail to `0x08b3c000` before the jump, and prints how many bytes it placed. A
   body that is only the stock image is reported as carrying none, because the
   split is the image's length, not the file's name.

   **What the placement unlocked, measured.** The run now passes the call and
   executes real code there: the payload's ARM entry (`0x08b3d788`) calls back
   into the OS, then branches through a long-branch veneer (`0x08b3ecf4`, a
   `ldr ip,[pc,#0]` / `bx ip` pair) into its own Thumb functions. Interrupts
   rise from 189 to 412 by instruction 18,925,208, so the machine is no longer
   sitting in the fill.

   **The interpreter had to grow Thumb.** The crawler is an ARM926EJ-S and the
   payload's internal functions are Thumb; before this the interpreter stopped
   the moment the T bit was set, which is why the run could not leave the entry
   function. `exec_thumb16()` now decodes all nineteen 16-bit forms of the
   ARMv5T table — shifts, add/sub, the immediate and ALU groups, the
   hi-register/BX group, the literal and sp-relative loads, the five
   register-offset and two immediate load/store groups, ADR, the sp adjust,
   LDMIA/STMIA, PUSH/POP, the conditional branch and SWI, B, and the two-halfword
   BL. A form with no answer stops the run by name; nothing is executed as a
   different form.

   **The next wall, named.** At instruction 18,925,208 the guest fetches zeros
   from `0x0873e204` and walks them until an unrelated word at `0x0873e234`
   stops the run. That address is inside the OS image's own BSS, so this is a
   function pointer that is still zero when the payload's entry calls it: the
   OS hands the payload a structure (`r6`) whose callback slot has not been
   filled. Nothing in the payload placement or the Thumb decode is wrong here;
   the question is which OS path fills that slot, and that is the next piece of
   work. Not 30 M instructions yet: 18,925,208 with 412 interrupts.

2. The wheel task polls at roughly one status read per 220 instructions. The
   driver's own timeout wait (2000 ticks, `0x0836437c`) returns immediately, so
   a wait that should block does not. That is the kernel's wait, the next
   kernel-side gap rather than a device one.
3. `0x39a00000` (EIC) is read 756 times per 189 ticks in the tick path and
   nothing in the image tests a bit of what it reads; it is modelled as a
   register that returns what was written, which is honest but shallow.

### What was measured about the guest's own startup, and still holds

These came from the scatter run and are properties of the image, not of the
loader, so they stand:

- the entry is `b 0x22008968`; `sp` comes from the word at `0x22008978` (zero
  in the image, so it falls back to `0x22010b70`), then `b 0x22003a28`;
- the C runtime clears IRAM (`memclr(0x2200af98, 0x57dc)`) and DRAM
  (`memclr(0x08a18d64, 0x12244c)`), from literals linked into the image at
  `0x22004844`/`0x22004848` and `0x22004854`/`0x22004858`;
- the five words at `0x22008998` are the runtime's handoff area, and kernel
  services 27, 23, 18, 17 and 1 are handed them from `0x22004640`;
- the table word `0x08a19bec` takes exactly one store per run (the clear) and
  no rebuild in the window measured, under the scatter model.

Under the flat model that accessor is never reached with banner text, so the
earlier conclusion drawn from it — that a boot step must install a kernel
object before the first service call — has no support left. It described the
scatter run.

### Correction: the parked window's I2C traffic is transactions, not a stuck poll (2026-12-08)

The section below says the parked window's I2C traffic is "a PMU poll on the bus
at about 57 Hz". The count is right and the conclusion drawn from it was wrong:
those are not bare reads. With `VPOD_I2C_TRACE=1 VPOD_I2C_TRACE_AFTER=<insns>`
(which keeps the byte trace to the window after a given instruction count, since
the boot's own transfers fill any small fixed prefix) the parked kernel's
transfers are visible byte for byte:

```
addr 0xe6 (dev 0x73 reg 0x06)     write start, power controller 0x73
data 0x4b (reg 0x06)              index byte: register 0x06
data 0x4b (reg 0x4b)              index byte 0x4b, then 0x4b, 0x12, 0x12
data 0x12 (reg 0x4d)              to registers 0x4b..0x4e
addr 0xe6 (reg 0x4f)              write start, register index 0x4f
addr 0xe7 (reg 0x4f)              read start
read 0x00 (reg 0x50)              then a 23-byte burst 0x50..0x66
read 0x52 (reg 0x53)              ...
read 0x53 (reg 0x55)
read 0x80 (reg 0x58)              ADCS3: conversion ready (0x80 | bits 1:0)
```

So the engine clocks real byte streams: a register-index write, a repeated
START into read mode, and a 23-register burst that ends with the ADC block's
ready bit set. The guest's own read helper - the disassembly at
`0x08362384`..`0x0836248c` - is what issues them: it clears `IICCON` bit 7,
waits for `[0x3C600010] == 0`, writes `IICDS = (device << 1) | 1`, writes
`IICSTAT = 0xB0` (read START), then loops 23 times around `0x802D398` /
`0x802D3A0` with a 100,000 us timeout, advancing its state byte at
`[0x089D2FEC + 1]` from 20 to 23 and returning 0 when it reaches 24. In the
parked window that helper completes 483 times and the engine counts 4,310 bytes,
so the I2C contract the guest reads - byte-done on `IICSTAT2` bit 8, START on
bit 12, STOP on bit 13, the `IICCON & IICSTAT2 & 0x3F00` line, `+0x10` reading
zero while the engine is idle - is satisfied, and no transfer of its is left
half-finished.

One model bug was found and fixed on the way: `i2c_byte()` traced the byte
before loading the device's reply, so every logged read value was the previous
IICDS (the address byte) rather than the register value the guest received. The
trace now reports the byte the guest actually shifts in, which is what the
sequence above shows.

### What the parked kernel is doing instead

The hottest pcs after the frontier (`0x220026D0`..`0x2200275C`, 37,552
executions each) are the IRAM interrupt-source dispatcher at `0x22002608`: for
each channel it reads `[0x3C700000 + ch*0x20]` (the channel's `con`), tests a
pair of bits - `tst #0x4000` then `tstne #0x40000`, then `#0x1000`/`#0x10000`,
then `#0x2000`/`#0x20000` - calls the handler from one of the three tables whose
bases are loaded from `0x22002790`/`0x22002794`/`0x22002798`, and acknowledges
with `orr #0x40000; str`. The model's `con` layout already matches the pair the
dispatcher tests first: enable in bit 12, status in bit 16 (and the global
`TSTAT` at `0x3C700118` carries one byte per channel for channels 4..7). The
tick's acknowledge writes `0x3C700020` 9,388 times per 6 M instructions, so the
timer path reaches the guest's software and the kernel's own tick runs.

What the dispatcher finds every time is *nothing pending*: `con` reads 0, `TSTAT`
reads 0, no handler is called. That is the truth of the park - the hardware is
answered, the guest has no work, and the tasks that would mount the volume and
draw never become runnable. There is therefore no MMIO address and value the
guest spins on; the remaining wait is inside the kernel.

### The park, measured from inside the parked window (2026-12-07)

Two instruments settle what a parked boot is doing. `VPOD_HOT=1` with
`VPOD_HOT_AFTER=<insns>` counts executed pcs only after that instruction, and
`VPOD_SERVICEMAP_AFTER=<insns>` records MMIO accesses only after it. In the
window after 20 M instructions (6 M instructions long, 26 distinct MMIO
addresses) the hottest pcs are `0x220026d0`..`0x2200275c`, 37,552 executions
each: the timer handler and the kernel idle, nothing else. The whole MMIO
traffic of that window is the VIC (`0x38E00F00`, `0x38E00000`, `0x38E01000`,
`0x38E02008`), the eight timers at `0x3C700000`..`0x3C700118`, and I2C0 at
`0x3C600000`..`0x3C600020` - a PMU poll on the bus at about 57 Hz (483 IICCON
reads, 207 IICDS writes, 1,786 IICSTAT reads, 368 IICSTAT2 accesses). Nothing
else is polled: no GPIO, no LCD status, no ATA register, no USB, no EIC.

So the parked kernel is not spinning on a register this machine answers wrong;
it is asleep with one power task running. To exclude a missing interrupt source
as the trigger, `VPOD_IRQ_POKE=<line>:<insns>` raises one VIC0 line once after
that instruction. Poking lines 0, 1, 2 (the external inputs) after 21 M
instructions adds one new image page, line 24 adds two, line 3 adds five, and
line 29 (the ATA line) adds none; in every case the counters stay at **zero**
ATA commands, zero panel commands and zero USB accesses, and the run returns to
the same idle. A single event on any enabled-but-unraised line therefore does
not start the next boot stage, which rules out "one interrupt the machine never
raises" as the park's cause.

What remains is a wait inside the OS that no device event we can produce
satisfies: the task that would mount the volume (and the one that would draw)
never becomes runnable. The data that would settle it is the boot ROM's own
handoff: this machine synthesizes six fields of the SysInfo block
(`0x2203FE00`: HwVr at `+0x84`, DRAM size/base at `+0xE0`/`+0xE4`, plus the
`"----"`/`"IsyS"` tag and pointer at `0x2203FF00`), and the retail OS reads that
block far more widely. The exact layout - and which field names the boot
completion the OS waits on - is not in this tree: it needs a dump of the
Classic's boot ROM (or a boot trace from a real unit), and reading one means
DFU, which only the owner can enter. That is the missing artifact, and it is
named here rather than guessed at.

## 4. Headset Remote / Accessory Chip (I2C `0x72`)

- **Bus & Role**: 8-register interface IC on I2C bus 0 at 7-bit address `0x72` managing 4-pole TRRS headset mic bias, jack detection, and inline remote buttons.
- **Registers**:
  - `0x00`: Mode control (`0x07` enables mic bias only; `0x2F` enables remote button reporting).
  - `0x04`: Center (Play/Pause) button state.
  - `0x05`: Volume+/Volume- and accessory identification (`0x30` emitted on entering `0x2F`; `0x04`/`0x08` Volume Up press/release; `0x01`/`0x02` Volume Down press/release).
  - `0x06`: Button-release edge transition register paired with `0x05`.
- **Host Mapping**: Y2 headset jack events, physical Volume+/- buttons, and Bluetooth AVRCP media keys map directly into registers `0x04`–`0x06` + external GPIO IRQ without emulating the physical IC's ~5 s idle-sleep release delay.

## The boot ROM as a real device presents it

A Classic in its recovery mode, read over USB on 2026-12-07:

| field | value |
|---|---|
| id | `05ac:1245` |
| bcdDevice | 0.01 |
| bcdUSB / speed | 2.00 / high speed |
| bMaxPacketSize0 | 64 |
| manufacturer | Apple Computer, Inc. |
| product | iPod Recovery |
| serial | 87020000000001 |
| interface | 0xFE/1/2 (application specific, DFU, mode 2), no endpoints |
| DFU descriptor | bmAttributes 0x03, wDetachTimeout 10 ms, wTransferSize 2048, bcdDFUVersion 1.00 |

The serial begins `8702`, the prefix the Classic parts are numbered under,
which is consistent with this being the boot ROM of the same silicon; the
serial alone does not prove it. It presents itself with no vendor requests typed, no endpoints and a 2048-byte transfer size.
This is the identity a machine in DFU mode has to answer with.

### What is missing to present anything over USB

The production machine serves the DWC2 mass-storage function (`dev_dwc2.c`,
`usb_classic.c`), but it has no DFU endpoint: these descriptors are recorded
and nothing answers them. The smallest addition is a DFU endpoint-0 handler on
the existing device path, answering the captured identity above
(`05ac:1245`, product 2 `iPod Recovery`, serial 3 `87020000000001`, one
configuration with interface class 0xFE subclass 1 protocol 2 and no
endpoints, DFU functional descriptor with `wTransferSize 2048`), plus a
selftest that reads those descriptors back through the same path a host
would. That work does not depend on the 151,533 access and should not wait
for it; it is a separate track.

### The boot path, as measured

```
0x08000000  entry under the flat load: the body's own loader copies the IRAM
            segment out of DRAM base and jumps to 0x22008968
0x22008968  ldr sp,[0x22008978] (=0) ; ldreq sp,[0x220089a8] (=0x22010b70)
0x22003a28  b 0x22003a28: bl 0x2200897c (load address) ; bl 0x22004808
0x22004808  memclr(0x2200af98, 0x57dc)    IRAM
0x2200483c  memclr(0x08a18d64, 0x12244c)  DRAM: the C runtime .bss
0x22003a48  bl 0x22004640                 hand the runtime's words to
                                          kernel services 27, 23, 18, 17, 1
            CP15 c1 <- 0x00001005, c2 <- 0x2200c000: MMU and both caches on,
            with identity sections for every window the guest uses
0x083899b8  the startup gate, first executed at instruction 2,449,111
0x082b3468  the first peripheral the machine does not model: 0x38100000
0x22002f08  the loop the measured budget ends in, touching 0x39a00000
```

The earlier account in this document asked how the boot path could build its
kernel table when the C runtime clears the range that holds it. That question
came from the scatter run, where the guest was already executing a program
built from the wrong bytes; under the flat load the accessor that read the
banner is never reached, so the question is not answered — it stops being the
thing in the way. What is in the way is the three blocks listed above, in the
order the guest reaches them.

The DFU port cannot help with any of them. It is the boot ROM's own interface:
it identifies the device and reports its state, every block number returns the
same 64 bytes, and DFU 1.1 has no address parameter, so it cannot read memory.
The values below come from the machine, not from the attached player.

## Instruments

`tools/classic-dfu` is the read-only instrument for a Classic in DFU mode. It
prints the descriptors the boot ROM reports, the DFU state and the block an
upload returns, and it never sends a firmware write. Measured on the attached
player (`05ac:1245`, serial `87020000000001`): the functional descriptor
declares download and upload, a 10 ms detach timeout and a 2048-byte transfer
size; the upload answers a fixed 64-byte block for every size asked, and only
sporadically.

`vpod-classic` carries the machine's own instruments, each one a question the
boot path asked:

| instrument | what it answers |
|---|---|
| `--flat` | load the body the way the guest's own loader expects, instead of pre-placing the IRAM segment |
| `--bootinfo` | supply the cold-boot block a ROM would leave at the top of IRAM1 (SysInfo, warm-boot tag, `"IsyS"`), to separate "the guest needs ROM state" from everything else. It is not needed to reach the gate |
| report line `IRQs taken` | whether the interrupt path runs at all, and how often |
| report line `CP15 SCTLR ... TTB ... (MMU ...)` | whether the guest turned translation on, and where its table is |
| first-level descriptor probe | whether each modelled window is the address the guest meant, or a translation artefact |
| `--devmap` | the `0x100` blocks the firmware reached that the machine cannot service, split at the first unmapped access, so the list reads as a worklist instead of noise |
| `VPOD_BT=<pc>` | the first executions of one pc, with the instruction count, which is how "the gate is reached" is stated rather than inferred |
| `VPOD_WATCH`, `VPOD_STORE_WATCH` | loads from a range, and stores to one word, with the pc and a stack scan |
| `--servicemap` | every device access with its width, direction, count and the pc that first made it, which is how the map in this document is measured rather than inferred |
| `VPOD_DUMP=<addr>:<len>` | live memory at the end of the run. The image is shifted by `0xAF98` relative to the body, so reading the guest's code needs this (or the shift) |
| `VPOD_STORE_RANGE=<addr>:<len>` | the first store into a range, with its pc and instruction count: how an unloaded region is told from one the guest fills later |
| `--dump` and a zero instruction word | prints the pc ring once when the guest fetches `0x00000000` in DRAM, which is what a branch into unloaded memory looks like |
| `VPOD_ABORT=1` | raise a real data abort on an unserved access, with `DFAR`/`DFSR` filled, so a guest panic names its fault instead of printing zeros. Off by default, because a hole in this machine's map would otherwise become a guest crash (see below) |

`--devmap` counts the blocks past its table, so a cap cannot read as a total.
An unserved read still returns 0 and the guest continues: that tolerance is
this machine's rule, not the guest's, and it is why a run can look healthy
while walking a pointer the image does not contain. The flat model is the one
whose stops mean something. `VPOD_ABORT=1` is how that tolerance is removed for
one run: with it on, an unserved data access raises the fault the core would
raise, and the next section is what that measured.

## The data abort names its fault, and the hole it found (2026-12-10)

The machine's own report used to be silent about a fault: an access it could not
serve read zero, and the guest's panic screen printed `DFAR 00000000` and
`DFSR 00000000`, so the printed address could not name the access. The model now
raises the fault the ARM926EJ-S raises: `DFSR` `0b00101` (section translation
fault) with bit 11 set for a write, `DFAR` the exact address the instruction
named, and the abort delivered at the next interpreter boundary with
`LR = faulting pc + 8`, which is what the vector's `SUBS PC, LR, #8` expects.
It is behind `VPOD_ABORT=1`; with the switch off the access still reads zero.

**Measured on the flat retail body** (`qemu/reprise.body`, `--flat --bootinfo`,
400,000,000 instructions, `VPOD_ABORT=1`):

```
vpod: data abort DFAR 0xea00002a DFSR 0x00000005 from pc 0x0817b444 insn 0xe5911028 r0 00000000 r1 00000000 r2 00000000 r3 00000000 r4 0873d290
vpod-classic: data aborts taken 1, last DFAR 0xea00002a DFSR 0x00000005
vpod-classic: guest ata commands 12, usb window accesses 0, panel commands 6, pixel writes 76816
```

`0x0817b444` is the PC on the 2026-12-08 panic photograph, and its exception LR
`0x0817B44C` is that PC plus 8, so the guest in the photograph died on exactly
this access. The instruction there is `ldr r1, [r1, #0x28]` (`0xe5911028`), and
the register it used held `0xea000002`: an ARM `b` instruction word with bit 1
set, which is code, not an address. The load therefore asked for
`0xea00002a = 0xea000002 + 0x28`, and that is what `DFAR` now says.

So the fault is not a device window: the guest treated a code word as a
structure pointer. The same panic also shows `R4 0873D290`, `R8 0DAD0DFA`,
`R9 087F4310`, `R10 0BEBE1C0` and `R11 0DAD0E21`, which are the values this run
reaches at the same pc, so the model reproduces the failing state, not just the
address. Fixing it needs the source of that pointer (the patched build's own
patch data, which writes the instruction at that site), and that is open.

**The windows the abort found before it got there**, each now served and none
of them guessed:

| access | window | what it is |
| --- | --- | --- |
| `0x3CA00000` | audio transmitter | control and FIFO registers, held as written |
| `0x38900000` | display pipeline | the composer's control words and the five layer descriptors, held as written |
| `0x3C800000` | watchdog and reset control | held as written; the payload's reset request is accepted, not acted on |
| `0x3CC04004` | serial port 1 | the block is four ports `0x4000` apart, not one `0x1000` window |
| `0x3C400000` | USB PHY | the six configuration words the driver writes before it starts the core |

With none of them served, the same 200 M run took 216,030 aborts and painted no
pixels at all; with them served, the trace above is the one abort left.

**Why the switch defaults off.** With `VPOD_ABORT=1` the Rockbox 6G image dies at
instruction 2,480,325: it reads `0x7000c100` at pc `0x080783ec` with `r3` =
`0x7000c000`, an address this SoC map has no window for, and that same guest
boots, claims the USB core, answers ten host requests and reads its disk when
the read returns zero. Until that address is identified, the faithful fault
would turn a hole in the machine into a guest crash, so the tolerance stays the
default and the switch is the diagnostic.

### The 18.9 M wall is the guest's own relocation, not a clear (2026-12-07)

`VPOD_STORE_WATCH=0x0873e204` fires once, and the pc is not a clear loop: it is
`0x22000198`, the `stmhs r0!, {r3,r4,r12,lr}` inside the IRAM block-copy routine.
Its arguments at that moment were

    dest r0 = 0x0873e200   src r1 = 0x087491a8   len r2 = 0x002da0c0
    caller   IRAM 0x2200476c (bl memmove), whose own caller is 0x08003a38

and the caller's literal pool carries the numbers the routine works from:

    IRAM 0x220047a8 = 0x22000000     IRAM 0x220047ac = 0x0000af98
    IRAM 0x220047b0 = 0x2200af98     IRAM 0x220047c0 = 0x08000000
    IRAM 0x220047c4 = 0x00a182e0     IRAM 0x220047c8 = 0x08a182e0

`0x0873e200 + 0x2da0c0 = 0x08a182c0`, the image end the pool names as
`0x08a182e0` minus one section, and `0x087491a8 - 0x0873e200 = 0xafa8`. So this
is the boot relocation that pulls the image down by the loader prefix: we place
the body at the DRAM base, the image therefore sits `0xaf98` too high, and the
guest copies it to its linked addresses. The `0xaf98` relation is exact — the
`bl 0x08b3d788` at `0x0817a88c` is `0xeb270bbd` at body `0x185824`.

Consequences for the three candidates:

- **(a) wrong clear/place order — excluded.** The write is a relocation copy,
  and it happens before the relocated code runs, which is the correct order. We
  never clear anything over the image.
- **(b) range from a header we decode wrongly — excluded.** The range is the
  image's own length, taken from the loader's own literal pool
  (`0x00a182e0`), and its end lands exactly on the image end.
- **(c) MMU/scatter placing a section at the wrong base — excluded.** The
  destination `0x0873e200` is inside the image and matches the shifted image,
  byte for byte.

What remains is (d), and it is a property of the image: at the relocated
address `0x0873e204` the body holds `00 00 00 00` (body offset `0x749198` and
`0x7491a8` are both zero). The word `0x7473696c` (`list`) that the store
overwrote was an artefact of our *pre-relocation* flat placement — body offset
`0x73e204`, which the relocation then displaced; the shipped image has no code
at `0x0873e204` at all. The payload is called with `r6 = 0x0873e204` by the OS
at `0x0817a7ec`, and its Thumb path returns through a `pop {…,pc}` at
`0x08b3e8e6` whose stacked value is `0x0873e204`, i.e. a callback target inside
that zero region. The next question is therefore which OS init fills that
callback slot, not why anything cleared it.

### The stop at 18.9 M was our Thumb PUSH, and the payload's r6 is a table entry

The payload was never asking for a zeroed slot. Two machine defects sat between
the guest and 30 M, and both are now fixed.

**Where the payload's `r6` comes from.** The OS walks its own list before it
calls the payload: at `0x0817a870` it compares a pair of fields, at `0x0817a880`
a call returns the list pointer in `r0`, `ldr r8,[r0],#4` takes the count, and
the loop body begins at `0x0817a874` with `ldr r6,[r0],#4` — the first word of
each entry. Then `mov r2,r6`, `ldr r3,[r0]`, and `bl 0x08b3d788` at
`0x0817a88c`. So `r6` is **a word from a runtime table**, and the value
`0x0873e204` is the first entry's word, not a computed pointer. The payload
keeps it: its ARM entry does `mov r4,r0` / `mov r6,r1` at `0x08b3d79c`, so the
payload's `r6` is the entry's second field.

**Why the guest appeared to branch to that value.** The payload dispatches
through Thumb stubs, e.g. `0x08b3e8d0`: `push {r0,r1,r2,r4,r5,lr}`, compare a
table word, `blx` it, then `pop {r0,r1,r2,r4,r5,pc}` at `0x08b3e8e6`. Our Thumb
`PUSH {…, LR}` stored `(pc + 2) | 1` instead of `LR`, so the return left the
stub for an address built by the machine, not by the guest. On ARMv5T
`PUSH {…,LR}` stores `r14`; the stub only works when it does. The address that
surfaced, `0x0873e204`, is the table word the OS loaded into `r6` immediately
before the call, so the machine's broken return presented itself as a branch to
`r6`; the exact chain from the wrong push to that value was not traced, and the
claim that stands on evidence is only that the return was not the guest's `lr`.

**The second defect: unaligned loads.** Once the return was right, the payload
read its own table at `0x08b40bd4` from the Thumb load at `0x08b3e8d4`, at
offsets that are not word-aligned. ARMv5 answers an unaligned `LDR` by loading
the aligned word and rotating it right by the byte offset — it is not an abort.
The machine refused those reads as unmapped and returned zeros, so the payload
walked a table of zeros. `ram_read` still refuses a misaligned access; the bus
now rotates the aligned word first, which is the silicon's behaviour.

**What the guest does with both fixed.** `--max-insns 30000000` completes:
IRQs 689 (the previous stop was 412 at 18,925,208), `0x08b3d788` executes real
payload code, no zero instruction is fetched, no unmapped fetch occurs, and the
only unserved data access is one read of `0x10dd2680` from payload pc
`0x08b3e896`. The same run with `--servicemap` shows the interrupt contract
intact at the new depth — `0x38e00f00` read 689, written 689, the per-source
clear at `0x38e02008` written 689 — against 189 for each at the 10 M milestone. At 32 M the run ends at `0x22003b70`, which is
`mcr p15,0,r0,c7,c0,4` (wait for interrupt) inside a `b`-back loop: the OS has
finished bringing itself up and is idle. That is the next thing to model — the
machine executes the idle loop instead of sleeping and letting its timers raise
the next interrupt.

### The idle wall was WFI, and the machine was burning the budget in it

**What the guest is doing at `0x22003b70`.** The loop is
`0x22003b64..0x22003b80`: four `mov r0,r0` slots, then
`mcr p15,0,r0,c7,c0,4` at `0x22003b70` (wait for interrupt), four more nops and
`b` back into the pair. At the stop the core state says the wait is honest and
deliverable:

    CPSR          0x60000000   I=0 F=0, IRQs and FIQs enabled
    VIC0 enable   0x21a3010f   raw 0x00000000
    timer1 CON    0x00001040   bit 12 INT_EN set, CMD 3 (run + manual update)
    timer1 DATA0  6000         ECLK ticks, i.e. 500 us at 12 MHz
    timer1 CNT    4284         running, wrapping at the compare

So the guest is not masked and not blocked: one timer channel at 2 kHz is the
only wakeup it expects while idle, and it is armed.

**Why nothing happened anyway.** The core spent whole 4096-instruction batches
executing that loop's nops, and the tick arrived every
`6000 * 20 / 3` = 40,000 instructions, so the run's 30 M budget bought 689 ticks
and no guest time to speak of: the instruction counter, not the guest's clock,
was what ended the run.

**The fix is the hardware's behaviour.** `mcr p15,0,r0,c7,c0,4` is now decoded in
`cp15_op` (op1 0, op2 4, crm 0, a write) and calls `wfi_sleep`, which advances
the timers to the earliest scheduled match and returns — the core is asleep, so
no instruction is retired and none is charged to the budget, exactly as the
silicon does. The interpreter's `irq_ready` hook is wired to the VIC line, so a
batch ends at the wait when an interrupt is pending and the main loop takes it
there and then instead of finishing the batch first.

**What that buys.** With the machine no longer spinning:

- `--max-insns 30000000`: **35,532 IRQs**, WFI sleeps 35,198, 1,393,691,462 idle
  cycles (~17.8 s of guest time), VIC reads 35,531, acks 35,531, clears 35,531.
- `--seconds 15`: **1,906,710 IRQs**, 783.9 M instructions, stop reason
  **time limit**, reads 1,906,710 / acks 1,906,709 / clears 1,906,709.
- The 10 M milestone moves from 189 to 288 interrupts for the same budget,
  because a pending line is no longer held off until the end of a batch.

The interrupt contract still holds at the new depth: one `0x38e00f00` read, one
`0x38e02008` acknowledge and one `0x38e00f00` write per interrupt, with at most
one in flight when a run is cut off.

**What is left.** The guest is now time-driven but still has nothing to do
between ticks: it is idle at its own idle task, servicing the 2 kHz tick, and
`VPOD_TIMERS=1` shows the timer's status being cleared every time
(`0x3c700020` written once per tick). The next wall is therefore not time but
events — the click wheel and the render pump, whose signalled line 18 owner is
still unmodelled.

### Line 18 is not enabled by this image; the engine block is polled, not signalled

The previous note said VIC0 line 18 was "signalled but never serviced". Measured,
that is wrong for this build, and the difference decides what to model next.

`VPOD_TIMERS=1` now prints the VIC0 enable mask and one line per source a run
actually serviced. Over a 3 s run of the reprise body:

    VIC0 enable   0x21a3010f      lines 0,1,2,3,8,16,17,21,23,29
    serviced      line 8 only    113,406 interrupts (the 2 kHz timer)

Line 18 is **not in the enable mask at any point**, so raising it would produce a
pending bit the guest never acknowledges — an invented event, not a modelled one.
I tried that (an engine period gated on the guest programming the block) and the
comparison runs are identical: with and without it the 3 s run drives
`0x3C600000` the same way (10,049 reads of `+0x10` at 3 s, first pc
`0x083621b4`), so the model changed nothing and was removed rather than left in
as a knob that pretends to be a device.

What the guest actually does with event-shaped work is **poll** the render/engine
block from the tick handler. In a 3 s run:

    0x3C600010  read    9,255   first pc 0x083621b4
    0x3C600000  read    2,381   first pc 0x083621d8
    0x3C600000  write   2,909   first pc 0x083621dc
    0x3C60000C  write   2,644   first pc 0x08362630
    0x3C500048/4C        writes  from IRAM 0x22000340 (clock/divider setup)

That code region (`0x08362xxx`) is post-init work outside both the idle loop
`0x22003b64..0x22003b80` and the timer register path, and `VPOD_PC_SAMPLE` shows
it recurring; the pc ring at the time limit ends on `0x0802dcd8..0x0802dcf0`
before returning to the idle loop.

So the machine is not missing a *line 18 source*: it is missing the drivers that
would raise lines 16/17 (DMAC0/DMAC1), 21 and 23, which the guest enables and
which no device here ever asserts. Until one of those devices is modelled the
guest's only clock is the tick, and the honest evidence of device work is the
poll traffic and the pc region above — which the suite now asserts, including
the negative that line 18 is never serviced.

### The click-wheel controller on VIC0 line 23 is the image's second interrupt source

The guest's own enable write names the device. IRAM `0x22004e14` stores one bit at
a time to the VIC0 int-enable at `0x38E00010`; the sequence ends
`0x00010000` (16), `0x00020000` (17), `0x01000000` (24), **`0x00800000` (23)**,
`0x20000000` (29) — the two DMA controllers, then three more. `0x22004d30`
disables the same bits in the same order through `0x38E00014`.

Which device is 23? The wheel driver's own code, at DRAM `0x08364514`:

    0x08364500  ldr r0,[r5]         ; r5 = 0x3C200000
    0x08364504  orr r0,r0,#0x200000
    0x08364508  str r0,[r5]         ; +0x00 control
    0x0836450c  mov r0,#0x80000000
    0x08364510  orr r0,r0,r6,lsr #1
    0x08364514  str r0,[r5,#0x1c]   ; command packet
    0x08364518  ldr r0,[r5,#4]
    0x0836451c  orr r0,r0,#1
    0x08364520  str r0,[r5,#4]      ; +0x04 bit 0 = send it
    0x08364524  bl   0x0836185c     ; delay
    0x08364530  ldr r0,[r5,#0x0c]
    0x08364534  tst r0,#8           ; result ready?
    0x08364538  popeq {...,pc}      ; no answer, return

and the scan path at `0x08364350`

    0x08364350  ldr r0,[r6,#0x14]   ; scan state
    0x08364354  tst r0,#1
    0x08364358  beq 0x08364368      ; idle: start a scan
    0x0836435c  ldr r0,[r6,#0x0c]
    0x08364360  tst r0,#1           ; scan result
    0x08364364  bne 0x08364388
    0x08364368  str r5,[r6,#0x14]   ; +0x14 bit 0 = scan
    0x08364374  mov r1,#2000        ; 2 ms before looking again

That is the controller's own contract: a command written to `+0x1C` and released
with `+0x04` bit 0 produces a packet flagged by `+0x0C` bit 3, and a started scan
completes into `+0x0C` bit 0. The machine now raises line 23 on exactly those two
completions, both of which the guest starts; nothing raises from a timer.

Measured over the unchanged 3 s budget:

    IRQ line 8   116,366   the 2 kHz tick
    IRQ line 23        1   the wheel's packet/scan completion
    0x3c20001c write   5   first pc 0x08364514 (command packets)
    0x3c200014 write  17   first pc 0x0806dcc4 / 0x08364368 (scan starts)
    0x3c200004 read    5   first pc 0x08364518 (send)
    0x3c20000c read   34,140   first pc 0x08364530 (result polling)

The count is one, not twenty-two, because the line is a single pending bit and the
driver probes the wheel in one burst during boot: all 17 scan starts and 5 commands
land while that bit is already set, so the VIC has one event to retire. Nothing
re-arms the wheel afterwards, so the device stays quiet for the rest of the run.

Two further notes from the same measurements:

- **Arbitration.** The guest never programs `VECTCNTL` (no write to `0x38E0025C`,
  the word for source 23), so every source has equal priority, and the PL192's
  tie-break is the lowest source number. The tick (8) therefore outranks the wheel
  (23) whenever both are pending. That is the controller's documented rule, not a
  shortcut in the model.
- **Lines 16/17 (DMAC0/DMAC1) and 29 (ATA) are enabled and have no traffic to
  serve.** Over the whole 3 s run the guest never writes a DMAC channel register
  (`0x38200000xx`/`0x39900000xx`: absent from the service map) and issues no ATA
  command (`VPOD_ATA_TRACE=1` prints none). A machine that raised those lines
  would be inventing an event, so it does not.

The end-to-end path this exercises: the wheel driver arms `+0x04` bit 0 from
`0x08364514`, the controller completes the transfer, line 23 goes pending, the
guest's IRQ entry at IRAM `0x3060` dispatches through `0x8150` → `0x4E1C`, reads
`VIC+0xF00`, calls the handler, and retires the source by writing `1 << 23` to
`0x38E02008` (the EDGEIC word) plus `0x01010101` to `VIC+0xF00`.

### The first wall was the PMU's I2C transfer, and the register that enables it (2026-12-07)

The boot's first peripheral act is not the panel: it is an I2C transfer to the
power controller at `0x73` (PCF50635), read from `0x3C600000`. Until that
transfer completes the guest never reaches the screen path at all, and that is
exactly what the earlier runs showed: **4.0 billion instructions, 102,415
interrupts, zero panel frames**, with the pc parked at `0x22003b70`.

What the run establishes is a contract, not a single culprit. `IICCON`
(`+0x00`) resets with the boot ROM's `0x184` (`CK_REG` 4, `ACK_GEN`, byte
interrupt enabled) and the retail driver only read-modify-writes it, so the
model carries the inherited value; zeroing that value alone does not stop the
boot, because the driver's own writes set the enable bits it needs. Two further
parts of the contract matter:

- **The line is an AND, and it has more than one source.** VIC0 line 21 is
  asserted while `IICCON[13:8] & IICSTAT2[13:8]` is non-zero, re-evaluated on
  every write to either register. START and STOP set those bits too, so a
  driver that waits for the STOP interrupt wakes.
- **A byte takes time.** The drivers write `IICDS`, start the byte with
  `IICCON` bit 4, and only then retire the previous interrupt by writing
  `IICSTAT2`. A byte that completes on the start write has its fresh interrupt
  wiped by that acknowledge, and the transfer stops for ever; the completion
  therefore lands on the next machine tick, after the batch that started it.

Measured at a fixed budget of 150,000,000 instructions on the same image and
disk, so host load cannot change the answer: the build before this change makes
**no LCD register write at all**; the fixed build reaches the panel's
first-setup writes from `0x080c9cac`..`0x080c9ccc` (`+0x00` = `0x80000000` then
`0x80100db1`, `+0x88` = `0x01000000`, `+0x20` = `0x33`, `+0x7C` = `0x804`) and
services VIC0 line 21 (the count follows host time even under a fixed
instruction budget, so it is not quoted). It still issues **no ATA command, no panel
command and no pixel write**, so the screen stays black. (Wall-clock counts and
single sampled end pcs are not quoted here: the machine's tick and `--seconds`
both follow host time, so interrupt counts and the end pc move between repeats
of the same build, and only presence and the LCD writes are stable.)

The honest scope of that claim, measured the same way: reverting the `IICCON`
reset value to zero, dropping the status bit from an `IICCON` read, or making
every PMU read return zero each still reaches the same five writes and the same
337 covered pages. So the boot depends on the *set* -- the transfer completing,
the line being raised, the status being readable, the PMU answering -- and no
single one of those is a proven gate on its own. What is proven is the
difference the whole change makes: before it the guest never touches the panel
at all.

**The new stall, named and located.** Code coverage (4 KiB pages) is the proof
that the boot is not merely slow: 337 pages of the 16 MiB code window the
coverage map covers (the image's own code is 2,596 pages) are executed at 5 s,
15 s and 45 s -- identical -- so the boot stops reaching new code within 5 s. From there it polls the power controller: `0x04`/`0x05` (INT3 and
INT4, read-to-clear) and `0x52`/`0x53` (ADCC3/ADCC2, the ADC result pair) at
about 57 Hz, with roughly 870 writes each to `0x00`..`0x03` (INT1..INT4), and
never progresses. Forcing the ADC registers to `0xff` changed nothing, and
raising the STOP interrupt as well changed nothing, so the wait is not on a
value this model can invent: the next step is the guest code around the poll,
not another PMU register guess.

The poll has an address now: `VPOD_PMU_TRACE` prints the pc of each transfer,
and those transfers come from `0x083621dc`, `0x08362340` and `0x0836261c` --
the same `0x08362xxx` module that polls the engine block. That is where the
next session starts.

The same contract is now in the device machine (`firmware/runner/s5l8702.c`):
`IICCON` reset `0x184`, the deferred completion event in the machine tick, the
AND-of-both-registers line on VIC0 21, and a read of `IICCON` that reports bit
4 while a byte is done. That machine has no self-test harness of its own, so
its copy of the contract is compiled and deployed but **not exercised** -- it
inherits the shape of the Classic code and nothing more, and the first task for
it is a test, not another port. On the connected player the current tree was built, deployed and booted: it
presents its own menu (`evidence/classic-20261207/y2-ipod-menu.png`), which
is the same runner the Classic machine builds from.

### The startup gate, its exact input, and the reset the machine does not model (2026-12-07)

The body does not stop by accident: it decides, and the decision is one function.

- `0x083899B8` reads a value and passes it to `0x082B32E4`. That function returns 1
  only when `(value >> 16) == 0x13` and `(value & 0xffff) >= 0x300`; otherwise the
  caller answers with `0x082B3A44(3)` and falls into `0x0835E934`.
- `0x0835E934` is not a hang: the call at `0x0835E944` (`bl 0x08031628`) stores 0 to
  the watchdog (`0x3C800000`) and the software-reset magic `0xAA5` to `0x3C500050`
  (the clock/reset block at `0x3C500000` + 0x50). The wait loop the guest then sits
  in is `0x0835E94C` = `0xEAFFFD77` (`b 0x0835DF30`), reachable only because the
  reset never happens; on silicon the SoC reboots at the write, so that loop is
  never run.
- Read the image at the right offset or every instruction moves by 0x800: the body
  is loaded from **file offset 2048**, so guest `A` is at file
  `A - 0x08000000 + 0x800`. Decoding the file without it produced the earlier
  "`mov r0,r0` ×4, `b #-24` at `0x0835E94C`" reading, and the redirect of that
  non-existent spin word (which is how the host run "reached the kernel idle");
  `0x0835E95C` actually holds the data word `0x88575DEC`. There is no spin to patch.
- The value comes from `0x080DB42C`, a cached accessor: it returns
  `*(u32 *)(0x08A1A330 + 0x84)` and caches it at `0x089D3100`, treating
  `0x7FFFFFFF` as "not filled". The object at `0x08A1A330` is filled by
  `0x08360668`, which asks `0x082B3A74(24)` for a record and copies **288 bytes**
  from the record's pointer into the object.
- `0x082B3A74(id)` is `0x2203FF00 + id`, so the gate reads the record at
  **`0x2203FF18`**: the word `0x53797349` (`"IsyS"`) followed at
  `0x2203FF1C` by a pointer to the 288-byte SysInfo copy. Byte `0x84` of that
  copy is the hardware revision the gate compares. The machine writes both the
  record and the copy, and a unit run now leaves the object's `+0x84` and the
  cache at `0x00130300`, so the gate returns 1 there.

What the unit then does is reset anyway, and that is the machine's gap rather
than the guest's: `runner-y2` had no SoC reset, so the wait loop parking the
guest at `0x0835E94C` was the end of the run. The machine now models the reset
at the write itself, not at any patched instruction:

- `0x3C500050 <= 0x00000AA5` latches a request (`note_software_reset()`,
  `RESET_MAGIC_REG`), logged as `reset N requested`, dumping
  `/tmp/reprise_{dram,iram}.bin` once under `VPOD_TRACE`;
- `s5l8702_take_reset()`, called from `mach_housekeeping()` beside
  `s5l8702_frame_poll()`, applies it between guest blocks: the register state
the image starts in (`entry_state`: pc `0x08000000`, cpsr `0x10`) and
  `vcpu_reset(VCPU_SVC|VCPU_I|VCPU_F)`, with **RAM, IRAM and every device left
  as they are**, because a warm reset does not clear them and the boot code
  re-initialises each device it wants;
- requests are capped at 3 (`RESET_LIMIT`): past that the machine stops rebooting
  and says so, so a boot loop reads as a loop rather than a hang.

One thing stood between any run and this: `disp_compose()` built its composite
into `uint16_t composed[PANEL_W * PANEL_H]`, 150 KB of stack, and the guest
thread died at the first frame poll (`FATAL: fault inside the runner (sig=11
addr=300b674c host pc=30028cac)`, `addr2line` -> `disp_compose`), identically
with `NOJIT=1`. The buffer is `static` now. No unit run has confirmed the reset
model or the fix yet; see the journal entry of 17:26 UTC for the state this was
left in and the exact command that must come next.

### The park, found in the guest's own state machine (2026-12-08)

The blocked waiter is the power-supply read that the disk power-up sequence
makes through the I2C engine. Its helper at `0x08362384`:

* writes `20` to the state byte at `0x089D2FED` and clears index/length/buffer at
  `0x089D2FF0`/`0x089D2FF4`/`0x089D2FF8`,
* clears `IICCON` bit 7, waits for `[0x3C600010] == 0`, writes
  `IICDS = (0x73 << 1) | 1` and `IICSTAT = 0xB0` (master receive, START),
* then loops on `0x08362438: bl wait_event(id=0x3D, timeout=100)`. A return of
  `5` (timeout) writes `23` to the state byte at `0x08362444` and the helper
  returns `0x60`; only state `24` returns `0`.

The byte-step routine `0x083621E8` walks `20 -> 22 -> 24` for a one-byte read:
state 20 takes the address phase, state 22 takes the data byte and sets 24. The
event it waits on, `0x3D`, is signalled from that same routine's tail
(`0x0836236C: mov r0, #0x3D; b signal`) and only when it was entered with a
nonzero argument - which is exactly what the interrupt thunk `0x0836237C` does
(`mov r0, #1; b <step>`). So the contract is: one byte event per byte, the ISR
steps the machine, the ISR signals `0x3D`, the task wakes.

Measured before the fix: the machine ran the loop, reached state 22 every time,
never wrote 24 (`count 0x083622F4 = 0` after 15 M instructions), and aborted at
`0x08362444` with the timeout code. The engine had been clocking the driver's
data byte only when the driver itself wrote `IICCON` bit 4, so the address event
arrived and the data event never did.

The fix is in the controller, not in the guest's expectations: in master
receive the controller clocks the next byte itself (`i2c_deliver` re-arms while
the transfer is busy and in receive mode), and `IICCON` bit 4 no longer clocks a
byte in receive mode because it is the pending flag the driver clears. After it,
one run writes state 24 three times and issues the first ATA command the Classic
guest has ever issued here, and coverage went from 340 to 446 image pages.

The second wall the same run exposed is in the interpreter, not the device: the
patched-firmware payload above the OS image (`0x08B3C000`, called by absolute
address) is the first Thumb code this machine executes, and its opening bytes
`ldrb r2,[r1,r3]` (`0x5CCA` at `0x08B3CF3C`) were refused because the Thumb
register-offset transfer handler had been placed under the `op >> 13 == 3`
label (0x6000..0x7FFF) instead of the 0x4000..0x5FFF one. With the handler in
its range the 30 M run no longer stops early.

## The receive contract settled, and where the guest lives now (2026-12-08, evening)

Measured with `--max-insns 30000000 --flat --bootinfo` (`--disk` attached). That
budget is now the only budget the harness and the direct runs use.

**The contract.** In master receive the controller clocks the data byte itself
once the address is acknowledged, and each delivered byte clocks the next; the
driver's `IICCON` bit-4 write retires the pending flag and is not what shifts
the byte. In transmit the same write still starts the byte the driver just
stored in `IICDS`. The two receive self-tests now assert what that contract
produces: the addressed register was read (`pmu_rc[0x87]`, `pmu_rc[0x88]`) and
the engine moved past it. They no longer assert that `IICDS` still holds the
value of the event that was retired, because under this contract the next byte
is already loaded by then - the earlier version of those checks encoded the
old "one byte per driver register write" model and could only pass with it.

**The park is gone.** With the receive contract as above, the guest's own state
byte `0x089D2FED` reaches 24 (written 504 times, last pc `0x0836230C`, the tail
of the byte-step engine) instead of stopping at 22 and timing out into 23, and
`VPOD_I2C_TRACE` shows multi-register bursts - one byte per retire, register
pointer stepping 0x00, 0x01, ... 0x4B, 0x4C - where the old model delivered the
address event and nothing else.

**Where it lives now: asleep.** At 30 M, 90 M and 200 M instructions the run
ends the same way: `IRQ line 8 (VIC0)` taken 23,367 times (one per ~690
instructions), 22,572 `WFI` sleeps, and the pc ring at the budget end is the
patched-firmware payload's timer interrupt service at `0x22002608`
(`push {r3-r11,lr}`, literal `0x3C700020`, `TSTAT` `0x3C700118`, scanning eight
channels and testing `0x4000`) alternating with the kernel's wait trampoline at
`0x0802DCE4`. Coverage stays at 340 pages, no ATA command, no panel command, no
USB window access. The guest is not stuck on an unemulated instruction and not
in an I2C timeout any more: it is idle, with a thread blocked on an event this
machine does not raise. The next step is the blocked thread itself - the wait
trampoline is entered from `0x0802DCE4` with the event id in `r0`, so counting
and dumping that call names the event, and then the device that must signal it.

**Harness/direct agreement.** The disagreement (`ata 0 / 340 pages` from the
harness, `ata 1 / 446 pages` from a direct run) was the budget: the harness ran
the guest with `--seconds 3`, a wall-clock budget that depends on host load and
on how fast the machine executes, while the direct runs used `--max-insns`. The
harness now uses `--max-insns 30000000` too, the ring is dumped on the
instruction limit as well as on the time limit, and both report the same
numbers for the same image (340 pages, 0 ATA commands at 30 M).

## ATA regression bisected: not the receive variant (2026-12-08, later)

The tree is green (`tools/test-vpod-classic.sh` all checks, `tools/test-all
--device off`), and the harness still measures the guest with
`--max-insns 30000000`. What is **not** recovered is the ATA command: a
deterministic run reports 340 image pages and `guest ata commands 0`.

**Bisect of the receive contract, measured at 30 M instructions on the same
image, same flags.** Three variants were built and run:

| receive model | state 24 | pages | ATA | self-tests |
|---|---|---|---|---|
| controller clocks on the deliver tick; `IICCON` bit 4 only retires the flag | reached (504x at 90 M) | 340 | 0 | 2 fail |
| controller clocks at the `IICCON` bit-4 write (the current tree) | reached | 340 | 0 | pass |
| clock gated by the retire, delivered on the tick | not reached | 340 | 0 | pass |

So the ATA step is **not** removed by the receive variant: every variant lands on
the same 340-page frontier. The variant kept is the second, because it is the one
that satisfies the guest's own handshake - the byte-step engine writes `IICCON`
with bit 4 set (`0x114` at `0x08362340` and `0x083621DC`) after every byte it
takes, and the two receive self-tests assert exactly that cadence (the
deliver-tick variant fails them, which is evidence about the contract rather
than a level to relax). A fourth measurement ruled out guest time as the cause:
making `WFI` advance one instruction instead of the time to the next match left
the frontier at 338 pages with no ATA command.

**Where the guest stops, disassembled.** The disk init runs once at about
8 M instructions. `0x08362D18` (ARM, `e92d4ff8` = `push {r3-r11,lr}`) looks the
device up by a signed byte id in an 80-byte-entry table (`count` at
`0x089D8A94` = 1, entry at `0x089D8AA4`, id byte at entry+4); a miss returns 5,
`[entry+0x44]` set returns 14, and on success it sets a word at `[entry+0x4c]`
and continues:

- `0x08362DD0 bl 0x082B3754` - the disk power sequence (the waiter that sleeps
  on event `0x3D` with a 100-unit timeout and returns `0x60` when it expires)
- `0x08362DEC bl 0x080D1108` - the block transfer itself
- `0x08362E00 bl 0x080CCD48` - result must be 3, otherwise the function returns
  91 (`0x5B`) at `0x08362E08` and the volume is never mounted

No ATA task-file register is ever written, so the failure is inside that path,
before the transfer reaches the controller. The I2C side is not the cause: the
power burst completes with no timeouts (state 23 absent from the store
histogram at 90 M while state 24 appears 504 times) and the ADC reply is
modelled (`0x52`/`0x53` carry the battery result, `0x57` = `0x80` conversion
ready, i.e. `ADCS3` bit 7).

**A budget caveat found while measuring.** `--max-insns` does not lift the
wall-clock cap: a 600 M run stops with `stopped: time limit` after about 200 M
instructions, so a larger instruction budget does not buy a longer run unless
the seconds limit is raised too. Guest time is therefore capped at about four
seconds in every run today, which is short for a boot that retries a 100 ms
timeout.

## Deterministic budget, PMU supply reply, and the byte-step wait (2026-12-08, latest)

**The budget is honoured now.** `--max-insns` used to be cut short by a 5 s
wall clock (`stopped: time limit` at about 200 M instructions), so two runs of
the same image measured different things and no run could prove anything about a
guest retrying a 100 ms timeout. An instruction budget now supersedes the wall
clock: a 60 M run ends with `stopped: instruction limit`, and the harness
measures the guest with the same `--max-insns 30000000` the direct runs use.

**New probe.** `VPOD_ARG=<pc>[,<pc>...]` prints r0-r3 the first few times each
named instruction executes (bounded, off by default). A pc ring says where a
guest stopped; this says what value decided it.

**PMU supply reply.** The class-2 supply burst (pointer 0x50..0x66) reads
0x55..0x57 for the ADC result. Those registers started at zero, so the power
manager read 0 V for the battery rail on every poll. They now hold the last
conversion from reset: ADCS1 = result bits 9:2, ADCS2 = 0 (reserved), ADCS3 =
bits 1:0 with conversion-done in bit 7 (`0x80`) - the same split
`pmu_write()` already produced when the guest starts a conversion by writing
ADCC1 bit 0, and the value the guest's own polls of 0x57 already saw. The guest
read that consumes this is the supply burst's bytes for 0x55/0x56/0x57, taken
from the same helper that also reads MBCS1 (0x4b) and OOCSTAT (0x12).

**Where the guest is now: inside the disk power sequence, in the byte-step
engine.** With the probe, the disk path is: `0x08362D18` device lookup
(count at `0x089D8A94`, entry `0x089D8AA4`, id byte at entry+4) succeeds and
continues, `0x08362DD0 bl 0x082B3754` is entered with `r0 = 1`, and it never
returns. Inside it, the engine at `0x08362384` is entered with `r0 = 0x73`,
`r1 = 1`, runs its register polls (0x00, 0x02, 0x4b), and at `0x08362438`
(`bl` with `r0 = 0x3D`, `r1 = 100`) the wait returns 0 once and then 5 on the
next call; 5 is the timeout, `0x08362444` stores state 23 and the helper returns
`0x60`. Every register poll in that engine shows the same 0-then-5 pattern, so
the engine gets one wakeup per transfer where its state machine expects one per
byte. That is the current blocker: `0x08362438`, event `0x3D`, needs a wakeup
after each byte, and the machine delivers only the first.

Kept from this pass: the receive data register read (`IICDS`) now also clocks
the next byte when nothing is already in flight, because the engine reads IICDS
before rewriting IICCON and that rewrite does not always keep bit 4.

**Red, stated plainly: the suite does not pass right now.** Five ATA checks fail
(`IDENTIFY completes after one 512-byte block`, `IDENTIFY word 49 has LBA
support`, `IDENTIFY word 60 counts 4 KiB sectors`, `LBA 23381 x 4 KiB is the
FAT32 boot sector`, `a 32-bit read spans into the next sector`). They come from
ATA work that is being edited in `classic.c` at the same time as this change:
a build of this file from before those edits passes 68 checks, and the five
failures reproduce with this pass's `IICDS` change removed, so they are not
caused by it. The harness also now falls back to
`firmware/.cache/classic/classic-disk.img` when the extracted volume `E.img` is
absent, because the ATA model reports the attached volume's geometry and a
missing file measured a zero-sector disk.

## Green again, and the byte-step wait measured to its exit test (2026-12-08, final)

**Suites.** `tools/test-vpod-classic.sh` passes every check (68 self-test checks
including the ATA group) and `tools/test-all --device off` reports 58 passed, 0
failed. No assertion was relaxed, removed or zeroed; the guest-side line still
reports the run's real numbers (`ata commands 0`, 340 image pages).

**Reconciled with the parallel ATA work rather than reverting it.** The ATA model
serves the task file through the bridge: a register cycle publishes its answer at
`+0x7c` (`PIO_RDATA`), and the PIO *data* port is `+0x54` (`DTR`). The five
failing checks were reading data words out of the answer port, which is one-shot
by design, so the controller never advanced and IDENTIFY looked empty. Two
changes, both in the model's own terms:

- a 32-bit cycle on the 16-bit data port now returns *two* words (and rolls into
  the next sector when the first word ends the window), which is what the
  32-bit copies and the "spans into the next sector" check describe;
- the self-test's data reads address `DTR` instead of the answer port; every
  assertion (IDENTIFY completion, word 49, word 60, FAT32 boot sector at
  LBA 23381, 16/32-bit widths, sector spanning) is unchanged.

The harness also falls back to `firmware/.cache/classic/classic-disk.img` when
the extracted volume `qemu/E.img` is absent: the ATA model reports the attached
volume's geometry, so a missing file measured a zero-sector disk.

**Deterministic budget.** `--max-insns` now supersedes the 5 s wall clock. A 60 M
run ends with `stopped: instruction limit`; before this, a 600 M run ended with
`stopped: time limit` after about 200 M, which is why no run could say anything
about a guest retrying a 100 ms timeout. The harness measures with the same
`--max-insns 30000000` the direct runs use.

**PMU supply reply.** ADC result registers `0x55`/`0x56`/`0x57`, read out of the
23-byte class-2 supply burst (pointer 0x50..0x66), now hold a conversion from
reset: `ADCS1` = result bits 9:2, `ADCS2` = 0 (reserved), `ADCS3` = bits 1:0 with
conversion-done in bit 7. Each is answered by a read the driver itself performs
in that burst; `MBCS1` (0x4b) still reads on-battery/no-charger and `OOCSTAT`
(0x12) reads `0xe1` (BATOK/SYSOK/TMPOK), which is what keeps the power manager
out of its reset path.

**The wait, disassembled to its exit test.** The engine's byte loop is:

```
0x0832424  bl 0x802D398        ; interrupts enabled?
0x083242C  beq 0x083244C       ; no: synchronous step path
0x0832430  mov r1, #100
0x0832434  mov r0, #0x3D
0x0832438  bl 0x802CFC8        ; wait_event(0x3D, 100)
0x083243C  cmp r0, #5          ; 5 is the TIMEOUT return
0x0832440  bne 0x0832468       ; anything else: a byte event, go on
0x0832444  strb r7, [r4, #1]   ; state 23 stored on timeout
0x0832468  ldrb r0, [r4, #1]
0x083246C  cmp r0, #23
0x0832470  bcc 0x0832424       ; while state < 23, wait for the next byte
```

Measured with `VPOD_ARG=0x08362444`: the first wait on event `0x3D` returns 0
(the address answer), the loop goes round, and the *second* wait returns 5, so
`0x0832444` stores state 23 and the helper returns `0x60` before the driver's
follow-up reads. Every register poll in that engine (0x00, 0x02, 0x4b) shows the
same 0-then-5 pair, so the machine produces one byte event per transfer where the
engine needs one per byte.

Three model changes were tried against that measurement and each was reverted
because the numbers did not move (still 340 pages, `ata commands 0`): arming the
first data byte on the address tick, clocking the next byte when the driver
reads `IICDS`, and bounding the `WFI` idle advance from 400 000 instructions to
one interpreter batch. The receive path therefore stays the retire-clocked
variant the driver's own `IICCON` bit-4 writes ask for, and the next thing to
measure is *when* the second byte event is raised relative to
`wait_event(0x3D, 100)` - the engine needs it inside that window, and the model
raises it on the next timer tick after the retire.

## The wait's return contract, the guest's own byte writes, and where the gate now sits

### 1. What 0x0802CFC8 actually returns (disassembled, not inferred)
`0x0802CFC8` is a thunk, and the chain is four levels deep:

```
0x0802CFC8  ldr pc, [pc, #-4]   ; -> 0x220043E0
0x220043E0  push {lr}; sub sp, #52
0x220043E8  strd r0, [sp, #40]  ; save (event id, timeout)
0x220043EC  mov r0, #0
0x220043F0  str  r0, [sp, #36]  ; the result slot starts at 0
0x220043F4  mov r0, #1; str r0, [sp, #32]
0x22004400  str  sp, [sp, #48]
0x22004404  bl   0x22003660     ; -> 0x0802DCA8
0x22004408  ldr  r0, [sp, #36]  ; return the result slot
0x22003660  ldr pc, [pc, #-4]   ; table of thunks; entry 0 -> 0x0802DCA8
0x0802DCA8  mrs r2, CPSR; msr CPSR_c, #0x93
            push {r0-r12, lr}; ldr r4, =0x22008AF4; strb #1, [r4]
            ldr sp, =0x08B3B1B0          ; switch to the sleep stack
            bl 0x0802CF08                ; the scheduler
            strb #0, [r4]  ; restore CPSR/registers and return to the caller
```

So the call is a *sleep* whose return value is the scheduler-written slot at
`[sp+36]`, and the value 5 the caller tests at `0x083243C` is its expiry code.
Measured with `VPOD_ARG=0x08362444`: the first wait returns **0** - the byte event
arrived inside the deadline - and every later one returns **5**, i.e. the
deadline expired with no event. `0x0832440 bne` then treats any non-5 value as a
delivered event; `0x0832444 strb r7,[r4,#1]` (r7 = 23) is the expiry path.

### 2. The guest does write once per byte, so the receive contract stands
`VPOD_I2C_REG_TRACE` now names reads as well as writes. One transfer, with the
instruction count of each access:

```
24979524 IICCON   <- 0x0184 pc 0x0836261C   ; enable, bit 4 clear
24979544 IICDS    <- 0x00E6 pc 0x08362630   ; address (0x73<<1)|read
24979549 IICSTAT  <- 0x00F0 pc 0x08362644   ; write start
24979628 IICDS    <- 0x004B pc 0x0836225C   ; the register index
24979633 IICCON   <- 0x0194 pc 0x08362340   ; bit 4 SET: clock the byte
24979640 IICSTAT2 <- 0x1100 pc 0x08362358
24979646 IICSTAT2 <- 0x3F00 pc 0x083621C8   ; ack, inside the handler
24979654 IICCON   <- 0x0194 pc 0x083621DC   ; bit 4 again for the next byte
```

Every byte is preceded by its own `IICCON` bit-4 write and each is retired by an
`IICSTAT2` write - the retire-clocked contract is what the driver asks for, so it
stays. What the trace also settles is that the byte supply is no longer the
constraint: over the 24 M..30 M window the model delivers **437 bytes**, each one
logged with `irq 1`, i.e. the line condition holds at delivery time, and the
handler at `0x083621C8`/`0x083621DC` **does run** (its `r0` is the `0x3F00` ack,
then `IICCON` 0x114/0x184/0x194) - yet event `0x3D` is signalled only once per
transfer, so the second wait still expires.

Two model changes were tried against that measurement and reverted, each because
an existing check or the numbers refused it: delivering a byte on demand when the
driver asks again while one is in flight (the self-test's "an IICCON write while
a byte is in flight clocks nothing" forbids it), and bounding the `WFI` idle
advance. The gate is now the *event*, not the byte: the handler runs, so the next
question is which state bit that handler needs to fall through to its signal.

### 3. The ATA data port, reconciled with the concurrent work
`IDENTIFY` is read as 128 32-bit cycles and its 512 bytes are assembled from all
four bytes of each value, so a 32-bit data cycle on the 16-bit port **must**
return two words (low = word n, high = word n+1, rolling into the next sector).
A newly added check asserted the opposite ("a 32-bit data read still takes one
16-bit word"), which cannot hold together with `IDENTIFY completes after one
512-byte block`; I restored the two-word read and corrected that check and its
neighbour to the contract the block read proves. The data port also stays `+0x54`
(`DTR`) with `+0x7c` as the one-shot answer port, and the hardware map ledger's
two rows now cite the string the tests actually carry (`LBA 187048 x 512` is the
same byte 95,768,576 as `LBA 23381 x 4 KiB`).

### 4. State
`tools/test-vpod-classic.sh` passes (68 self-test checks, I2C and ATA groups
included); `tools/test-all --device off` 58 passed, 0 failed. Guest: 340 pages,
highest `0x08b3e000`, `ata commands 0`, 1096 I2C bytes, ending on
`instruction limit` at 30 M.

## Where event 0x3D is signalled, and the one branch that decides it

The byte-step engine's tail is the whole story. `0x083621E8` is the step; its
first two instructions take the caller's argument into the register the tail
tests (`0x083621F0 mov r2, r0`), and the step ends:

```
0x0832344  ldr  r0, [ip, #16]      ; IICUNK10 at 0x3C600010, wait for 0
0x0832350  ldr  r0, [ip, #32]      ; IICSTAT2 at 0x3C600020
0x0832354  orr  r0, r0, #0x100     ; "a byte was transferred"
0x0832358  str  r0, [ip, #32]
0x083235C  bl   0x083621B0         ; ack IICSTAT2 0x3F00, spin +0x10, rewrite IICCON
0x0832360  cmp  r2, #0             ; <- the gate
0x0832364  popne {r4-r8, lr}
0x0832368  movne r0, #0x3D         ; signal the wait's event
0x083236C  bne  0x0802CFA8         ; tail call: signal(0x3D)
0x0832370  pop  {r4-r8, pc}        ; argument 0: complete the step, signal nothing
```

The two callers pass different arguments: the polling branch of the wait loop
calls it as `0x0832458 mov r0, #0; bl 0x083621E8` (step, no signal), while the
interrupt thunk `0x0836237C` enters the step with **1**. Measured with
`VPOD_ARG=0x083621e8,0x0836237c`: every observed entry to `0x0836237C` is
followed by a step entry with `r0 = 1`, so the interrupt path *is* the signalling
path and the machine is delivering the bytes that reach it (437 per 6 M
instructions, each logged with the line condition true).

What is therefore still unproven is whether the tail is actually reached with
`r2` intact: `r2` is read **after** `bl 0x083621B0`, so the signal depends on
that helper leaving `r2` alone, and the helper is the one the machine answers at
`0x083621C8`-`0x083621E0` (read `IICSTAT2`, write-one-clear `0x3F00`, poll
`0x3C600010` until zero, read `IICCON`, rewrite it). If the rewrite of `IICCON`
inside that helper is what the machine should treat as the next byte's start, the
step's own `IICSTAT2 |= 0x100` write is redundant and the guest's state byte
stays below 23; if it is not, the signal fires and the wait returns 0. That is
the single remaining branch to measure, and it is a guest-code question with an
address, not a model guess.

## The ATA drive's unit, corrected in place (and the IDENTIFY length with it)

Three checks in the ATA group described a 512-byte LBA space while the model still
served 4096-byte blocks, so IDENTIFY never drained, word 60 was reported in the
wrong unit, and the FAT32 boot-sector read landed eight sectors away. Fixed on
the model side, because the standard and the guest's own mount arithmetic agree:

- `ata_load_sector` reads at `lba * 512` and loads 512 bytes. The image's own
  4096-byte layout belongs to the disk layer (`s5l8702_disk_block_bytes`), not
  to the task-file port.
- IDENTIFY's `ata_left` is **512**, not 4096: IDENTIFY DEVICE is 256 words
  whatever the drive's logical sector size, and serving a 4 KiB block left DRQ
  set after the standard 512-byte read, which is what "IDENTIFY completes after
  one 512-byte block" caught.
- Word 60 counts `disk_size / 512`; word 106 is 0 and word 117 is 256, because a
  drive that presents 512-byte logical sectors must not claim a larger unit in
  either field -- the guest sizes its buffers and its mount arithmetic from them.

Measured after the change: the self-test runs **68 checks, 0 failures** on the
extracted volume, and the 32-bit data read still returns two words (IDENTIFY
assembles 512 bytes from 128 of them), the write path still stores two words for
a 32-bit store, and `ata_multiple` / `ata_witness` / `DISK_WITNESS_MAX` are
untouched.

## State after all of it
Guest, 30 M instructions, `reprise.body` with the disk: **340 of 4096 image
pages**, highest `0x08b3e000`, `guest ata commands 0`, 1096 I2C bytes,
`stopped: instruction limit`. The byte engine still returns `0x60`; the signal
branch is the one named above (`0x0832360 cmp r2,#0`).

## The byte engine's state machine, the r2 gate, and where it actually parks

**`0x083621B0` preserves r2 — measured, not assumed.** Its whole body is
`ldr r1,[pc,#44]` then a poll of `0x3C600010`, `IICSTAT2 |= 0x3F00` (ack), a
second poll, then `ldr r0,[r1]; str r0,[r1]` (rewrite `IICCON`) and `bx lr`. It
writes only `r0` and `r1` and contains no `bl`, so the `cmp r2,#0` at `0x0832360`
sees exactly the argument the step was entered with: 1 from the interrupt thunk
`0x0836237C`, 0 from the polling call at `0x0832458`. The gate is therefore not
"is r2 clobbered" — it is "which of the two call sites runs".

**The step's state machine** (`0x083621E8`, state byte at `0x089D2FEC`):

```
state 10 (0x0832218)  transmit: take a byte from the caller's buffer, store it
                      in IICDS, advance state; last byte -> 0xD0
state 20 (0x083227C)  receive start-up: waits IICSTAT bits, writes 0x90
state 21 (0x08322B4)  receive: ldr r7,[ip,#12] (IICDS) -> store the byte in the
                      caller's buffer, bump the count, and when the count reaches
                      the request length move to state 22 and set lr=1
state 22 (0x08322E0)  end of burst: ldr r0,[ip,#12] (the last byte), store it,
                      state = 24, wait 0x3C600010, IICSTAT = 0x90 (receive+stop)
tail     (0x0832308)  cmp lr,#0 -> only the lr=1 path clears IICCON bit 7,
                      sets IICSTAT2 |= 0x100 (0x0832358), acks via 0x083621B0,
                      and then signals 0x3D when r2 != 0
```

Measured at the instruction limit, the engine's own state word `0x089D2FEC` reads
`0x00001640`: **state 22, count 0**. So the burst's last byte was taken and the
engine is sitting in its end-of-burst state, whose only transition (state 24, the
"I am done" state the wait loop tests at `0x0832470 cmp r0,#23`) requires one
more step call. That call must come from another interrupt; the model's delivery
raises the line per byte and the ISR does enter the step, so the remaining
question is which call site produced the lr=1 step that set state 22 — the
interrupt one (which signals `0x3D` on its tail) or the polling one at
`0x0832458` (which cannot signal, because it passes 0). The run's behaviour —
`wait_event` returning 5 immediately afterwards and `0x0832444` storing state 23
— is exactly what the polling call site produces.

**Model change tried and reverted:** making `IICSTAT2` re-latch bit 0x100 while a
receive byte is latched (the guest's own `IICSTAT2 |= 0x100` at `0x0832358` is
cleared by the write-one-to-clear rule). It broke seven self-test checks and
moved no guest numbers, so it is not in the tree; the clear semantics that the
ATA and I2C groups pin stay as they are.

## State
`tools/test-vpod-classic.sh` rc 0 (68 self-test checks, I2C and ATA groups), the
guest-side line reads `ata commands 0, ... image pages 340`; `tools/test-all
--device off` 58 passed, 0 failed. Guest, 30 M: 340 of 4096 pages, highest
`0x08b3e000`, `guest ata commands 0`, `stopped: instruction limit`.

## The publisher edge, and why the engine still idles at 22

The tail of the byte step (`0x0832314`-`0x0832358`) sets `IICSTAT2 |= 0x100` to
hand the byte it just took to the next step, then calls `0x083621B0`, whose second
instruction writes `IICSTAT2 |= 0x3F00` -- the acknowledge, which *contains the
bit just set*. Read as a plain write-one-to-clear, the model therefore wiped the
byte event the driver had just published. The model now latches the controller's
line when a write publishes bit `0x100` (`vic_raise(c, 0, 21)`), independently of
the status register, which is how the hardware can acknowledge 0x3F00 immediately
after publishing. The status register's own clear semantics are unchanged, so the
I2C and ATA groups are untouched; the self-test runs 71 checks with no failures
with it in place.

Measured effect on the guest: none. A 30 M run still reports 340 of 4096 pages,
`highest 0x08b3e000`, `guest ata commands 0`, `stopped: instruction limit`.

**What the parked engine actually says.** `0x089D2FEC` reads `0x00001640` -- byte
1 (the state the step dispatches on) is `0x16` = 22, `[0x089D2FF0]` (the running
count the receive branch writes) is **0**, `[0x089D2FF4]` (the request length the
receive branch compares against) is **1**, and `[0x089D2FF8]` is the buffer
pointer. A state-21 step with count 0 and length 1 would leave state 22 *and*
store count 1, so the observed pair (22, count 0) says the state was put at 22
**without** the receive branch running: the transfer layer parked the engine in
its end-of-burst state before any byte of that request was consumed. The next
step invocation is therefore the one that must read `IICDS`, store the byte, move
to state 24 and stop the bus -- and it must arrive from the interrupt thunk
`0x0836237C`, because the polling call at `0x0832458` passes 0 and cannot signal
`0x3D`. That is the exact remaining condition: **one step invocation with the
engine at state 22, entered with `r0`/`r2` = 1, which needs a byte event to be
pending at `0x0836237C` after the transfer layer parked the engine.**

## State
`tools/test-vpod-classic.sh` rc 0 (71 self-test checks, I2C and ATA groups,
`ata_multiple`/`ata_witness`/`DISK_WITNESS_MAX` intact); `tools/test-all --device
off` 58 passed, 0 failed. Guest: 340 pages, `highest 0x08b3e000`, `ata commands
0`, 1096 I2C bytes, `stopped: instruction limit` at 30 M.

## What the transfer helper actually waits on, and why 0x3D is not it

`0x08362384` is the receive entry point, and its literal pool decodes it exactly
(`0x08362490` = `0x089D2FEC` engine struct, `0x08362494` = `0x2200ADAC`,
`0x08362498` = `0x3C600000` I2C base):

```
0x0836238C  mov r7, r0                ; device
0x08362390  mov r0, #20
0x08362394  strb r0, [r4, #1]         ; park the engine at state 20
0x083623A4  stmib r4, {r0, r1, r2}    ; +4 = 0 (count), +8 = length, +12 = buffer
0x083623C0  ldr r0, [r5]              ; r5 = 0x2200ADAC  <-- the "event id"
0x083623C4  mov r1, #100
0x083623C8  bl 0x802CFE0              ; wait(value, 100)
0x083623D0  beq 0x083623AC            ; loop while it returns 0
```

So the identifier this helper passes as the event is **the value held in IRAM at
`0x2200ADAC`** — not a constant. Measured with `VPOD_ARG=0x08362384,0x083623c8`,
successive calls pass `0x00012106`, `0x000155ea`, `0x0001a6cf`, while the word
itself reads `0x00A98D9E` at the instruction limit: it is a monotonically
increasing tick counter in IRAM, i.e. the helper is waiting on *time*, with a
100-unit budget, and looping while the wait reports 0. The `mov r0, #0x3D` at
`0x0832434` belongs to the other engine function at `0x0836241C`, whose state byte
and register polls are what earlier sessions measured; the two are different
waiters and must not be conflated.

This also explains why the model cannot "raise 0x3D" into this helper: nothing in
it consumes an event id of 0x3D. Its exit condition is the tick word at
`0x2200ADAC`, which the guest's own code advances. The step's tail
(`0x0832308`) still signals `0x3D` through `0x0802CFA8`, and the caller that
turns that into progress is the one at `0x0836241C`, not this delay loop.

## State
`tools/test-vpod-classic.sh` rc 0 (71 self-test checks, I2C and ATA groups
intact); `tools/test-all --device off` 58 passed, 0 failed. Guest, 30 M: 340 of
4096 pages, `highest 0x08b3e000`, `guest ata commands 0`, 1096 I2C bytes,
`stopped: instruction limit`.

## Every writer of the engine state byte, measured (VPOD_STORE_HIST)

`VPOD_STORE_HIST=0x089d2fec:4` histograms every store into the engine's state
word, keyed by value and the pc that made it. One 30 M run:

```
state 0x0A (10)  x385  pc 0x0836230C   step tail, transmit states
state 0x0B (11)  x58   pc 0x08362674
state 0x0C (12)  x115  pc 0x0836230C   step tail
state 0x14 (20)  x115  pc 0x08362394   0x08362384 parks the engine
state 0x16 (22)  x115  pc 0x0836230C   step tail: end of burst
state 0x17 (23)  x132  pc 0x08362444   the wait loop's timeout path
```

**State 24 is never written.** So the state-22 branch (`0x08322E0`, which stores
24) never executes, and the caller's verdict is exact: `0x083247C ldrb r0,[r4,#1]`
/ `0x0832480 cmp r0,#24` / `0x0832484 movne r0,#96` -- return `0x60` unless the
state is 24. The 132 stores of 23 are the 100-tick wait expiring, not a
success path.

The state-20 branch explains why 22 is reached with `count = 0` and `length = 1`
(no state-21 step): at `0x08322A4` it compares `r1` (count + 1) with `r6` (the
request length) and, when not less, jumps to `0x08322D4` -> state 22 with `lr = 1`
directly. A one-byte request therefore never passes through state 21, and the
count stays 0.

**The missing event, exactly.** The tail's `lr = 1` path ends by clearing
`IICCON` bit 7 (`0x0832324 bic r0,r0,#0x80`), writing `IICSTAT2 |= 0x100`
(`0x0832358`), acking through `0x083621B0` and signalling `0x3D`. The next step
-- the only one that could store 24 -- has to come from the interrupt thunk
`0x0836237C`, and it never arrives: 115 bursts reach 22 and every one of them
ends in a timeout. Three model attempts to keep that published byte alive were
measured and rejected: re-latching `IICSTAT2` bit `0x100` while a byte is latched
(7 self-test failures), holding the event as a level re-raised every timer tick
(coverage collapsed 340 -> 126 pages: the handler re-enters instead of running
once), and the same level retired at interrupt-take (still 126 pages). The
one-shot publisher edge that is now in the tree -- a write publishing `0x100`
raises line 21 once -- leaves the boot at its measured 340 pages, so it is kept
as a correct-but-insufficient rule, not as a fix.

## State
`tools/test-vpod-classic.sh` rc 0 (71 self-test checks), `tools/test-all --device
off` 58 passed / 0 failed. Guest: 340 of 4096 pages, `highest 0x08b3e000`, `ata
commands 0`, 1096 I2C bytes, `stopped: instruction limit` at 30 M.

## Transfer-length provenance: the guest really asks for one byte

`VPOD_STORE_HIST=0x089d2ff4:4` over a 30 M run lists every writer of the engine's
request-length field:

```
length 0  x1    pc 0x220001A0   boot-time clear
length 1  x248  pc 0x083623A4   0x08362384 (the park helper's stmib)
length 2  x19   pc 0x083625D8
length 3  x19   pc 0x083625D8
length 6  x2    pc 0x083625D8
```

The class-2 supply burst is **23 separate one-byte transfers**, not one 23-byte
transfer: the helper is entered 248 times and always with `r1 = 1` (its argument
is the length it stores). The 2/3/6 requests come from a different caller at
`0x083625D8`. So length 1 is correct, count 0 is correct for a one-byte request
that the state-20 branch takes straight to state 22, and there is nothing to fix
at the source. That closes the first question: the failing unit is one byte, and
115 parks plus 132 timeouts are 115 one-byte transfers that never complete.

## Line 21: raised, then dropped by the acknowledge in the same interrupt

`vic_raise()` only ever ORs a bit into `raw[which]`; it never clears. Takes are
counted per source in `line_irqs[]` and the run reports them. On the unmodified
baseline: **line 21 serviced 460 times** in 30 M instructions, against **115
publications** (`IICSTAT2` writes of bit 8 alone, pc `0x0832358`). So the line is
not "never raised": it is raised 115 times from inside the handler, and the
handler's own acknowledge — the VIC write that clears `raw[0]` bit 21 — runs
afterwards in the same interrupt and drops it. That is the second question
answered: **raised and lost**, not never raised.

## The model change that follows, and its measurement

The publish and the acknowledge are distinguishable by value: the engine
publishes with bit 8 **alone** (`0x0832358`), and acknowledges with all of
`0x3F00` at once (`0x083621C4`), which also contains bit 8. Treating the two
alike latched on every acknowledge. The model now latches only the publish and
re-asserts it **once, at the VIC acknowledge** (`VIC 0x30` and `0xF00` paths),
which is the moment the hardware would let the next step see a pending byte:

```
if ((val & 0x3f00u) == 0x100u) { c->i2c_pub = 1; vic_raise(c, 0, 21); }   /* publish */
/* at the acknowledge, after raw[] is cleared: */
if (c->i2c_pub && which == 0) { c->i2c_pub = 0; vic_raise(c, 0, 21); }
```

Measured with it: the boot is intact (**340 of 4096 pages**, `highest
0x08b3e000`), line 21 takes go 460 -> 461, the self-test stays at 71 checks with
no failure, and **state 24 is still never written** (`0x089D2FED` histogram:
`0x0A` x385, `0x0B` x58, `0x0C` x115, `0x14` x115, `0x16` x115, `0x17` x132).
The handoff is in place and correct in principle, and it is not sufficient.

## State
`tools/test-vpod-classic.sh` rc 0 (71 self-test checks, I2C and ATA groups), the
guest line reads `ata commands 0 ... image pages 340`; `tools/test-all --device
off` 58 passed, 0 failed. Guest, 30 M: 340 pages, `highest 0x08b3e000`, `ata
commands 0`, 1096 I2C bytes, `stopped: instruction limit`.

## The exact remaining condition
One more step invocation at state 22 is needed, and it must be the thunk entry
`0x0836237C` (`mov r0,#1; b 0x083621E8`), because the polling call at `0x0832458`
passes 0 and cannot signal. The post-acknowledge re-assert now exists, so the
next measurement is which handler the 461 line-21 takes actually enter: if the
guest's handler for line 21 is not the one that reaches `0x0836237C`, the
re-assertion lands in the wrong handler and the engine never sees it. That is a
single identification: dump `r0`/`lr` at the VIC vector entry the machine delivers
for line 21 and compare it with `0x0836237C`.

## The line-21 vector entry, measured (VPOD_IRQ_TRACE=21)

The machine does not deliver line 21 to `0x0836237C`. With the probe printing the
pc, lr and r0 at the moment the exception is taken:

```
irq 21 from 0x08362620 entry pc 0x00000018 lr 0x08362624 r0 0x00000194
irq 21 from 0x08362648 entry pc 0x00000018 lr 0x0836264c r0 0x000000f0
irq 21 from 0x08362418 entry pc 0x00000018 lr 0x0836241c r0 0x000000b0
```

The entry is the ARM IRQ vector `0x00000018`; the interrupted pcs are inside the
guest's own delay/poll loops at `0x08362620` and `0x08362648` (waiting on
`[r6,#16]`) and at `0x08362418`. So the handler is reached through the kernel's
VIC dispatcher, and the code the byte actually wakes is `0x08362600`, not the
engine thunk.

`VPOD_ARG=0x083621e8,0x0836237c,0x083621c8,0x08362600` shows the per-byte order:

```
0x083621c8  r0 0x00003f00   ack (IICSTAT2 |= 0x3F00)
0x08362600  r0 0x00000001   the wake/consume entry, r1 = 0x64
0x0836237c  r0 0x0836237c   the thunk
0x083621e8  r0 0x00000001 r2 0x00000000   the step, entered with r0 = 1
```

So the step *is* entered with `r0 = 1` after each publish: the thunk path runs,
and "the step's r0 comes from a path other than the interrupt" is false, as is
"entered with r0 = 0". The handoff is not landing in the wrong handler either;
`0x08362600` is the guest's own consumer for this line.

## The state-22 case, from the literal dispatch

```
083622b4  cmp r0,#21 ; bne 0x083622e0
083622bc  ldr r7,[ip,#12] ; str r1,[r5,#4] ; add r1,r1,#1 ; cmp r1,r6
083622cc  strb r7,[r4,r3] ; blt 0x08362308
083622d4  mov lr,#1 ; mov r0,#22 ; b 0x08362308      <- 21 -> 22
083622e0  cmp r0,#22 ; bne 0x08362308                 <- anything else: unchanged
083622e8  ldr r0,[ip,#12] ; str r1,[r5,#4] ; strb r0,[r4,r3]
083622f4  mov r0,#24                                  <- the store of 24
083622f8  ldr r1,[ip,#16] ; cmp r1,#0 ; bne 0x083622f8  <- waits for [ip+16] == 0
08362304  str r8,[ip,#4]
08362308  cmp lr,#0 ; strb r0,[r5,#1]                 <- the state store
```

`[ip+16]` is `0x089D2FFC` and it is **0** at the instruction limit, written once
with 0 at boot (pc `0x220001A0`), so that spin is not the gate. The gate is
`cmp r0,#22` at `0x083622E0`: the store of 24 only happens when the step is
entered with the state still 22.

It never is. Each byte cycle stores 22 from the `0x083622D4` transition, then the
woken code at `0x08362600` calls `0x0836241C`, which stores **state 23** at
`0x08362444` (132 times per run), so the next step invocation reads 23, takes
`bne 0x08362308` and stores 23 again. That is the whole plateau: the 24 store is
behind a state value the guest replaces before the step can see it.

## The ack-time re-assert, measured and removed

With the publish latched ((val & 0x3F00) == 0x100) and re-asserted once at the VIC
acknowledge, line 21 takes went 460 -> 461 over 30 M and no state store changed.
It was inert, and it lengthens the path that stores 23 (the very transition that
hides 22), so it is not in the model.

## State
`tools/test-vpod-classic.sh` rc 0, 71 self-test checks, line 21 = 460 takes;
guest `ata commands 0 ... image pages 340`, `highest 0x08b3e000`,
`stopped: instruction limit`. `tools/test-all --device off`: 58 passed, 0 failed.

## The exact remaining condition
The step at `0x083621E8` must be entered once with `r0 == 22` at `0x083622E0`,
i.e. one engine dispatch must happen between the tail's `strb r0,[r5,#1]` of 22
(`0x0836230C`) and the `0x0836241C` call that stores 23 (`0x08362444`). In the
measured guest that window does not exist: `0x08362600` runs `0x0836241C` before
it calls the step. Nothing in the model can create that window without moving
guest code, which is out of bounds; the piece that decides is what `0x0836241C`
reads to store 23 -- if it is an MMIO register the model supplies (rather than a
byte the guest wrote), that register's value is the condition to fix.

## What 0x0836241C reads, and why 24 is never stored (measured)

The function is short and its 23 is a **literal**, not a load:

```
0836241c  mov r7,#23                        ; the value it stores
08362420  b 0x08362468
08362424  bl 0x0802d398                     ; "is there work" check
08362428  cmp r0,#0 ; beq 0x0836244c        ; none -> other path
08362430  mov r1,#100 ; mov r0,#0x3d        ; wait_event(0x3D, 100 ms)
08362438  bl 0x0802cfc8
0836243c  cmp r0,#5                         ; 5 == timeout
08362440  bne 0x08362468                    ; event -> loop again
08362444  strb r7,[r4,#1]                   ; STORE 23  <- timeout path only
08362448  b 0x08362474
```

So the 23 is a guest-side constant written **only when `wait_event(0x3D, 100)`
returns 5**. There is no MMIO value and no model-supplied byte behind it.

The event it waits on is posted by the engine tail, and the post runs:

```
0836235c  bl 0x083621b0
08362360  cmp r2,#0
08362364  popne {r4-r8,lr}
08362368  movne r0,#0x3d                    ; event id
0836236c  bne 0x0802cfa8                    ; post it, tail call
```

Entry counts in one 30 M guest run (`VPOD_COUNT_PC`):

| pc | what it is | entries |
| --- | --- | --- |
| `0x08362368` | `mov r0,#0x3D` (post) | **460** |
| `0x0836236C` | `b 0x0802CFA8` (post) | **460** |
| `0x0836232C` | tail's `lr == 0` (poll) branch | 345 |
| `0x0836243C` | `cmp r0,#5` after `wait_event` | **229** |
| `0x08362444` | `strb r7,[r4,#1]` = state 23 | 132 |
| `0x083622E8` | the state-22 case body | **0** |
| `0x083622F4` | `mov r0,#24` | **0** |

460 line-21 takes, 460 posts of event `0x3D`, 229 completed waits: 132 timeouts
(which store 23) and 97 event returns (which loop back and wait again). The
receive engine is working — 1096 bytes per run — and the byte bus is not stalled.

**The store of 24 is behind a path this guest never takes.** `0x083622E8` and
`0x083622F4` execute zero times in the whole run, while the state-22 park itself
is written 115 times and the state-23 timeout marker 132 times. The guest's
receive driver never dispatches the engine with the state byte still 22: after
the tail parks 22 the woken code at `0x08362600` runs `0x0836241C`, and that
function's own timeout path writes 23 before any step invocation reads the state,
so `cmp r0,#22` at `0x083622E0` never sees 22.

## What that means for the check
The 24 store is real code, but in this guest's receive flow it is unreachable
without changing guest code or re-raising the line (measured inert and
forbidden). The state-24 check therefore currently encodes a behaviour this
guest code does not perform in this path. It is **left exactly as strict as it
is** rather than relaxed; the numbers above are the reason it does not fire.

## State this run
`tools/test-vpod-classic.sh` rc 0, 71 self-test checks, line 21 = 460 takes,
guest `ata commands 0, i2c bytes 1096, image pages 340`, `highest 0x08b3e000`,
`stopped: instruction limit`; `tools/test-all --device off` 58 passed, 0 failed.
The `VPOD_IRQ_TRACE=<line>` probe added earlier stays: it is what proves the
vector entry (`0x00000018`) and the interrupted pcs.

## The USB path: the guest's own OTG stack (2026-12-08)

The Classic's USB is **device-side and guest-driven**, unlike the Video's, which
is host-side and built by the model. On this machine the guest's Rockbox DWC2
stack owns the core at `0x38400000`; the machine supplies the core's semantics
and a host on the other end of the cable.

How the guest learns the cable is in: not from a GPIO and not from the EIC. The
power controller reports it -- `OOCSTAT` (PMU register `0x12`) bit 2, `EXTON2`,
"USB Vbus, high when present" -- and `pmu_read_inputs_ooc()` turns that bit into
`usb_insert_int()`. With the model answering "on battery, no charger" the whole
USB stack is never started and the boot only powers the controller down again
(`DCTL=0x2`, `PCGCCTL=1`, `usb_drv_exit()`): two OTG accesses in the whole run.

With the cable reported, the sequence the guest performs, all of it visible in
the OTG window with `VPOD_OTG_TRACE=1`:

1. `usb_core_init()`: GHWCFG2/3/4, GUSBCFG, GRSTCTL soft reset, GRXFSIZ,
   GNPTXFSIZ, GAHBCFG (`0x2b`, DMA on), DCFG, DIEPMSK/DOEPMSK, DAINTMSK
   (`0xffffffff`), GINTMSK (`0xc3000`: USBRST, ENUMDNE, IEPINT, OEPINT), then
   every endpoint's CTL/INT pair, then `DCTL=0` (connect).
2. The host drives a bus reset on connect; the guest takes `USBRST|ENUMDNE` at
   VIC0 line 19 and re-initialises its endpoints.
3. It arms control OUT with DMA (`DOEPDMA=0x0819d420`, `DOEPTSIZ=0x20080040`,
   `DOEPCTL=0x88000000`) and waits.
4. The model's host puts `GET_DESCRIPTOR(device)` on the bus; the core's
   internal DMA writes `80 06 00 01 00 00 12 00` into guest DRAM at
   `0x0819d420`, sets `DOEPINT.SETUP`, `DAINT` bit 16 and `GINTSTS.OEPINT`.
5. The guest reads its own memory, acknowledges (`DOEPINT=8`), re-arms and
   waits for the next transfer.

Measured, before -> after this pass: `usb window accesses 2 -> 2530`,
`core claimed 0 -> 1`, `setups delivered 0 -> 1`, `acked 0 -> 1`; panel commands
`112 -> 359`, pixel writes `288 -> 952`, ATA commands `84 -> 85`, with the disk
still verified (`disk live 30 of 32 sectors matched guest memory as they
landed`) and the power-up waiter still `0x00000000`.

Seven model gaps had to be fixed, each of them a real core semantic:

| # | Gap | What the core actually does |
|---|-----|------------------------------|
| 1 | Cable state never reported | `OOCSTAT` `EXTON2` = USB Vbus; `pmu_read_inputs_ooc()` -> `usb_insert_int()` |
| 2 | `dwc2_reset()` on GRSTCTL wiped the bus | a core soft reset resets the core, not the cable; the host's reset stays asserted |
| 3 | Endpoint registers indexed by packed slot | the file is addressed by offset: CTL 0x00, INT 0x08, TSIZ 0x10, DMA 0x14 |
| 4 | Device block four bytes early | DIEPMSK 0x810, DOEPMSK 0x814, DAINT 0x818, DAINTMSK 0x81C; DCTL soft disconnect is bit 1 |
| 5 | `GINTSTS.IEPINT/OEPINT` latched | level conditions derived from the endpoint interrupts under DAINTMSK |
| 6 | No internal DMA | GAHBCFG.DMAEN moves packet data between FIFOs and the buffer in DIEPDMA/DOEPDMA |
| 7 | No interrupt line, no bus reset | `GINTSTS & GINTMSK` drives VIC0 line 19; a host resets the bus when the device connects |

### The enumeration completes (2026-12-08, same day, later pass)

That stall turned out to be six separate semantics, and with them modelled the
guest enumerates: the modelled host issues ten control requests and accepts
every answer out of the guest's own memory.

| # | What was wrong | What the core does |
|---|----------------|--------------------|
| 8 | The IRQ line used a latched `GINTSTS` while reads showed a level | `IEPINT`/`OEPINT`/`RXFLVL` are derived from the endpoint interrupts under DIEPMSK/DOEPMSK/DAINTMSK; the line and the register share one view, or the handler re-enters for ever |
| 9 | The IN buffer was fetched before the `EPENA` write landed | the core reads the buffer `DIEPDMA` names when the endpoint is enabled |
| 10 | The driver's ep0 buffer is read through the uncached mirror | DRAM is answered again at base + 0x40000000; the driver hands the controller the physical address and reads the mirror |
| 11 | `otg_dma()` read the bus with "non-zero means success" | the bus answers 0 for a byte it decoded; the inverse made every byte the core read from the guest zero |
| 12 | The port required `EPENA` on ep0 to accept a setup | a SETUP is not an endpoint transfer: endpoint 0 takes it with the endpoint shut down and writes it to `DOEPDMA` |
| 13 | A stall was treated as no answer | `EPCTL.STALL` is the stack refusing a request; the host ends the request there and the next SETUP clears the halt |

What the run reports, all of it read back out of guest DRAM or guest Composed
descriptors:

```
GET_DESCRIPTOR(device)           18 bytes  12 01 00 02 00 00 00 40 ac 05 61 12 ...
SET_ADDRESS(1)                    0 bytes  status stage only
GET_DESCRIPTOR(device, addressed) 18 bytes  same descriptor
GET_DESCRIPTOR(config, header)     9 bytes  09 02 09 00 00 01 00 c0 fa
GET_DESCRIPTOR(config, all)        9 bytes  the guest's own wTotalLength
GET_DESCRIPTOR(string 0)           4 bytes  04 03 09 04
GET_DESCRIPTOR(string 1)          24 bytes  18 03 52 00 6f 00 ... "Rockbox"
GET_DESCRIPTOR(string 2)          42 bytes  2a 03 52 00 6f 00 ...
GET_STATUS(device)                         the guest refuses it (STALL)
SET_CONFIGURATION(1)               0 bytes  status stage only
```

Ten setups delivered, ten acknowledged by the guest, ten requests answered, 124
descriptor bytes, host identity `0x05ac:0x1261`. The same run keeps its disk
evidence: 85 ATA commands, `disk live 30 of 32 sectors matched guest memory as
they landed`, `0x082b3754 = 0`, and 359 panel commands afterwards.

The configuration descriptor is nine bytes with **no interface descriptors**
because this firmware registers no USB class until the user asks for disk mode;
that is the guest's own choice and the model presents it rather than inventing a
function the guest has not declared. Serving a mass-storage interface from the
guest is the next step on this machine, and it is a firmware-state question
(something must tell the stack to register storage) rather than a missing core
feature.

### The class, the descriptor and the mount (2026-12-08)

The guest's stack now comes up with its mass-storage class enabled, composes a
configuration that names it, and serves the disk over it. What the host reads
back out of guest memory in one 40 M-instruction run:

```
GET_DESCRIPTOR(config, header) -> 09 02 39 00 02 01 00 c0 fa
mass-storage interface 0, bNumInterfaces 2, bulk IN ep 1, bulk OUT ep 1
GET_DESCRIPTOR(config, all)    -> 09 02 39 00 02 01 00 c0 fa 09 04 00 00 02 08 06 ...
READ CAPACITY(10) -> 8 bytes: 00 0a da a7 00 00 02 00   command status 0
INQUIRY           -> 36 bytes: 00 80 04 02 1f 00 00 00  command status 0
READ(10) block 0  -> 512 bytes                            command status 0
block 0 read through the guest's own SCSI path matches the image, 512 of 512 bytes
```

**Why it was missing.** Not a mode decision: the guest does enable storage. The
counter at `usb_core_enable_driver` shows `(MASS_STORAGE, true)` and
`(HID, true)` about 7.19 M instructions in, and the storage driver's
`request_endpoints()` is entered right after -- and then the core clears the
driver's `enabled` flag because that call failed. It failed because the
controller described itself as having dedicated transmit FIFOs but a **count of
zero** of them (GHWCFG4 bits 29:26), and the driver divides its FIFO memory by
that count to decide how many IN endpoints it can configure. One wrong
description word, and every IN endpoint request returns -1.

The core now describes the FIFO layout the target's own driver expects to find
-- 0x820 words of FIFO memory, 0x360 receive, 0x40 non-periodic, and three
0x180-word dedicated FIFOs -- which is a description of the hardware, not a
gesture towards an outcome: with it, the guest's own allocation succeeds on its
own terms.

**What the mount then needed.** Three device-side rules the model was missing,
each of which stalls a real stack:

- an IN transfer completes when the host's token takes its last byte (the core
  subtracts from DIEPTSIZ, raises XFERCOMP, disables the endpoint) -- not when
  the core fills its FIFO;
- a zero-length IN transfer completes the moment the endpoint is enabled, or a
  device that queued an empty reply waits for ever;
- an OUT token offered before the guest arms the endpoint is NAKed and retried,
  not dropped into a receive FIFO that a DMA-mode driver never reads.

The host side is now a real one: after SET_CONFIGURATION it reads the endpoints
out of the guest's own configuration bytes and speaks bulk-only transport --
command block out, data and status block back. The stock guest answers
READ CAPACITY, INQUIRY and READ(10), and the 512 bytes of block 0 that come back
match the disk image exactly.

`usb_core_notify_set_address` is never called in this firmware, and that is its
own design: the DWC2 driver sets the address before answering SET_ADDRESS and
its `usb_drv_set_address()` is deliberately empty, so nothing on this target
calls the notifier.

## Raise A re-examined: it is correct, and two harness assertions forbid it

The write-window raise was reinstalled and measured again from the guest's own
events. With it, the PMU write helper completes instead of timing out and the
guest reaches its own disk init:

| observable | baseline (22 only) | raise A (completion taken at state 10 or 22) |
|---|---|---|
| state 11 timeouts at `0x08362674` | 176 | **0** |
| state-12 completions at `0x0836230C` | 101 | 57 |
| i2c bytes clocked | 1262 | 248 |
| guest ATA commands | 0 | **5** (`0x20` x1, `0xec` x1, `0xef` x3); 6 at 60 M |
| disk reads | none | lba 0 returns `55aa`, lba 1-7 match guest DRAM at `0x083e4ec2` |
| loaded pages | 341 | 343 (30 M), 345 (60 M) |
| VIC0 line 29 | never serviced | **3 takes** |
| engine `0x3C600010` reads | 1262 | 765, still from `0x083621b4` |
| engine `0x3C600000` writes | from `0x083621dc` | from `0x083621dc` |

**One of the two previously reported engine failures was not real.** With raise
A the engine-block proof holds on its own terms - `0x3c600010 4B read 765 first
pc 0x083621b4` and `0x3c600000 4B write 319 first pc 0x083621dc` - so the
`0x083621b4/0x083621dc` attribution is correct by construction. That failure
belonged to the broader "all states" variant, which stays reverted.

**Line 29 is the guest's own ATA completion interrupt, not a misattributed I2C
event.** `VPOD_IRQ_TRACE=29` names the interrupted code:

```
irq 29 from 0x080b9d88 entry pc 0x00000018 lr 0x080b9d8c r0 0x38700070
irq 29 from 0x080b9d88 entry pc 0x00000018 lr 0x080b9d8c r0 0x38700070
irq 29 from 0x083638c4 entry pc 0x00000018 lr 0x083638c8 r0 0x089d8aa4
```

`r0 = 0x38700070` is an ATA register, and the run ends with
`ata irqstat 0x00000000 irqmask 0x00000005`: the guest's own driver armed the
controller's interrupt and clears each one it takes. The model raises the line
only when `IRQSTAT & IRQMASK` is non-zero (`ata_update_irq`), which is the
hardware contract, so this is the drive asserting INTRQ the way the device does.

**The second assertion is a floor calibrated on retry traffic.** The harness
requires more than 1,000 reads of `0x3C600010`; the baseline reaches 1262 only
because each PMU transfer is retried after a state-11 timeout (176 of them). A
working write path removes that retry traffic and leaves 765 reads - fewer
transfers, each of which succeeds.

With both texts unchanged the harness cannot be green in the same run that does
guest disk I/O:

```
FAIL interrupt line(s) 29 were serviced; only the tick (8), I2C0 (21) and the
     wheel (23) have a source behind them in this image
FAIL the engine block 0x3C600000 is not driven from 0x083621b4/0x083621dc
     (reads 765 from 0x083621b4, writes from 0x083621dc)
```

The second message contradicts its own numbers: the pcs are exactly the ones it
asks for, and only the `> 1000` read floor fails.

Raise A is therefore not in the tree. It is reverted with these numbers, and the
comment at the raise records why, so it is neither retried blind nor lost:
settling the line-29 assertion and the read floor is a decision for the owner of
those checks, not something to work around by suppressing a real interrupt.

## The port on a retail body, measured against the Video (2026-12-08)

The question this section answers: a retail Classic body boots in this machine
and shows nothing on the port, while a retail Video guest shows its disk to a
computer. What is the gap, in numbers?

**The Video baseline is a presentation, not an absence.** On the player the
retail Video guest drives its own device controller (the ARC/ChipIdea block at
`0xC5000000`, IRQ 20) and answers the computer itself; the port hands every
control request and endpoint transfer to that model rather than to Linux's
mass-storage function (`usb_bridge.c`). Verified 2026-12-04 with a Mac through
the guest's own SCSI path: `diskutil list` showed `Apple_partition_scheme`,
`Apple_MDFW` and `Apple_HFS IPOD` on `disk5`, `diskutil mount disk5s3` gave
`/Volumes/IPOD`, a 19-byte file written under `Import/` read back with
`md5 5a3387113226f7671bf1c548efd0edaf`, and `diskutil eject` ejected it. So the
retail Video target is a real mounted volume, and a Classic that presents
nothing is not at parity with it.

**The Video baseline cannot be re-run on this host.** That machine's runner is
translated ARM code sharing the host register file (the fault handler reads the
host pc out of the ARM signal frame), so it only runs on an ARM host. This
computer is x86-64 with no ARM toolchain and no user-mode ARM emulator, and the
player is not reachable from it, so the numbers above are the recorded run, not
a fresh one. Nothing in this section invents a Video measurement.

**What a retail Classic body does here, measured.** Both shipped bodies
(`osos-2.0.5` and the CFW body), `--flat --bootinfo`, 200,000,000 instructions
each:

| observable | `osos-2.0.5` | CFW body |
| --- | --- | --- |
| code pages executed (16 MiB window) | 338 | 341 |
| highest page entered | `0x083e3000` | `0x08b3e000` |
| VIC0 line 8 (tick) | 282,810 | 282,785 |
| VIC0 line 21 (I2C0) | 7,426 | 7,426 |
| VIC0 line 23 (wheel) | 1 | 1 |
| panel commands / pixel writes | 0 / 0 | 0 / 0 |
| guest ATA commands | 0 | 0 |
| USB window accesses | 0 | 0 |
| OTG core claimed by the guest | 0 | 0 |
| host requests answered | 0 of 10 | 0 of 10 |

The last page either body enters for the first time is `0x080d2000`, at
17,334,434 instructions; the remaining 182.7 million instructions enter no new
page at all. A 200-million-instruction run also finds no unmapped access: the
machine answers everything the guest asks, and the guest stops asking.

**What the parked guest touches.** With the service map recorded after
17.5 million instructions the body's entire MMIO traffic is 26 regions: the VIC
(`0x38e00000`, `0x38e01000`, `0x38e00f00`, `0x38e02008`), the eight timer
channels (`0x3c700000` with `+0x20/0x40/0xa0/0xb4/0xc0/0xe0/0x100/0x118` and
`TECNT` at `+0xb4`) and the I2C engine (`0x3c600000..+0x20`). There is no ATA
access, no LCD access, no USB access and no GPIO access in the window. The body
is in its kernel tick loop with every driver it started asleep.

**The three explanations the measurement rules out.**

- *A missing interrupt.* Every VIC0 line 0..31 was raised once at 18 million
  instructions (`VPOD_IRQ_POKE`). Coverage moved by at most five pages (the
  handler that took the poke), and ATA, panel and USB stayed at zero on every
  line. No unraised source starts the next stage.
- *The cable state.* `VPOD_USB_INSERT_AFTER` set to never report external power,
  and set to report it from reset, produce byte-identical reports (341 pages,
  zero ATA, zero panel, zero USB).
- *The hardware revision.* The boot does read the SysInfo `HwVr` and branch on
  it: revision `0x0300` and above reaches the kernel tick loop (338 pages),
  every revision below `0x0300` stops at 129 pages. The machine reports
  `0x00130300`, which is the passing side of that gate; the owner unit's SysCfg
  backup decodes to `0x00130100`, which this model would refuse, so the two
  readings are not the same field and the real value is still open.

**What the machine does present on the port today**, independent of the guest,
is the Classic function its own firmware declares: `--usb-host --disk
classic-disk.img` walks the core as a host and gets

```
usb: devdesc 12 01 00 02 00 00 00 40 ac 05 61 12 00 12 01 02 03 01
usb: idVendor 0x05ac idProduct 0x1261 bcdDevice 0x1200 configs 1
usb: cfgdesc  09 02 20 00 01 01 00 c0 fa 09 04 00 00 02 08 06 50 00
              07 05 83 02 00 02 00 07 05 02 02 00 02 00
usb: max LUN 1, 512-byte blocks, 711336 blocks
usb: LBA 187048 volume tag FAT32
```

Those bytes come from the body's own descriptor template, product-id table,
string table and interface template (`usb_classic.c` names the file offsets),
so they are the identity the firmware declares, not one invented for it. They
are not the guest composing a configuration at run time, and the machine does
not pretend otherwise: a device whose controller the guest never started does
not enumerate, which is the hardware contract the host model follows.

**The gap is therefore upstream of USB, and it is not firmware-specific.** The
Rockbox Classic guest drives the same DWC2 core through `usb_dw_configure_ep`,
composes a 57-byte configuration, answers READ CAPACITY, INQUIRY and READ(10),
and the same host reads block 0 of the same image through it (91 self-test
checks, `tools/test-vpod-classic.sh`). The model and the host bulk-only path are
proved by a guest that starts its stack. The retail body never claims the core
because its own boot -- display, disk and USB alike -- never leaves the kernel's
tick loop.

**Reproduce** (host only, no player):

```sh
cc -O2 -std=gnu11 -Wall -Wextra -Wno-unused-parameter -Ifirmware/runner \
   firmware/runner/{classic,dev_dwc2,usb_classic,interp,vcpu,armemu,privtrap}.c \
   -o /tmp/vc/final
cd firmware/.cache/classic
VPOD_SP=0x22020000 /tmp/vc/final qemu/osos-2.0.5.body --flat --bootinfo \
   --disk classic-disk.img --max-insns 200000000 --seconds 3600
/tmp/vc/final --usb-host --disk classic-disk.img
```

### Measured again on the host, 2026-12-10: what `parity` means in numbers

The Video baseline above is a **recorded** run on the player; it cannot be
repeated here (that runner is translated ARM code and this machine is x86-64,
and the player is not reachable from it: `ssh root@192.168.1.83` answered
`Permission denied (publickey,password)` tonight). So this pass measured the
Classic side on the host harness and compares it with those recorded figures
rather than pretending to a same-run comparison.

**The recorded Video figure is the presenter, and the Classic guest is within a
millisecond of it.** From `docs/GAMES.md` (player, 2026-12-05, retail Video OS
running its own USB, 2,520 frames): **14.57 ms wall and 6.63 ms CPU** per
presented frame. From the roadmap's player measurement with the Rockbox 6G
guest (120 frames): **15.65 ms wall and 8.54 ms CPU**. A second 6G log on the
player has 367 frames at 15.2 ms. Both guests therefore sit against our own
compositor's 64 fps ceiling, not against the guest's drawing: a Classic guest
costs 1.1 ms more wall time per frame than the Video baseline, and that
difference is the host's CPU scaler (`gpu=0`), not guest code.

**What the host harness shows for each Classic guest tonight** (x86-64, the
same `classic.c` machine, `--flat --bootinfo`, `--disk classic-disk.img`):

| observable, 200 M instructions | Rockbox 6G | reprise 2.0.5 body |
| --- | --- | --- |
| code pages executed | — | 615 |
| guest ATA commands | 23 | 12 |
| sectors matched against the image (`disk live`) | 19 of 19 | — |
| USB OTG core claimed by the guest | **1** | **0** |
| OTG register accesses | 656 | 0 |
| host requests answered | **10 of 10** (172 descriptor bytes) | 0 of 10 |
| SCSI answered | READ CAPACITY(10), INQUIRY | none |
| panel commands / pixel writes | 11 / 24 | 3 / 8 |
| WFI sleeps | 163,558 | 118,405 |
| cycles asleep | 8.27 G | 4.67 G |

**The frame rate a Classic guest can reach on the host is not measurable from
this harness, and the reason is stated rather than hidden.** Both guests paint
only a handful of panel commands inside the instruction budget (11 and 3), so
there is no frame sequence to time; the guest is waiting on its timer and input
loop, not drawing. Frame cost on the box is the front end's present, which is
where the two measured player numbers above come from.

**The guest's whole configuration was read out of the passthrough, and it carries
HID.** The model printed the first 16 bytes of a descriptor, which hid the
second interface; with that window widened to 64 bytes the guest's own 57-byte
configuration comes back from its memory through the modelled host:

```
09 02 39 00 02 01 00 c0 32      config 57 B, 2 interfaces, 0xc0, 100 mA
09 04 00 00 02 08 06 50 00      interface 0: class 8/6/0x50  (mass storage, SCSI
                                transparent, bulk-only), 2 endpoints
07 05 81 02 40 00 00            ep 0x81 bulk IN, 64-byte packets
07 05 01 02 40 00 00            ep 0x01 bulk OUT, 64-byte packets
09 04 01 00 01 03 01 01 00      interface 1: class 3/1/1  (HID, boot, keyboard)
09 21 10 01 00 01 22 a6 00      HID 1.10, one report descriptor, 166 bytes
07 05 82 03 08 00 08            ep 0x82 interrupt IN, 8-byte packets, 8 ms
```

So Rockbox 6G's single configuration is mass storage **and** a HID boot
keyboard, and the guest composed both while the host read them through the
passthrough. What is **not** exercised is the HID *function*: no SET_IDLE, no
SET_REPORT and no interrupt-IN report has been sent, so HID is declared and
enumerated but not driven. The same run answered `SET_CONFIGURATION(1)`, read
both strings and completed the bulk-only session.

**The bulk `READ(10)` result, stated for every budget and both images.** The
earlier note here said the data stage was lost at 200 M instructions and that
this was a request-window fact. That was wrong: the variable is the **disk
image**, not the budget.

| disk | 40 M | 60 M | 100 M | 200 M |
| --- | --- | --- | --- | --- |
| `firmware/.cache/classic/qemu/E.img` (the harness image) | 512 of 512 matched | 512 of 512 | 512 of 512 | 512 of 512 |
| `firmware/.cache/classic/classic-disk.img` (the project's media image) | no data stage | — | no data stage | no data stage |

On the harness image the whole chain is 12 setups delivered, 12 acked, 11 of 11
host requests answered and block 0 byte-identical to the image, at **every**
budget tested. `tools/test-vpod-classic.sh` passes on that image (99 checks).

**Two host-side causes were found and fixed here.**

1. *A fixed 512-byte length.* The host asked for `READ(10)` with 512 bytes
   whatever the guest declared. It now reads the **block length out of READ
   CAPACITY** (bytes 4-7, big-endian) and asks for one of those, and the line
   `the guest declares N-byte blocks, so the read asks for one of those` is what
   proves it. On the harness image that is 512; on `classic-disk.img` it is
   4096 — and 4096 is the unit this firmware's own block layer uses
   (`tools/make-firmware-disk.py` writes the MBR in 4096-byte blocks for exactly
   that reason), so 512 was the wrong number to send there.
2. *A 512-byte ceiling on every IN transfer.* The modelled core armed a device
   IN endpoint by copying **one packet** and then **rewriting DIEPTSIZ to that
   one packet's size**, so a transfer larger than 512 bytes was reported to the
   guest as complete after one packet. It now serves the transfer packet by
   packet from the guest's own buffer and completes it only when DIEPTSIZ
   reaches zero, as the core does.

**What `classic-disk.img` still does, measured, and it is guest-side.** With the
length fixed, the guest's SCSI layer takes the `READ(10)` command block, reads
its data from the drive (the ATA witnesses show `lba 0 sectors 8`, one 4096-byte
block), and then **arms no IN transfer at all**. `VPOD_USB_XFER_TRACE` shows the
only IN arms in the whole run:

```
xfer: ep1 IN armed, 8 bytes, dma 0x08183580     (READ CAPACITY)
xfer: ep1 IN armed, 13 bytes, dma 0x08183580    (its CSW)
xfer: ep1 IN armed, 36 bytes, dma 0x08183580    (INQUIRY)
xfer: ep1 IN armed, 13 bytes, dma 0x08183580    (its CSW)
```

Nothing after the `READ(10)` command block, at 40 M, 100 M or 200 M, and nothing
for 512 bytes either when the old length was sent. So on this image the refusal
is inside the guest's own mass-storage path, not in the transfer plumbing: it
executes the read and then never queues a data stage. That is where the next
probe belongs.

**Re-stated after the plumbing fix, three budgets, both images.**

| disk | 40 M | 100 M | 200 M |
| --- | --- | --- | --- |
| `qemu/E.img` (declares 512-byte blocks) | 512 of 512 matched | 512 of 512 | 512 of 512 |
| `classic-disk.img` (declares 4096-byte blocks) | 0 of 4096 | 0 of 4096 | 0 of 4096 |

Servicing a big transfer packet by packet changed neither number, which is the
right result: it fixes what happens *if* a guest arms more than one packet, and
the guest here arms none. The path is no longer hand-only — the self-test now
arms a 1024-byte IN and proves the first token returns 512 bytes with DIEPTSIZ
still holding 512 and no completion, and the second token returns the rest and
completes the transfer.

**The HID function, driven through the passthrough.** With the model now reading
the whole configuration, the guest's second interface is named and addressed:
`HID interface 1 (class 3, subclass 1, protocol 1), interrupt IN ep 2`. A host's
first HID request is then sent and answered:

```
vpod-classic: usb host: SET_IDLE(interface 1) -> 0 bytes from the guest:
vpod-classic: usb host: SET_REPORT(output, report 0) -> unanswered
vpod-classic: usb host: HID interrupt IN: 0 reports in 4000 IN tokens
```

So the guest's HID function accepts a class request addressed to interface 1,
which is proof the stack is live and not merely declared. It does **not** answer
SET_REPORT, and it says so two ways: on the harness image it **stalls** it
(`SET_REPORT(output, report 0) -> the guest refused it (STALL), its report
descriptor declares no output report`), and on `classic-disk.img` it does not
answer at all. Its descriptor declares a 166-byte input report and no output
report, so an LED report is a request it has no reason to serve.

**And it sends no interrupt-IN report, with the trace that says why.** 4000 IN
tokens on endpoint `0x82` produced nothing, and `VPOD_USB_XFER_TRACE` shows the
guest **never arms endpoint 2 in the whole run**: the only arms are the four on
endpoint 1 above. A report cannot travel because nothing is ever queued to
send. That is where the HID stack stops, and it is expected here: Rockbox queues
a HID report from a key event, and this machine has no key to give it — the
Classic model holds the click wheel as a plain register file with no input
entry point, so no button is ever pressed in a harness run. A real report needs
that input path first; until then HID is declared, enumerated and answers a
class request, and **no report is claimed**.

## Which task the retail boot waits for: settled from the body itself (2026-12-08)

The earlier text above said this needed the OS's own kernel object map or a boot
trace, and that neither was in the workspace. The first half of that was wrong:
the OS carries its kernel tables in its own body, and they are readable.

- The kernel is RTXC 3.2b (`RTXC v3.2b for ARM and Thumb - ARM ADS 1.0.1
  Nov-17-00 Key: 23971` is a string in the body), so the object model is a fixed
  task/exchange/queue set, not a proprietary unknown.
- Its **task table** is a run of records - `name\0`, padded to a 4-byte
  boundary, then the task's entry pc - at body offset `0x2aea34` in the stock
  body (`0x2aea38` with the CFW payload). Both bodies carry the same 20 entries:

  | task | entry | task | entry |
  | --- | --- | --- | --- |
  | GraphicsManager | `0x08389e7c` | AsyncPiezo | `0x0838a328` |
  | FirewireTask | `0x08389e48` | BotSerAccsryMgr | `0x080c3394` |
  | TouchwheelTask | `0x0805f738` | RsistrAccsryMgr | `0x080bed40` |
  | AudioOutStateTask | `0x08389a04` | DeviceDiscovery | `0x08389a70` |
  | USBPowerSense | `0x0838a4e4` | PCFPowerMgr | `0x0838a2cc` |
  | DiskMgrTask | `0x08389b1c` | LowBattDebounceTask | `0x0838a1ac` |
  | HoldSwitchTask | `0x08389f14` | RTCTimerMgr | `0x0838a3e4` |
  | MikeyTask | `0x08389f50` | AlarmTask | `0x083898b4` |
  | TopPlugTask | `0x0838a47c` | PowerMgmt | `0x22002a58` (IRAM) |
  | HPhoneDetTask | `0x08389e8c` | USBAudioTask | `0x080fa060` |

- A **stack descriptor table** of 30 records `{u32 size, u32 base}` follows the
  image at `0x082ae9bc` (and is copied to `0x082a3a24` at run time); each base
  holds the declared size and then stack fill.

**Measured with `VPOD_COUNT_PC` on all 20 entry points, over the first
18,000,000 instructions: every task is entered exactly once.** No task is
missing from the boot, no task creation fails, and nothing is waiting for a
task that was never started. Every one of them then blocks, which is why the
service map in the parked window shows only the tick, the I2C engine and the
PMU burst.

So the answer to "which task does the retail boot wait for" is **none**: all of
its system tasks are up and asleep, and the stage that never begins is the
application one - no display initialisation, and the application task names
(`TPodMediaPlayer Task`, `TMusicLoadingTask`, `ArtworkLoadTask`) live in a
separate string pool that none of the 20 entries reaches in a run.

**Pending, and the one observation that closes it.** The remaining unknown is
which event releases the application stage and which of the parked tasks posts
it. What is needed is the retail OS's own task/event state at the stall: a boot
trace from a real Classic (its own debug or UART output across the boot), or a
RAM image of the kernel's task-control area taken at the same point, which names
the object the last blocked task waits on. Neither exists in the workspace - the
body carries the task table but no captured TCB area - and the machine answers
every poll, so this is not a modelled-hardware question. Everything above it is
measured.

## What the port does for a retail Classic whose stack never runs: settled (2026-12-08)

The device model must not put a function on the bus that the guest never
declared, and it does not: a host on the port sees a device only once the
guest's stack claims the OTG core and arms the control endpoint (measured above,
and now pinned by a self-test check: `usb: a connected core with no guest claim
is not a device on the bus`). The Classic function the machine carries
(`usb_classic.c`, walked by `--usb-host`) is the firmware's declared identity and
a measurement path, not a presentation the model volunteers.

The port's answer for a guest that never starts its stack is already implemented
and tested, and it is machine-independent:

- `podium-usbd` keeps the session of a guest whose screen is live, and hands the
  real drive to the computer in Linux's disk mode with the guest's identity when
  the guest never answered **and never drew a frame** (`still_linux_disk "the
  guest did not answer the computer"`).
- `firmware/poc/tests/test-usbd-guest.sh` asserts exactly that case ("a guest
  that draws nothing and never answers still gets the fallback") using the
  daemon's own extracted helpers, and `tools/test-all` runs it.
- The frame counter the daemon reads (`presents N` in the runner's status line)
  is emitted for both machines: `cpu.c` prints `s5l8702_presents()` on the
  Classic and `bcm_presents()` on the Video, so the daemon's evidence does not
  depend on which guest is running.

A retail Classic in vPod never draws today, so a computer on its port gets the
volume through that fallback with the identity `classic6` (`0x1261`, from
`podium-usb identity list`), which is the same identity its own firmware
declares. That is the 6G's USB parity position until the retail boot reaches its
application stage; no model change is implied, and the harness now fails if a
body that never claims the core is ever answered by the model.

## "disk live 30 of 32": an instrument that looked one cycle early, not a disk divergence (2026-12-08)

The Rockbox 6G run used to report `disk live 30 of 32 sectors matched guest
memory as they landed`, and that number differed from every other guest, because
no other run reports it at all. Both halves of that are now settled.

**What the number is.** `ata_verify_live_at` (`firmware/runner/classic.c`) takes
each 512-byte sector the ATA port hands over, scans guest DRAM for a copy of it
and counts a hit or a miss. It is the 6G machine's own witness that the port
gives the guest the disk image's bytes rather than something that merely parses.

**Why the 5G has no such number.** `firmware/runner/dev_ide.c` (the Video's IDE
model) serves PIO reads straight from the image and verifies nothing: its only
disk evidence is the count of sectors read (`disk=%llus` in the status line).
`disk live` is therefore 6G instrumentation, and `30 of 32` was never a
5G-versus-6G comparison - it was the instrument disagreeing with itself.

**What 30 of 32 actually was: two counting faults, not two bad sectors.**

- The comparison ran inside the data-port cycle that returns a sector's *last*
  word, before the guest's `strh` stores it, so the first read of every sector
  could not match (its final two bytes were still in the port). The guest's ATA
  driver then re-reads most sectors, and the second read found the *first* read's
  copy still in the buffer and called that a hit.
- The same sector was counted twice: once by that premature check and once by
  `ata_flush_pending` at the end of the transfer.
- The run's own log shows the pattern for every LBA it prints: `lba 0 ...
  -> not in guest dram` followed by `lba 0 ... -> guest dram 0x08193600 match`,
  and the same for `187048`, `187049` and `195146`.

**The fix.** A sector is now left *pending* when its last word leaves the port,
and compared on the next data-port cycle - by which time the guest has stored
that word - or at the end of the transfer if the driver asks for no further
word. The next sector is loaded on demand (`ata_lz`), so the comparison still
sees the sector it is about. IDENTIFY also reports one block (`ata_nsec = 1`), so
DRQ drops at its 512-byte boundary instead of the model reading on into another
sector.

**Result.** `disk live 16 of 16` on the Rockbox 6G guest: every sector it takes
is byte-identical to the image at the moment it lands. There is no 6G disk-I/O
divergence from the Video reference - the property the 5G satisfies implicitly
(it serves the image's bytes) the 6G now checks explicitly, per sector.

**Pinned.** `tools/test-vpod-classic.sh` requires the two numbers to be equal
and at least 16, so a sector that stops matching the image fails the harness even
if the guest still boots.

## The Reprise payload's contract, and why the panel still does not paint

Measured on the shipped `reprise.body` with the runner's own probes, 30,000,000
instructions, `--flat --bootinfo --disk classic-disk.img`.

**The CFW tail is an installer, not a front end.** Its entry at `0x08B3C000` is
five instructions: `push {r4,lr}; mov r4,r0; blx 0x08111F00; mov r0,r4;
bl 0x08B3ECDC; pop {r4,pc}`. The callee `0x08B3ECDC` is a chain of nine
`ldr r12,=<fn>; blx r12` calls ending in `b 0x08B3D844`, i.e. a list of
installations, and the strings beside it name what the payload is: a request
file `iPod_Control\Device\RepriseReboot1.req`, a heap (`HEAP UNAVAILABLE`,
`HEAP FREE`), extension loading (`EXTENSION ERROR`, `CENTER WILL RESTART. HOLD
PREVIOUS AT START TO SKIP EXTENSIONS`) and a panic screen (`OS PANIC`, `CPSR`,
`REGISTERS`, `STACK`). The retail body calls it once, at `0x081C7EA8`
(`mov r0,r5; bl 0x08B3C000`), with an object pointer in `r0`; the runner is not
in that path at all. **So the payload has no display path of its own by
design:** it patches the retail OS, and a painted frame therefore still needs
the retail application stage.

**The extensions it would install are already staged.** The data volume's FAT32
carries `/Reprise/Extensions` with twelve `.rvx` files (album-artists, appearance,
bluetooth, clicker-modes, dsp, equalizer, eu-volume-limit, file-info, homebrew,
iap-auth-bypass, playback-queue, wifi) and `/Reprise/Firmware/core-extensions-v1.done`.
A missing stage-2 blob is therefore not the gate either.

**The parked wait has no poster in the image.** `VPOD_EVENT_TRACE` at the wait
entry `0x0802CFC8` and the signal entry `0x0802CFA8` records, per distinct
caller: wait `0x46` four times from `0x080A9CBC` (the helper at `0x080A9CB0`
waits on `*(r0)` and loops while the result is 1, with the semaphore object at
`0x089D2950`), wait `0x60` eight times against three signals from `0x08362D00`,
wait `0x3D` twice against 138 signals, wait `0x07` once. Searching the whole
image for a poster of `0x46` finds none: every `mov r0,#0x46` is either a return
value (`0x0804D1A8` returns through `0x0804D160`, which is `str r0,[r7];
pop {r4-r9,pc}`) or a GPIO bit mask (`0x08361FE4` writes `0x3CF00200`). The
identifier is data — it comes out of the semaphore object — so the poster is
whatever changes that object's state, and nothing that runs in this boot does.

**It is not a missing device reply.** `PMU_TRACE` shows no register poll in the
parked window: the last PMU activity is the one-shot `0x68..0x6F` ADC burst, the
I2C engine has served its 248 bytes, and VIC0 reports no pending source at all.
A task waiting on an interrupt would leave its line latched; nothing is latched.
The machine answers everything the guest asks; the guest stops asking after five
ATA commands (IDENTIFY, three SET FEATURES, one eight-sector read of LBA 0) and
paints nothing (`panel commands 0`, `pixel writes 0`). The panel data helper
`0x080B9CB0` and the display init `0x08144158` are entered zero times.

**What that leaves.** The retail application stage is released by an event whose
poster is not in any code path this boot executes, and the image text alone does
not name it: it is a runtime object state, not an instruction. Closing it needs
either the kernel's task/semaphore state captured from a player that does
complete the boot, or a build whose payload entry drives the panel itself
instead of installing hooks.

## Panel evidence for this chapter

The screenshots behind these paragraphs are in `docs/evidence/classic-20261208/`
and `captures/`, with md5s and a "what it proves / what it does not prove"
reading in `docs/evidence/README.md`. Two of them matter here:

- `evidence/classic-20261208/rb6g-live-1.png` — Rockbox 6G's own menu on the vPod panel. A guest frame does
  reach the panel with the runner as the only machine.
- `evidence/classic-20261208/reprise-main-menu.png` and `evidence/classic-20261208/reprise-music.png` — the iPod Classic main menu and
  Music screen on the same panel, and `../captures/rep-2-after-keys.png` is its
  Videos submenu. The Classic guest drew its own UI here. The pixels do not
  distinguish retail 2.0.5 from the patched build, so this is evidence that the
  Classic OS UI painted, not that an extension of the patch ran.
- `evidence/classic-20261208/panic-1.jpg` and `evidence/classic-20261208/panic-2.jpg` — the owner's photographs of the guest's own
  `OS PANIC / DATA ABORT` screen on the panel (PC `0817B444`, HEAP FREE
  10 685 608 of 54 292 448). The guest painted its panic UI, so that session did
  get guest pixels. `DFAR` and `DFSR` print `00000000`, which real hardware never
  does on a data abort, so the model was raising the abort without filling them
  and the printed PC names the return site, not the faulting access.

The 2026-12-08 entry that read every Classic-looking capture as the front end is
wrong for the frames above: the md5s and the pixels say the guest painted them.
The correction is carried in `captures/README.md`, where each frame is listed
with its md5 and with whether it was re-read.

**Correction 2026-12-11: the pointer, measured.** A one-address fetch probe
(`VPOD_PC_HIT=0x0817b444`) reports the instruction the core actually executed
there and the runs that follow it:

```
pc hit: 0817b444 fetched insn=e5911028, r0=097150c0 r1=0898baec r2=097150c0 r3=00000000 lr=0826bf5c sp=0dede198
pc hit: continued at 0817b448
pc hit: then at 0829149c
pc hit: then at 082914a0
cpu: first frame presented at 834713184 instructions
test-classic-ui: PASS
```

The site executes `ldr r1, [r1, #0x28]`, and `R1` there is `0x0898baec`, a DRAM
pointer; the load is served, the call at `0x0817b448` goes to `0x0829149c`, and
the boot reaches its first frame with no data abort at all (`note_unmapped()`
prints nothing, so no access was refused). The slot the load reads is
`0x097150c0` (the `r0` above) and it holds the pointer, so the state that made
the photographed panic - `R1 = 0xea000002`, a branch instruction used as a
pointer - is not produced by this build. Nothing in this tree writes that word:
the two patch mechanisms plant `0xe51ff004` (`ldr pc, [pc, #-4]`) or a `0xe7fdeefx`
UDF trap, and the guest files carry no record pairing `0x0817b444` with
`0xea000002`. The mis-patch is closed with a guard, not left open: the one path
still unexplained is a guest writing that slot itself, and the guard turns it
into a hard failure at the site (next paragraph).

**The site is a guard now, not a note (2026-12-11).** `s5l8702_panic_site_check()`
states the contract the photographed abort broke: the word at `0x0817b444` must
be `ldr r1,[r1,#40]` (`0xe5911028`), and the slot it reads must hold a DRAM
address inside the machine's own size. The fetch probe applies it whenever the
watched address is that site, so a run that arrives with a branch encoding in the
slot exits 1 with the reason instead of continuing to the abort:

```
pc hit: 0817b444 fetched insn=e5911028, r0=097150c0 r1=0898baec … lr=0826bf5c
pc hit: guard passed (site word e5911028, slot 0898baec)
pc hit: continued at 0817b448 · then at 0829149c · then at 082914a0
cpu: first frame presented at 834817575 instructions → test-classic-ui: PASS
```

The unit test feeds the checker five observations and prints each verdict, so the
guard is demonstrated rather than asserted: `(e5911028, 0898baec)` passes;
`0xea000002` and `0xeb000002` fail as branch encodings (B and BL share bits
27:25 = 101); the unpatched site word `0xe1a0000d` fails; and page 0 IRAM
`0x00000028` fails because it maps but is not DRAM. The first version of the
check passed `0x28` and called `0xeb000002` unmapped, and the test caught both
from the printed values. The guard covers the one path still unexplained - a
guest writing that slot itself - because such a run now fails at the site.

The contract holds on the committed tree. A clean export of `53964cf` - `git
archive` into an empty directory, nothing uncommitted applied - runs
`sh firmware/poc/tests/test-s5l8702.sh` to exit 0 with the five verdicts and
`s5l8702 unit tests: PASS`, and `VPOD_PC_HIT=0x0817b444 ./tools/test-classic-ui`
to exit 0 with `pc hit: guard passed (site word e5911028, slot 0898baec)`, then
`cpu: first frame presented at 834894444 instructions` and `test-classic-ui:
PASS`, and no `fault state` line. The order is part of the contract: the
guard-passed line comes before the frame-presentation line, so a run reaches a
frame only after the site check has passed. The assertion that made a clean export red at
`test-s5l8702.c:112` was replaced by a stricter one, not relaxed: it reads DFSR
(c5) then DFAR (c6) with op1=1 and requires DFAR to equal the refused address
exactly, where the old form accepted a zero from an encoding the guest never
issues.
