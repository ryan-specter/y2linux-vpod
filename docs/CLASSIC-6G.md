# iPod Classic 6G / 7G (S5L8702) Hardware Contract

Target specification for bringing up Classic 6G / 7G firmware (`0x05ac:0x1261`)
in the vPod runtime alongside the existing PP5022 (`5G`/`5.5G`) machine model.

> [!NOTE]
> The register base addresses and IRQ assignments below are the ones the vPod
> Classic machine implements (`firmware/runner/classic.c`), and both shipped
> images run on them (section 3). Codec part numbers and the accessory-chip
> registers still need confirmation against physical hardware.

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

`firmware/runner/classic.c` is the S5L8702 machine. It is part of vPod, not a
second emulator: the body is placed at DRAM base and executed by the same ARM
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

**The disk was unreachable, for two separate reasons.** The first is the sector
size: the Classic's disk addresses 4096-byte logical sectors — the image's
partition table says the FAT32 volume starts at LBA 23381, which is byte
95,768,576 only if the unit is 4 KiB — while the ATA model translated every LBA
with 512, so every read landed one eighth of the way in. The model now serves
4096-byte sectors, `IDENTIFY` counts them (word 60) and reports the size in
words at 117, and the self test reads the FAT32 boot sector through the task
file (`ata: LBA 23381 x 4 KiB is the FAT32 boot sector`).

The second is the register map. The controller is not a task file at `+0`:
control is `+0x00`, soft reset `+0x0C`, the interrupt latch `+0x10` (write one
to clear), its mask `+0x14`, config `+0x18`, the device registers from `+0x54`.
With the latch at `+0x00`, as the model had it, the driver's enable read
answered with a zero; the map is now the hardware's layout, and the driver
still issues no command, so the read is corrected but not the cause of the
missing probe. `VPOD_ATA_TRACE=1`
now names the driver's whole sequence — enable, clock-down, disable, soft reset,
enable, config — which the model answers as the hardware does.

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

The machine has no USB device controller: `classic.c` contains no USB or DFU
code at all, so these descriptors are recorded but nothing answers them. The
smallest addition is a `dev_usb_s5l.c` seam beside the other device files,
holding an endpoint-0 handler that answers the captured identity above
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

`--devmap` counts the blocks past its table, so a cap cannot read as a total.
An unserved read still returns 0 and the guest continues: that tolerance is
this machine's rule, not the guest's, and it is why a run can look healthy
while walking a pointer the image does not contain. The flat model is the one
whose stops mean something.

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
it is a test, not another port. On the connected player the current tree was built,
deployed and booted: it presents its own menu (`docs/evidence/classic-20261207/
y2-ipod-menu.png`), which is the same runner the Classic machine builds from.

### The startup gate, its exact input, and the reset the machine does not model (2026-12-07)

The body does not stop by accident: it decides, and the decision is one function.

- `0x083899B8` reads a value and passes it to `0x082B32E4`. That function returns 1
  only when `(value >> 16) == 0x13` and `(value & 0xffff) >= 0x300`; otherwise the
  caller answers with `0x082B3A44(3)` and falls into `0x0835E934`.
- `0x0835E934` is not a hang: it stores 0 to the watchdog (`0x3C800000`), stores the
  software-reset magic `0xAA5` to `0x3C500050` (the clock/reset block at
  `0x3C500000` + `0x50`) and then spins at `0x0835E94C` (`mov r0,r0` ×4, `b #-24`).
  That spin is only reachable if the reset never happens; on silicon the SoC
  reboots there.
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
than the guest's: `runner-y2` has no SoC reset, so the stub's spin parks the
guest forever. Redirecting that spin to the body's entry on a copy of the image
reaches the kernel's own idle loop and still no pixel, which says the reset is a
reboot this machine cannot carry out, not a panic. The next step named by this
measurement is to model the reset (re-enter the boot entry with RAM preserved,
the way the boot ROM would) and to give the machine the ROM-side state the
second stage expects.
