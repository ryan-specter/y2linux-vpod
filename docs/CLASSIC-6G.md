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

- **CPU**: Single ARM926EJ-S (ARMv5TEJ) with MMU disabled in retail software (CP15 cache/TCM/ID operations only). Unlike PP5022, there is no secondary COP core or inter-core mailbox.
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
second emulator: the image is loaded the way the boot ROM loads it and executed
by the same ARM interpreter the PP502x machine uses, so the machine builds and
runs on any host and can be measured without the player.

Implemented here, with what exercises each block today. The guest run reaches
only the first two rows in the measured window; the others are covered by
`vpod-classic --selftest`, which drives them through the same entry points the
guest uses.

| Block | What the machine does | Exercised by |
|---|---|---|
| Scatter loader | `[0, 0xAE48)` to IRAM at `0x22000000`, the rest to DRAM at `0x08000000`, entry `0x22000000` | both images, every run |
| Memory | 64 MiB DRAM plus its uncached alias at `0x88000000`, 2 x 128 KiB IRAM, page 0 aliased to IRAM, 1 MiB NOR window | both images, every run |
| VIC0 / VIC1 | PL192 register set, software interrupts, vectored addresses, VIC1 daisy-chained into VIC0 line 31 | self-test (timer and DMA lines, ack and clear) |
| Timers | 8 channels (A-D 16-bit, E-H 32-bit), prescaler, DATA0 match, level IRQ 8 and 7 | self-test |
| I2C0 + PMU | byte-level controller with byte-done in `IICCON` bit 4; PCF50635 register file, hold switch off, battery ADC ready | self-test (write and read-back of `GPIOSTAT`) |
| ATA | task file, IDENTIFY, PIO read/write, IRQ 29, disk-backed | self-test (IDENTIFY words, sector 0 against the image) |
| PL080 DMA | channel copy, terminal-count status, `INTTCCLEAR`, IRQ 16 / 17 | self-test |
| Everything else | a register file that keeps writes and logs the first touch of every unmodelled address, with the PC | both images, every run |

The first access the machine cannot serve is evidence, not a crash: the run
prints the last 64 interpreted PCs and the register set at that moment, then
the addresses in first-touch order.

### What the images do today

Measured with `tools/test-vpod-classic.sh` over a 2,000,000-instruction budget
(the run stops between batches, so it reports a few more), both images,
deterministic:

- both execute the budget with no invalid instruction and no unemulated
  privileged instruction,
- at instruction 151,533 both use their own data as a pointer: the first
  unmapped read is `0x31205344`, the four bytes `"DS 1"` at `0x220089d0`, 0x24
  bytes into the RTXC banner that starts at `0x220089ac` (`"RTXC v3.2b for ARM
  and Thumb - ARM ADS 1.0.1 ..."`),
- the object at `0x22008998` arrives through `0x083cf200` -> `0x083cf288`
  -> `0x083cf160`; the last function is the ARM C++ virtual-base idiom:
  `ldr r0,[this]` (vptr), `ldr r0,[vptr,#-12]`, `add r0,r0,this`, then a field
  at `+52`. A constructed object would have a DRAM vptr there, not text.

The retail 2.0.5 body and the Reprise body do this identically, so the image is
not the variable: something the boot path expects to have been set up before
entry is missing, and a slot that should name a constructed object still holds
the address of a string. NOR is never read before that access, so a missing
`SysCfg` block is not the cause; filling the NOR window with `0xFF` changes
nothing.

The object behind the pointer is exactly `0x38` bytes: two vtable pointers
(`0x08a19bec`, whose entries are Thumb code), three more pointers, and a
36-byte version field that ends at `0x220089d0`. The accessor reads
`this->0x38`, the first byte after the object, which in the image is the next
symbol, the compiler string `"DS 1.0.1 Nov-17-00 Key: 23971"`. The startup
hands the same address to RTXC kernel service `0x1b` at `0x22004658`, so it is
the handoff block (see the boot-path section for the current reading), not an object of the class the accessor was
compiled for: either the call is given the wrong static type, or a boot step
that installs the larger object has not run.

