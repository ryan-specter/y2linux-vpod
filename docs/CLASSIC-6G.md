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
| VIC0 / VIC1 | PL192 register set, software interrupts, per-source vectors, the vector address register at `+0xF00` (read returns the serviced vector, write acknowledges it), VIC1 daisy-chained into VIC0 line 31 | self-test, both flat runs |
| Timers | 8 channels (A-D 16-bit, E-H 32-bit), prescaler, DATA0 match, level IRQ 8 and 7 | self-test, both flat runs |
| I2C0 + PMU | byte-level controller with byte-done in `IICCON` bit 4; PCF50635 register file, hold switch off, battery ADC ready | self-test (write and read-back of `GPIOSTAT`) |
| ATA | task file, IDENTIFY, PIO read/write, IRQ 29, disk-backed | self-test (IDENTIFY words, sector 0 against the image) |
| PL080 DMA | channel copy, terminal-count status, `INTTCCLEAR`, IRQ 16 / 17 | self-test |
| Everything else | a register file that keeps writes and logs the first touch of every unmodelled address, with the PC | both images, every run |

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
| flat run with a 3,000,000-instruction budget | 3,000,240 instructions executed |
| startup gate `0x083899b8` first executed | instruction 2,449,111 without a boot-info block, 2,414,428 with one — reached either way |
| IRQs taken in that run | 1,346 |
| first unserved peripheral | `0x38100000`, at instruction 2,153,374 (one read, one write) |
| CP15 control register at the end | `0x00001005` — MMU, D cache and I cache enabled |
| translation table base | `0x2200c000`, in IRAM0 |
| 1 MiB sections mapped identity | `0x08000000`, `0x22000000`, `0x38300000`, `0x38100000`, `0x38700000`, `0x38e00000`, `0x39900000`, `0x39a00000` |
| NOR at `0x20000000` | a fault: the guest never maps NOR |
| budget ends at pc | `0x22002f90` |
| scatter run, same budget | 2,000,007 instructions, first unmapped access at 151,533 |

Identity mapping is the condition that makes everything below the gate
readable: with the table the guest installs, every address this machine serves
is also the address the guest meant, so a peripheral window it cannot model is
a real gap in the model and not a translation artefact.

### What the map still lacks, in the order the guest reaches it

1. `0x38100000`, one read and one write at pc `0x082b3468`, instruction
   2,153,374. This is the first thing after the gate the machine cannot serve.
   The read returns 0 today, so the guest continues; whether it is a clock,
   reset or bus configuration register is not established.
2. `0x39a00000`, 138,909 reads and 92,605 writes in a 20,000,000-instruction
   run, first at pc `0x22002f08`. The guest spends the rest of the budget in
   this loop.
3. `0x38e02008`, written exactly once per interrupt (46,302 writes against
   46,303 IRQs). The IRQ path acknowledges there, and the machine does not
   model that block, so the serviced VIC line is not the one being retired and
   the core re-enters the handler: the IRQ count (one per batch) reads like a
   storm rather than a tick. Identifying that register is what the interrupt
   path needs next. It is recorded as an open question in `comms/`, not as a
   fact here.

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

`--devmap` counts the blocks past its table, so a cap cannot read as a total.
An unserved read still returns 0 and the guest continues: that tolerance is
this machine's rule, not the guest's, and it is why a run can look healthy
while walking a pointer the image does not contain. The flat model is the one
whose stops mean something.