`VPOD_WATCH=1` prints every load from, or of, `0x22008900..0x22008a00` with its
PC, which is how the accessor was located: `0x083cf288` is called with the
kernel block read from the global at `0x220046a0`.

Two more probes answer the rest. `VPOD_STORE_WATCH=<addr,...>` logs the writer
of a word with its registers and a stack scan; `VPOD_BT=<pc>` does the same on
the first executions of a PC.

- The writer that zeroes `0x08a19be0` is the C runtime's own `.bss` clear, at
  pc `0x22000298`: `memset(0x08a19bd4, 0, 0x1215cc)`, with `r2 = 0`. So
  `0x08a19bec` sits 0x18 bytes inside `.bss`, the table must be built at run
  time, and the image bytes there belong to the previous section and are
  correctly discarded. The loader is not at fault.
- The accessor is entered from `0x083cf220` with `r0 = r1 = 0x22008998`,
  `r2 = 0x1b`, `r3 = 0x08a19fec`, return `0x083cf224`. The startup hands the
  same `0x08a19bec` to kernel service `0x1b` at `0x22004658`, so that service
  is what should populate the table; when the accessor runs it is still zero.

So the object's first word is not a vtable pointer but the address of a
table built at run time, and the accessor is a call through that table. The run
does not stop there, but not because the table is empty: this machine answers
the unmapped field read with 0, so the accessor takes the null path and the
guest keeps running. The empty table is why the field it read is banner text.

Service `0x1b` is now followed. `0x22004658` calls it, and the service is a
user of the table, not its writer: `mov r0, #0x1b` with `r1` one of the four
handoff words at `0x22008998` (`0x08a19bec`, `0x08a19bec`, `0x22010f70`,
`0x08a19fec`), then services `0x17`, `0x12` and `0x11` take the others, and the
service reads through the word (`ldr r0,[r4]`, `ldr r0,[r0,#-12]` at
`0x083e1b1c`/`0x083e1b24`) before it does anything else. The table word
`0x08a19bec` takes **exactly one store in a 2,000,000-instruction run and
exactly one in a 20,000,000-instruction run**: the startup's clear at IRAM pc
`0x22000294` (`0x08b3ee55` -> 0). So nothing rebuilds it, and the guest is
not waiting on that service to do it.

### The boot information block, and what supplying it changed

The firmware reads its hardware version from a block the boot ROM leaves at the
top of IRAM1, and vPod does not run that ROM, so the block was zero in every run
above. `--bootinfo` writes the cold-boot block: a `0x100`-byte SysInfo at
`0x2203fe00` (HwVr `0x00130300` at `+0x84`, DRAM size `0x04000000` at `+0xe0`,
DRAM base `0x08000000` at `+0xe4`), the cold warm-boot tag `"----"` at
`0x2203ff00`, `"IsyS"` at `0x2203ff18` and a pointer to the SysInfo at
`0x2203ff1c`. Six selftest checks assert each field, and a mutant with HwVr
`0x00130200` fails the first of them. The value is an assumption about the real
unit, whose SysCfg reports `0x00130100` — a different field, which the startup
gate rejects.

What it changes, measured on both bodies: nothing before the fault. The first
unmapped access is still `0x31205344` at instruction 151,533, the fill entry
still receives the same registers, and the budget still ends at pc
`0x0802dd48`. What it changes after: unmapped accesses at 2,000,000
instructions fall from 2,621,496 to 4,034, so the guest reads the block and its
store path changes, but the startup gate at `0x083899b8` is still never
executed. Starting the same run at DRAM `0x08000000` instead of IRAM0
`0x22000000` does not reach it either: the first unmapped access moves to
instruction 27,569 and the budget ends at `0x220001a4`. So neither the block nor
the entry point accounts for the gate, and the remaining named difference from a
model that does reach it is the fault rule — this machine returns 0 for an
unmapped access where the firmware would abort — and what an entry at DRAM
expects to find in IRAM. Both are open.

### What the clear actually covers, read from the image

The entry point is `b 0x22008968`, which loads `sp` from the word at
`0x22008978` (zero in the image, so it falls back to `0x220089a8` =
`0x22010b70`) and branches to `0x22003a28`. The five words at
`0x22008998` are therefore the C runtime's handoff area, not a kernel
object: two pointers to `0x08a19bec`, then `0x22010f70`, `0x08a19fec` and
`0x22010b70` (the stack top the entry uses).

The clear is `memclr(0x08a18d64, 0x12244c)`, called from `0x2200483c`;
both bounds are literals linked into the image, at IRAM `0x22004854` and
`0x22004858`. (`0x08a19bd4` and `0x1215cc` were register values taken
mid-loop, not the bounds; an earlier note that read them as computed was
wrong.) The
pointer the accessor uses, `0x08a19bec`, is 0x18 bytes inside the cleared
range, and the cleared range begins exactly 0x18 bytes before it: the
range 0x08a19bec..0x08a19fec is 0x400 bytes, the next handoff word.

That the handoff words are the cause is now disproved. A copy of the image
with both DRAM words moved above the cleared range (`0x0A000000` and
`0x0A000400`) still reaches its first unmapped access at instruction 151,533
reading `0x31205344`, so the clear's bounds do not come from them and that
access does not move with them.

What is established: the guest's own startup clears the range that contains
the table, nothing ever rebuilds the table (one store, measured), and the
accessor then reads `this+0x38`. The bounds are literals, so there is nothing
left to derive there; see the boot-path section for what the clear then breaks.

Two corrections to the earlier description. The words at `0x08a19bec` are
a table of Thumb code pointers **in the file image only**: at run time that
range is `.bss`, cleared by the C startup, so the section above describes
the linked image, not what the kernel sees. The banner literal begins at
`0x220089ac`; the failing read lands at `0x220089d0`, its `"DS 1"`. And
service `0x1b` being the filler of the table is an inference from the
argument it is handed, not an observed store: no run has yet seen `0x1b`
write to `0x08a19bec` or seen its return value.

Next experiments, in order:

1. Find the caller that stores that global where a `this` pointer is later
   read, by watching stores of `0x220046a0`'s value and the first `this` use.
2. Compare the same slot in the retail 2.0.5 body: it fails identically, so the
   answer is in the shared boot path, not in either image.
3. After that wall, the next blocks the boot needs are the LCD command port and
   compositor, and ATA enumeration (the machine already answers the disk).

`tools/build-poc.sh` builds the machine for the Y2
(`firmware/.cache/poc/vpod-classic`, static armhf, 477 KB) and the installer
places it at `/usr/bin/vpod-classic`. It is not on the boot path yet: it has no
native guest execution and no frame output, so the menu does not start it.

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

### The boot path end to end, and why the table cannot be built

```
0x22000000  b 0x22008968
0x22008968  ldr sp,[0x22008978] (=0) ; ldreq sp,[0x220089a8] (=0x22010b70)
0x22008974  b 0x22003a28
0x22003a28  push ; bl 0x2200897c (load address) ; bl 0x22004808
0x22004808  memclr(0x2200af98, 0x57dc)     IRAM
0x2200483c  memclr(0x08a18d64, 0x12244c)   DRAM: the C runtime .bss
0x22003a48  bl 0x22004640                  register memory regions
0x22004640  r0=27 arg [0x2200899c]=0x08a19bec
0x22004660  r0=23 arg [0x22008998]=0x08a19bec
0x22004670  r0=18 arg [0x220089a0]=0x22010f70
0x22004684  r0=17 arg [0x220089a4]=0x08a19fec
0x220036a0  ldr pc,[pc,#-4] -> 0x083e1b18
0x083e1b1c  ldr r0,[r4]        r4 = 0x22008998, so r0 = 0x08a19bec
0x083e1b24  ldr r0,[r0,#-12]   reads 0x08a19be0, inside the .bss just cleared
```

The clear bounds are literals the firmware itself links in: `0x22004844` =
`0x2200af98`, `0x22004848` = `0x57dc`, `0x22004854` = `0x08a18d64`,
`0x22004858` = `0x12244c`. So the range that holds the table is `.bss` by the
guest's own definition, and the first kernel service call is already a user of
the table it is being asked to create: `0x083e1b18` dereferences
`[0x08a19bec-12]` before any service can write anything.

Two further facts close the alternatives. The bytes the image carries at
`0x08a19bec` are Thumb code pointers (`0x08b3ee55`, `0x08b3edea`, ...), not a
vtable header: shrinking the clear to stop exactly at the table on a copy of
the image (`0x12244c` -> `0xe88`) does not help, and the first unmapped access
moves *earlier*, to instruction 3,381. And nothing writes the table after the
clear: a store watch on `0x08a19bec` records exactly one store, and it lands in
the `memclr` fill loop at `0x22000294` (`memclr` entered at `0x220002d4`,
reached by `bne 0x220002d4` at `0x2200483c` with the bounds `0x08a18d64` and
`0x12244c`; this is the one clear described above, not a second one), and a
store watch on the global `0x220046a0` records none, so that pointer is static
data.

The address `0x08a19bec` appears in the image exactly twice, both times as data
in the handoff area (`0x22008998`, `0x2200899c`); outside those two data words
the pattern appears nowhere, literal pools included. That does not prove no code
can compute the address from another base, so the supported statement is the
weaker one: no code in the image names the table directly, and no write reaches
it in 20,000,000 instructions, so any writer would have to compute it and none
does in this run. A load-time model of the table cannot work, because the
guest's own clear covers it: `0x08a18d64 + 0x12244c = 0x08b3b1b0`, and
`0x08a19bec` is inside that range, so anything written there at load is zeroed
by `0x22000294` before the first reader. Two possibilities remain: the real boot
path does not clear the range the image's literals name, or a guest phase
reached through the handoff pointer writes the table before its first reader.
Measured, nothing writes it in 20,000,000 instructions, and the reader runs
before any such phase; settling it needs a boot-ROM trace or a running device,
not a guess from the image. The DFU port cannot supply it: it has no address
parameter (see Instruments).

## Instruments

`tools/classic-dfu` is the read-only instrument for a Classic sitting in DFU mode.
It prints the descriptors the boot ROM reports, the DFU state, and the block the
upload request returns, and it never sends a firmware write. Measured on the
attached player (05ac:1245, serial 87020000000001): the functional descriptor
declares download and upload, a 10 ms detach timeout and a 2048-byte transfer
size; the upload answers a fixed 64-byte block for every size asked, and only
sporadically. DFU 1.1 has no address parameter, so this port identifies the
device and reports its state; it cannot read memory, which means it cannot supply
the boot-path values or host instrumentation that running code on the device
would. An image that the boot ROM has not signed cannot start there at all, so
the figures below come from the runner, not from the player.

`--devmap` is the profile instrument: for a runner run it prints the windows it
can hold that the machine could not service, with read, write and fetch counts
and the pc of the first access, and it counts the blocks past its table so a cap
cannot read as a total. The
RepriseOS body with a 2,000,007-instruction budget reports exactly one unserviced
block before its first unmapped access: `0x31205300`, read twice from pc
`0x083cf16c`. That is not a stop: this machine answers an unmapped read with 0,
so the accessor's null check passes and the guest runs on. On silicon the same
read would data-abort unless the region is mapped, which is why the tolerance
belongs to this machine's rule and not to the guest. The access is a pointer
read rather than a peripheral (the pointer is banner text, above), so no
unmodelled device stands in the way at that point; the cause is upstream state
(inference), and where the fill destination below comes from is the open
question. Everything reached afterwards is the walk through
the uninitialised pointer, and it is reported apart: 255 blocks are listed and
2,605,339 more are counted as dropped, because the table holds 256 and a cap must
not read as a total.

Where the run actually ends, measured: at 200,000, 2,000,000, 8,000,000 and
20,000,000 instructions the guest is at pc `0x0802dd48` when the budget ends,
inside the fill routine at `0x0802dd44`, and the unmapped-access count grows
with the budget (21,496; 2,621,496; 11,288,154; 28,621,496). So the body spins
in that
fill. The fill is a zero pattern (`r1 = 0`, `str r1,[r0],#4`, stride `r3`,
`subs r4,r4,#65536` / `bhi`) reached from the frame at `0x083ac228`
(`bl 0x083cf248`, argument `sp`), with the first store landing at `0x4487059c`. That destination is the open
question in comms/, not a map row: the machine maps nothing at `0x44800000`.
