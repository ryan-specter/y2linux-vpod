# The iPod hardware map

One row per fact this project relies on about the device: memory and register
addresses, interrupt numbers, USB and SCSI encodings, dock contacts, and the
kernel interfaces the player exposes. It is generated from
`hardware/ipod-map.tsv` by `tools/hwmap doc`; edit the data file, never this
page.

Every row cites a file in this tree and a literal string in it. `tools/hwmap
check` fails when a cited string disappears, so a fact cannot outlive the code
that proved it. The grade says how it is known: `live` was seen on the player
or measured against it, `code` is implemented in this tree, `doc` is stated in
a design document because the implementation has not reached it yet.

New facts are added when a function is perfected, not in a separate pass:
whatever offset, bit or opcode the change depended on becomes a row with the
evidence that settled it. A row whose grade is still `doc` after the function
ships is a lie in waiting and should be upgraded or deleted.

## CPU, memory and peripheral windows

| Address | Name | Meaning | Grade | Evidence |
| --- | --- | --- | --- | --- |
| `svc #0x123456` | host debug channel | semihosting call: r0 selects the operation, 0x04 writes the NUL-terminated string at r1 to the host's stderr | code | `PRIV_SEMIHOST 0xef123456u` in `firmware/runner/privtrap.h` |
| `0x083924D8` | Classic interrupt-mask leaf pair | two adjacent leaf functions the kernel locks and drawing code call: irq_restore at 0x083924D8 (msr CPSR_c, r0; mov pc, lr) and irq_disable at 0x083924E0 (mrs r0, CPSR; msr CPSR_c, #0x93; mov pc, lr). They write CPSR_c only (bits 7:0: mode, T, F, I), leaving the condition flags and A alone, and the disable forces SVC with a constant instead of OR-ing the old value. The five words occur exactly once in the body, at file offset 0x39d470 of the 0xAF98-based image | doc | `83924d8: e121f000` in `docs/PV-CLASSIC.md` |
| `0x0F000880` | paravirtual stubs for the Classic mask pair (PV_CL_RESTORE 0x0F000880, PV_CL_DISABLE 0x0F000900) | the scan anchors on the disable word mrs r0, CPSR and requires all five words of the pair, so a bare msr CPSR_c, r0; mov pc, lr tail is never redirected; both stubs save and restore the caller APSR because the originals write CPSR_c only, and the disable traps on a mode change because a stub cannot swap banked registers | code | `0xe321f093u` in `firmware/runner/pv.c` |
| `0x18000000` | loaded game window | the 2.0.5 OS maps virtual 0x18000000 as one 1 MiB section onto the top megabyte of DRAM (descriptor 0x0BF00C1E at TTB+0x600, TTB 0x2200C000, so physical 0x0BF00000), decrypts the game's eapp image into it and checks the header there at 0x080E91F8 ([0] = 'eapp', [+4] <= 0x10001000); the model honours DRAM-backed section descriptors from the guest's own first-level table, maps the megabyte natively when the host address is free, and re-reads each alias on TLB maintenance (CP15 c8). Reading zeroes there shows "This version of the game is no longer supported." | live | `descriptor 0x0BF00C1E at` in `firmware/runner/s5l8702.c` |
| `0x08093718` | Classic wheel packet decoder | state at 0x089d2b8c: +0x0c running total in counts, +0x10 UI taken mark, +0x04 per-touch dead-zone threshold, +0x08 held counts; deltas wrap at 96 per turn, held counts past +-3 clear the threshold and are discarded, deltas within +-35 add to the total and post one event (0x0807c964), larger jumps are dropped | doc | `## The decoder (0x08093718)` in `docs/CLASSIC-WHEEL.md` |
| `0x080dae38` | Classic UI wheel fetch | returns total - taken (counts since the last fetch), touch state and touch count, then sets taken = total; the UI read 0x080d1a78 adds an acceleration bonus from 0x08279468 when [0x089d3528+0x10] is set, so screens move by counts per fetch | doc | `## What the UI reads (0x080dae38, 0x080d1a78)` in `docs/CLASSIC-WHEEL.md` |
| `0x083ec988` | ScreenLock_Files | Screen Lock persists its 4-digit code and lock state in iPod_Control\Device\_locked (locked) and iPod_Control\Device\_unlocked (unlocked); absent files mean no code set. Volume Limit Lock uses separate _volumelocked/_volumeunlocked files. | live | `iPod_Control\Device\_locked` in `docs/evidence/2026-12-23-screen-lock-re/README.md` |
| `0x0805d078` | ScreenLock_Xor32 | 32-byte Screen Lock payload holds 4 ASCII digits at bytes 0..3 and literal bytes 0x04..0x1F at bytes 4..31; each of the 8 LE uint32 words is XORed with 0xA4253891 ^ (~key) where key is the upper 32 bits of the FireWire GUID at SysInfo+0x3C. Legacy 4-byte files store plaintext ASCII digits. | live | `0xA4253891` in `docs/evidence/2026-12-23-screen-lock-re/README.md` |
| `0x2203800C` | audio slot sample count | slot i (stride 4) of the output ring at 0x22038000: 16-bit samples in the slot, counted in the song's own channels although the slot holds stereo pairs; the pump at 0x22006430 copies count / channels * 4 bytes, so a mono song counted as stereo reads past slot 6 and the SRAM end | code | `samples at +12+4i, counted in the song's own channels: a slot always holds` in `firmware/runner/s5l8702.c` |
| `0x2203FF06` | AAC rate for the DSP program | 16-bit index of the song's own rate (0 = 96 kHz, 3 = 48, 4 = 44.1, 7 = 22.05, 11 = 8), written by the OS at 0x0809B0A0 before a program's first job; bits 1 and 2 of 0x2203FF00 are set with it. Not the I2S rate: a game's 22.05 kHz music plays through a 44.1 kHz output. Read as 4 on the player during a 44.1 kHz song (2026-12-26) | live | `unsigned idx = dsp_get16(DSP_PARAM + 6u);` in `firmware/runner/s5l8702.c` |
| `CP15 c7,c10,1 then c7,c5,0` | New program code | ARM926EJ-S sequence that makes written code runnable: MCR p15,0,rX,c7,c10,1 (or c14,1) cleans the 32-byte line at rX, MCR p15,0,rX,c7,c5,0 invalidates the whole instruction cache. RepriseOS does both at 0x08a1b6f8..0x08a1b710 and 0x08a1b734..0x08a1b754; OS 2.0.5 invalidates at 0x07ff8224 after cleaning the whole data cache. Native guest code on the Cortex-A7 needs the same two steps from the host, at the address it runs from. | code | `(insn & 0x0fff0ffdu) == 0x0e070f15u` in `firmware/runner/interp.h` |

## Memory-mapped registers

| Address | Name | Meaning | Grade | Evidence |
| --- | --- | --- | --- | --- |
| `0x00000000` | boot ROM | 64 KiB mirrored ROM; holds the DFU entry at Menu+Select | doc | `0x00000000` in `docs/CLASSIC-6G.md` |
| `0x08000000` | DRAM | 64 MiB of mobile DDR; the ceiling the layer must lift | doc | `0x08000000` in `docs/SYSTEM-MODEL.md` |
| `0x20000000` | NOR flash window | 1 MiB NOR, mirrored; SysCfg, IMG1/IMG2 and disk mode | doc | `0x20000000` in `docs/SYSTEM-MODEL.md` |
| `0x22000000` | internal SRAM | kernel state, thunks and audio mailboxes | doc | `0x22000000` in `docs/SYSTEM-MODEL.md` |
| `0x38000000` | peripheral window | 128 MiB SoC register window | doc | `0x38000000` in `docs/CLASSIC-6G.md` |
| `0x38900000` | video compositor | layer descriptors in DRAM, panel push (Classic SoC; the 5.5G guest draws through the BCM2722 instead, docs/RENDERING-PATHS.md) | doc | `0x38900000` in `docs/SYSTEM-MODEL.md` |
| `0x38C00000` | AES engine | AES-128-CBC for IMG1 firmware containers, family GID key | doc | `0x38C00000` in `docs/CLASSIC-6G.md` |
| `0x3C100000` | RNG | random number generator | code | `RNG_BASE` in `firmware/runner/classic.c` |
| `0x3C200000` | click wheel | position, touch, mask and mode registers | doc | `0x3C200000` in `docs/SYSTEM-MODEL.md` |
| `0xC5000000` | USB OTG block | ChipIdea/ARC device controller of the PP502x, modelled register by register | code | `ARC/ChipIdea, at 0xC5000000, IRQ 20` in `firmware/runner/dev_arc.c` |
| `0xC5000140` | USBCMD | operational command register (RUN 0x1, CTRL_RESET 0x2) | code | `R_USBSTS` in `firmware/runner/dev_arc.c` |
| `0xC5000144` | USBSTS | status; INT 0x1, PORT_CHANGE 0x4, RESET 0x40, SOF 0x80, SUSPEND 0x100 | code | `R_USBSTS` in `firmware/runner/dev_arc.c` |
| `0xC5000184` | PORTSC1 | port status; CCS 0x1, PE 0x4, RESET 0x100, HS 0x08000000 | code | `R_PORTSC1` in `firmware/runner/dev_arc.c` |
| `0xC50001A4` | OTGSC | OTG status; ID, A/B session valid, B-session-end W1C bits | code | `R_OTGSC` in `firmware/runner/dev_arc.c` |
| `0xC50001B0` | ENDPTPRIME | write a bit to arm the endpoint's next transfer | code | `ENDPTPRIME` in `firmware/runner/dev_arc.c` |
| `0xC50001B8` | ENDPTSTATUS | transfers the controller has taken but not completed | code | `ENDPTSTATUS` in `firmware/runner/dev_arc.c` |
| `0xC50001BC` | ENDPTCOMPLETE | W1C completion bits; OUT bit n, IN bit 16+n | code | `ENDPTCOMPLETE` in `firmware/runner/dev_arc.c` |
| `0x30000000` | BCM2722 host ports | write/read pointer, data port and control for two ports, 64 KB apart; all chip memory and every display call goes through them | code | `0x30000000: a write pointer` in `firmware/runner/dev_bcm.c` |
| `0x10000400` | VideoCore doorbell (chip address) | reached through the data port; the GL command FIFO flush writes 0xA5A50002 here after updating its 24 KB ring | doc | `**`0xA5A50002`** (literal `0x27f00c`) to chip address` in `docs/RENDERING-PATHS.md` |
| `0x10000000` | DRAM (Video guest) | 64 MiB; bit 26 is an alias (0x14000000 is the same memory) and the firmware forms both forms | code | `ALIAS_BIT26 0x04000000u` in `firmware/runner/machine.c` |
| `0x90000000` | DRAM uncached alias | bit 31 set: the same DRAM without caching; 44 firmware sites form it with orr #0x80000000 | code | `ALIAS_UNCACHED 0x80000000u` in `firmware/runner/machine.c` |
| `0xF000F000` | remap unit | logical then physical word per window; slot 3 (+0x18/+0x1c) puts the last MiB of DRAM at 0x18000000 | code | `0xf000f000u` in `firmware/runner/dev_soc.c` |
| `0x4001FF1C` | boot handoff pointer | "IsyS" at 0x4001ff18, then the address of the handoff block (0x4001fe00) | code | `0x4001ff1c` in `firmware/runner/machine.c` |
| `0x4001FEE0` | handoff SDRAM size | bytes of DRAM at block +0xe0, read at firmware 0x13e8; 64-128 MiB encodes as 64 MiB and 128 MiB or more panics | code | `SDRAM size` in `firmware/runner/machine.c` |
| `0x40006000` | memory layout descriptor | 0x90 bytes in IRAM: +0x20 DRAM total, +0x24/+0x28 heap floor, +0x2c twelve exception stacks; saved to DRAM 0x14983060 | doc | `0x40006000` in `docs/MEMORY-EXTENSION.md` |
| `0x18000000` | top-MiB window | 1 MiB logical window onto the last MiB of DRAM, set up by firmware 0xdf0c0 and 0xdaab8; not mapped by the runner today | doc | `0x18000000` in `docs/MEMORY-EXTENSION.md` |
| `0xC30001FC` | ATA command/status | retail disk driver writes the command byte here last (driver block +0x48); a command the storage service lacks is aborted and logged | doc | ``+0x48` command/status `0xC30001FC`` in `docs/DISK-MAINTENANCE.md` |
| `0xC30003F8` | ATA control/alt status | device control and alternate status, driver block +0x50 | doc | ``+0x50` control `0xC30003F8`` in `docs/DISK-MAINTENANCE.md` |
| `0x70006000` | SER0 dock UART | 16550 on the 30-pin connector's serial pins; 0x20 bytes, registers 4 bytes apart (reg = (off >> 2) & 7) | code | `SER0 at 0x70006000` in `firmware/runner/dock.h` |
| `0x38E00000` | VIC0 | PL192 interrupt controller, lines 0-31; timers 8 and 7, ATA 29, DMAC0 16, DMAC1 17 | code | `0x38E00000u` in `firmware/runner/s5l8702.c` |
| `0x38E01000` | VIC1 | second PL192, daisy-chained into VIC0 line 31 | code | `0x38E01000u` in `firmware/runner/s5l8702.c` |
| `0x3C700000` | timers | 8 channels at 0x20 stride, CON/CMD/DATA0/DATA1/PRE/CNT, TSTAT at +0x118 | code | `0x3C700000u` in `firmware/runner/s5l8702.c` |
| `0x3C600000` | I2C0 | IICCON/IICSTAT/IICADD/IICDS, byte ready in IICCON bit 4 | code | `s5l.i2c_byte_done ? 0x10u` in `firmware/runner/s5l8702.c` |
| `0x38700000` | ATA | CE-ATA host: control at +0x00 (bit 0 enable, bit 1 clocked down), soft reset +0x0C, IRQ latch +0x10 (write one to clear), mask +0x14, config +0x18, task file at +0x54, command at +0x70, READY +0x78, IRQ 29; 512-byte logical sectors | code | `0x38700000u` in `firmware/runner/s5l8702.c` |
| `0x38200000` | PL080 DMAC0 | channels at +0x100 + 0x20, terminal count at +0x04, IRQ 16 | code | `0x38200000u` in `firmware/runner/s5l8702.c` |
| `0x38200100` | PL080 channel item registers | per channel at +0x100 + 0x20 x n: +0x00 source, +0x04 destination, +0x08 link (address of the next item; writing it only sets the link, the channel fetches that item when its current transfer ends), +0x0C control (bits 0-11 transfer count, at most 4095 per item), +0x10 CONF (bit 0 enable); an item in memory is the same four words, and a driver starts a task by copying a whole item over +0x00..+0x0C before setting CONF.E (write order seen on the USB rig, the open 6G firmware, screen channel 4) | code | `writing it never touches SRC, DST or` in `firmware/runner/s5l8702.c` |
| `0x38200004` | PL080 terminal-count status and clear | one bit per channel at +0x04 (status) and +0x08 (write 1 to clear); control bit 31 asks for a count when an item ends; a count is one bit, so two items that end before the driver's interrupt runs are seen as one, and a driver that counts one finished task per interrupt (the open 6G firmware playing audio, channel 2) then waits forever; on the device a playback item lasts its playing time (512 bytes = 2.9 ms at 44.1 kHz), so this never happens there, and the model holds a playback item's end while its channel's previous count is unacknowledged, at most 20 ms after that count | code | `raises a count waits while this channel's previous count is` in `firmware/runner/s5l8702.c` |
| `0x38E00F00` | VIC0 source number and acknowledge | the register at +0xF00 returns the number of the source being serviced, which the IRQ dispatcher shifts into a bit mask and indexes a table with, and a write to it acknowledges that source | code | `case 0xf00: {` in `firmware/runner/s5l8702.c` |
| `0x38E01F00` | VIC1 vector address | the same register in the second controller, 0x1000 above VIC0's; the boot code's handler references both | code | `case 0xf00:` in `firmware/runner/s5l8702.c` |
| `0x38E02000` | interrupt-pending block behind the two VIC pages | write-1-to-clear of a serviced source: +0x08 retires VIC0 sources, +0x0C VIC1; the IRQ dispatcher writes 1<<source there after servicing it | code | `0x38E02000u` in `firmware/runner/s5l8702.c` |
| `0x38100000` | memory interface unit | config word at +0x00, read-modify-written with bits [2:0] set to 1, 3 or 5 while every other bit is preserved | code | `0x38100000u` in `firmware/runner/s5l8702.c` |
| `0x38500000` | clock divider | divider written at +0x1000 just before the GPIO pins that select the same clock | code | `0x38500000u` in `firmware/runner/s5l8702.c` |
| `0x3C200000` | click-wheel controller | +0x14 bits 0-2 are interrupt flags and are write-one-to-clear; +0x0C bit 0 is RX-ready and bit 3 is TX-busy; +0x04 bit 0 starts the command in +0x1C; reading +0x18 pops the oldest received packet | code | `ClickWheel controller` in `firmware/runner/s5l8702.c` |
| `0x3C200000` | click-wheel packet bits 8-12 | the five-button mask: the guest keeps (pkt << 19) >> 27, stores it in its wheel state and posts a button event when it differs from the previous packet | live | `btn5 << 8` in `firmware/runner/s5l8702.c` |
| `0x3C200000` | click-wheel packet bit 30 | set while the ring is touched and clear in the lift packet; the guest tests it with tst #0x40000000 | live | `0x40000000u` in `firmware/runner/s5l8702.c` |
| `0x3C200000` | click-wheel 0x063A answer bits 16-30 | the guest reads this answer as (answer << 1) >> 17, fifteen bits of ring value | live | `(pkt << 1) >> 17` in `firmware/runner/s5l8702.c` |
| `0x3CC00000` | serial port | control, config, interrupt, divisor and FIFO registers the boot programs | code | `0x3CC00000u` in `firmware/runner/s5l8702.c` |
| `0x39A00000` | external interrupt controller (SYSALV) | status words read by the boot at +0x8c, +0x98, +0xac, +0xcc and +0xec | code | `0x39A00000u` in `firmware/runner/s5l8702.c` |
| `0x38300000` | LCD controller classic | S5L8702 TFT port: +0x04 WCMD, +0x1C STATUS (bit 1 ready, bit 4 busy), +0x40..+0x5C WDATA FIFO, +0x70 FR_GO | code | `#define LCD_BASE` in `firmware/runner/s5l8702.c` |
| `0x3C7000B4` | TimerE TECNT | 1 MHz microsecond counter (+0xB4 in 0x3C700000) polled for delays | code | `1 MHz` in `firmware/runner/s5l8702.c` |
| `0x3CA00000` | I2S0 classic | S5L8702 I2S audio TX interface (+0x10 FIFO, +0x40 CLKDIV) fed via PL080 DMAC0 | code | `#define I2S0_BASE` in `firmware/runner/s5l8702.c` |
| `0x08B3C000` | RepriseOS CFW base | relocated CFW payload tail: the body carries it appended after the stock OS image and the loader places it here, above the OS BSS end 0x08b3b1b0 | code | `0x08b3c000u` in `firmware/runner/s5l8702.c` |
| `0x38900000` | DISP composer classic | S5L8702 5-layer display pipeline (+0x08 enable, +0x58 layer descriptors, +0x214 geometry) | code | `#define DISP_BASE` in `firmware/runner/s5l8702.c` |
| `0x3C300000` | SPI0 bootflash controller | S5L8702 SPI0 NOR flash controller (+0x08 status ready bits 0x3E00, +0x10 RXDATA, +0x20 TXDATA) | code | `#define SPI0_BASE` in `firmware/runner/s5l8702.c` |
| `0x3CE00000` | SPI1 controller | S5L8702 SPI port 1 (+0x08 status 0x3E00) | code | `#define SPI1_BASE` in `firmware/runner/s5l8702.c` |
| `0x3D200000` | SPI2 controller | S5L8702 SPI port 2 (+0x08 status 0x3E00) | code | `#define SPI2_BASE` in `firmware/runner/s5l8702.c` |
| `0x3C800000` | Watchdog / reset classic | S5L8702 watchdog/reset register (+0x00 bit 20 triggers reboot) | code | `#define WDT_BASE` in `firmware/runner/s5l8702.c` |
| `0x38400000` | USB OTG DWC2 device core | device mode: setup and data packets through the core's 8-byte status word and one FIFO window per endpoint, endpoint enable/NAK/stall, device registers from 0x800, IN endpoints at 0x900 and OUT at 0xb00 | code | `DWC2_BASE` in `firmware/runner/dev_dwc2.h` |
| `0x3CF00144` | GPIO hold switch classic | S5L8702 PDAT10 bit 6 (+0x144) active-high hold switch state and PDAT14 bit 7 (+0x1C4) | code | `s5l8702_set_hold` in `firmware/runner/s5l8702.c` |
| `0x38300000` | LCD panel command port | command byte at +0x04, parameters and pixels at +0x40..+0x5C; 0x2A/0x2B set the window from big-endian byte pairs, 0x2C starts a memory write, 0x28/0x29 display off/on; 320x240 RGB565, one pixel per 16-bit access | code | `s5l.lcd_cmd == 0x2au` in `firmware/runner/s5l8702.c` |
| `0x38300000+0x1C` | LCD status | idle status reads 0x0106, so the write-FIFO busy bit (4) is clear and the guest can send; +0x8C bits 1:0 read zero | code | `s5l.lcd_reg[0x1c / 4] = 0x0106u` in `firmware/runner/s5l8702.c` |
| `0x38700000` | ATA controller registers | control at +0x00 (bit 0 enable, bit 1 clocked down), soft reset +0x0C, IRQ latch +0x10 (write one to clear), mask +0x14, config +0x18, DMA count +0x34, buffer start +0x3C, device registers from +0x54 | code | `case 0x00: return (s5l.ata_reg[0]` in `firmware/runner/s5l8702.c` |
| `0x38700000` | ATA logical sector size | IDENTIFY words 106/117 declare the geometry and every LBA is one logical sector of it: 4096 bytes for a 4Kn volume (its partition's FAT32 boot sector sits at LBA x 4096) and 512 otherwise, decided from the volume's own partition table | code | `#define ATA_SECTOR_BYTES` in `firmware/runner/s5l8702.c` |
| `0x3C600000 +0x00` | IICCON reset value | the boot ROM leaves 0x184 (CK_REG 4, ACK_GEN, byte interrupt enabled) and the retail driver only read-modify-writes the register, so a model must carry the inherited value for the driver's own writes to land on top of it | code | `s5l.iiccon = 0x184u` in `firmware/runner/s5l8702.c` |
| `VIC0 line 21` | I2C0 interrupt | raised while IICCON[13:8] and IICSTAT2[13:8] are both set; START and STOP are sources too, so a driver that waits for the STOP interrupt wakes | code | `#define IRQ_I2C0` in `firmware/runner/s5l8702.c` |
| `0x3C600000 +0x00 bit 4` | I2C0 byte completion | a byte completes on the next machine tick, not on the start write: the retail drivers start the next byte before retiring the previous interrupt, so an instant completion is wiped by their own acknowledge | code | `s5l.i2c_armed = 1;` in `firmware/runner/s5l8702.c` |
| `0x3C600000 +0x00 bit 7` | I2C0 byte start | bit 7 is a start bit: a driver that loads IICDS and sets it clocks that byte, and the power driver sends every register index this way without touching bit 4 | code | `0x10u | 0x80u` in `firmware/runner/classic.c` |
| `0x73 register 0x4b bit 2` | power-chip cable bit | the power task's first predicate (0x082dbe0c: and #4, lsr #2) reads this bit as "a cable is on the port"; the status-bar path at 0x080aa088 returns early unless it is set, so MBCS1 is 0x07 with bits 0 and 1 | code | `return pmu_charge_power() ? 0x07u : 0x00u;` in `firmware/runner/s5l8702.c` |
| `0x73 register 0x4c` | MBCS2 charger state | low nibble: 0 playing, 3 USB fast charge, 10 battery full, 11 halt; bits 5:4 charger source 2 = USB; the guest power task derives Charging and Charged from this and the charger-status pin | code | `s5l.pmu[0x4c] = 0x23u;` in `firmware/runner/s5l8702.c` |
| `0x73 register 0x4d` | MBCS3 charge limit status | bit 4 ILIM while charging, bit 5 VLIM at full, bits 6 and 7 VBATSTAT and VRES when the cell is present: 0xD0 charging, 0xE0 full, 0xC0 on battery or external resting | code | `s5l.pmu[0x4d] = 0xd0u;` in `firmware/runner/s5l8702.c` |
| `0x73 registers 0x54..0x57` | PCF50635 ADC channels | mux 1 battery subtractor converts as 2250 + raw*2000/1023 mV, mux 2 charger ID reads 0 V, mux 7 accessory ID is an open line at full scale 1023 or 860 with a dock contact; the guest runs its own gauge and accessory check | code | `if (ch == 2u) return 0u;` in `firmware/runner/s5l8702.c` |
| `0x38700000 +0x78` | ATA read bridge | a read of one of the eight device registers is a bus cycle: PIO_READY bit 1 says a cycle may start, bit 0 says an answer is waiting in PIO_RDATA +0x7c, and a status read is a cycle like any other, so a model that raises bit 0 for sector data only hangs the first status read | code | `case 0x78:` in `firmware/runner/s5l8702.c` |
| `0x38700000 +0x54` | ATA PIO data port | a read cycle here hands over the next 16-bit word of the sector; the register is 16 bits wide with 31:16 reserved, so a 32-bit cycle takes exactly one word, which is what the driver's 256-cycle IDENTIFY loop stores one per iteration | code | `case 0x54:` in `firmware/runner/s5l8702.c` |
| `0x38700000 +0x7c` | ATA answer port | every task-file cycle publishes its result here and reading it consumes the answer, so a second read never reports a stale value as a fresh event | code | `case 0x7c:` in `firmware/runner/s5l8702.c` |
| `0x38700000` | ATA logical sector size | the Classic volume is addressed in 512-byte logical sectors: IDENTIFY word 60 counts 711,336 of them, word 106 stays 0 and word 117 counts 256 words, and LBA 187048 x 512 is the FAT32 boot sector | code | `#define ATA_SECTOR_BYTES` in `firmware/runner/s5l8702.c` |
| `0x48000000` | the same DRAM, cache-bypassing alias | the SoC answers DRAM again 0x40000000 above its base; the USB driver allocates its endpoint-0 buffer in that mirror and hands the physical address to the controller, so both forms must reach the same bytes or the driver reads a buffer the core never wrote | code | `uncached mirrors are backed by` in `firmware/runner/s5l8702.c` |
| `0x3CC04000` | serial port 1 | the UART block is four ports 0x4000 apart: their receive registers are at 0x3CC00020, 0x3CC04020, 0x3CC08020 and 0x3CC0C020, so one window of 0x10000 covers them and 0x1000 covers only the first | code | `#define UART0_SIZE` in `firmware/runner/s5l8702.c` |
| `0x3C200000` | click-wheel packet bits 16-25 | the ring scan position: the guest keeps (pkt >> 16) & 0x3ff at wheel state +0x24 while the touch bit is set and clears it on release, then reduces it to a 3-phase position | live | `(pos10 << 16)` in `firmware/runner/s5l8702.c` |
| `0x39A00000` | external interrupt controller banks | four banks of seven words: INTLEVEL at +0x80, INTSTAT at +0xA0, INTEN at +0xC0, INTTYPE at +0xE0, word g holding group g's 32 pins; group g reaches VIC0 line 6-g and INTSTAT is write-1-to-clear | code | `EIC pending registers (0x0A0..0x0BC): write-1-to-clear.` in `firmware/runner/s5l8702.c` |
| `0x08000000` | DRAM window size | the machine's DRAM is a setting, not a constant: 32 to 256 MiB from VPOD_CLASSIC_RAM_MB, default 64, capped at 256 because DRAM stops at 0x18000000 below the eapp game section and PV_BASE 0x21000000; the boot information block carries the same value at SysInfo+0xe0 so firmware and machine cannot disagree | code | `VPOD_CLASSIC_RAM_MB` in `firmware/runner/s5l8702.c` |
| `0x21000000` | paravirtual host page | the runner maps its interrupt-mask stubs and HLE traps at 0x21000000, between NOR and IRAM, so Classic DRAM can grow to 256 MiB without colliding with the old 0x0F000000 page | code | `0x21000000u` in `firmware/runner/pv.h` |
| `0x38400000` | USB OTG core | Synopsys device controller the Classic firmware drives; IN endpoint block at +0x900 and OUT block at +0xb00, stride 0x20 | code | `EP_IN_BASE` in `firmware/runner/dev_dwc2.c` |
| `0x3C400028` | USB PHY status, bit 0 | bit 0 reads 1 while VBUS is on the port (cable present) and 0 without it; the firmware's USB stack reads this word and GOTGCTL's B-session-valid bit together as "the session is valid" and stops its controller when either is clear | code | `o == 0x28u / 4u` in `firmware/runner/s5l8702.c` |
| `0x38400000` | USB OTG control, bit 19 | GOTGCTL bit 19 is B-session valid: the core reports VBUS on the port from the B (peripheral) side; the firmware reads it as the other half of the session test and the core latches it when the device connects | code | `d.core[R_GOTGCTL / 4] |= 0x00080000u` in `firmware/runner/dev_dwc2.c` |
| `0x38500000` | audio DSP | program window in IRAM 0x22020000, start +0x984, status +0xA98 bit 2 (running or job done), clear +0xC48, mailbox +0x100 takes a job address, halt +0x400 | code | `if (o == 0x984u / 4u || o == 0x100u / 4u) s5l.sm1[0xa98u / 4u] |= 4u;` in `firmware/runner/s5l8702.c` |
| `0x0a..0x10` | PMU BCD clock | seconds, minutes, hours, weekday, day, month, year as BCD; the retail OS is not observed reading it and the open firmware reads it as local time | code | `weekday, day, month, year: BCD` in `firmware/runner/dev_i2c.c` |

## Register bits that change behaviour

| Address | Name | Meaning | Grade | Evidence |
| --- | --- | --- | --- | --- |
| `0x38C00000+0x04/+0x0C/+0x14/+0x20/+0x24/+0x28/+0x5C/+0x6C/+0x74` | AES engine registers | +0x04 go; +0x0C bit0 done (W1C); +0x14 bit0 encrypt, bits3:1 mode (OS uses 7); +0x28/+0x24 in addr/size; +0x20 out addr; +0x5C..+0x68 key BE words; +0x6C key select (0 = software key); +0x74..+0x80 IV BE words | code | `key select: 0 = the key in +0x5C..+0x68` in `firmware/runner/s5l8702.c` |
| `0x1` | USBSTS.INT | interrupt summary; the only bit the guest's USB task needs to wake | code | `STS_WAKE_BITS` in `firmware/runner/dev_arc.c` |
| `0x40` | USBSTS.RESET | bus reset latched for the driver, not just reflected | code | `0x40` in `firmware/runner/dev_arc.c` |
| `0x1` | PORTSC.CCS | connected: a host is on the port | code | `PORTSC_CCS` in `firmware/runner/dev_arc.c` |
| `0x4` | PORTSC.PE | port enabled after SET_CONFIGURATION | code | `PORTSC_PE` in `firmware/runner/dev_arc.c` |
| `0x08000000` | PORTSC.HS | speed field reads high speed; decides bulk max packet 512 vs 64 | code | `PORTSC_HS` in `firmware/runner/dev_arc.c` |
| `0x100` | OTGSC.ID | 1 = B-device (peripheral); the firmware checks it before acting as a device | code | `OTGSC_ID` in `firmware/runner/dev_arc.c` |
| `0x200` | OTGSC.AVV | A-VBUS valid; the retail USB power sense reads this | code | `OTGSC_AVV` in `firmware/runner/dev_arc.c` |
| `0x400` | OTGSC.ASV | A-session valid | code | `OTGSC_ASV` in `firmware/runner/dev_arc.c` |
| `0x70006004 bit 0` | SER0 IER receive-data interrupt enable | 1 = raise IRQ 36 while RBR holds data; DLAB=1 makes this offset the divisor latch high byte | code | `(soc.serial_regs[1] & 0x01)` in `firmware/runner/dev_soc.c` |
| `0x7000600C bit 7` | SER0 LCR divisor latch access | 1 = offsets 0x00/0x04 address the baud divisor; a write of LCR with bit 7 clear means the line format is set | code | `if (reg == 3 && !(v & 0x80)) dock_guest_configured();` in `firmware/runner/dev_soc.c` |
| `0x70006008` | SER0 IIR interrupt identification | 0x04 = received data available; 0x01 = no interrupt pending | code | `? 0x04 : 0x01;` in `firmware/runner/dev_soc.c` |
| `0x70006014` | SER0 LSR line status | bit 0 DR (byte waiting); 0x60 = THRE|TEMT, the transmitter is always empty | code | `case 5: return 0x60 |` in `firmware/runner/dev_soc.c` |
| `0x70006018` | SER0 MSR modem status | 0xB0 = DCD|DSR|CTS held asserted (bits 7, 5, 4) | code | `case 6: return 0xb0;` in `firmware/runner/dev_soc.c` |
| `PMU 0x04 bit 0` | INT3 BATFULL | latched on the transition to a full cell; the guest reads INT3 0x04 clear-on-read on its PMU interrupt and the shared PMU INT pin asserts while any INT2/INT3/hold bit is pending (mask registers are not modeled) | code | `s5l.pmu[0x04] |= 0x01u;` in `firmware/runner/s5l8702.c` |
| `PMU 0x04 bit 1` | INT3 CHGHALT | latched when charging stops with external power present (MBCS2 HALT, state r); cleared on read and announced on the same PMU INT pin | code | `s5l.pmu[0x04] |= 0x02u;` in `firmware/runner/s5l8702.c` |
| `PMU 0x4b bits 0-2` | MBCS1 USB power | read: USBPRES|USBOK|bit2 (0x07) when external power is present, 0x00 when it is out; the guest cable predicate at 0x082dbe0c tests bit 2 before the status bar reads the charger pin | code | `static inline uint8_t pmu_mbcs1(int cable) { return cable ? 0x07u : 0x00u; }` in `firmware/runner/pmu_cable.h` |
| `PMU 0x12 bit 2` | OOCSTAT EXT2ON2 | read: 0xe1 base (ONKEY|SYSOK|BATOK|TMPOK) plus bit 2 when the cable is in; the guest power driver turns it into the USB insertion event | live | `return (uint8_t)(0xe1u | (cable ? 0x04u : 0u));` in `firmware/runner/pmu_cable.h` |
| `PMU 0x03 bit 4` | INT2 EXT2ON2R | the cable's edge latch, set at power-on with a cable and on a rising edge; read-through to the guest, cleared by the PMU's clear-on-read | live | `static inline uint8_t pmu_int2_edge(void) { return 0x10u; }` in `firmware/runner/pmu_cable.h` |
| `0x38700070` | DRQ across one READ SECTORS command | DRQ stays asserted between the sectors of one command and clears only when its count is exhausted | code | `optional DRQ (bit 3)` in `firmware/runner/s5l8702.c` |
| `0x2` | DSTS ENUMSPD full speed | bits 2:1 of DSTS hold the speed detected during the bus reset; 1 is full speed, which is the Classic port | code | `R_DSTS` in `firmware/runner/dev_dwc2.c` |
| `0x80000` | GOTGCTL BSESVLD | B-session valid: the core reports VBUS on the port; a driver reads it before it connects | code | `0x00080000u` in `firmware/runner/dev_dwc2.c` |
| `0x40` | GINTSTS bit 6 endpoint event | a level summary of the pending endpoint interrupts under DIEPMSK/DOEPMSK and DAINTMSK; the firmware's dispatch mask 0x5320e45f carries bit 6 and its handler tests and clears 0x40 before it reads the endpoint blocks | code | `GINT_EPEVT` in `firmware/runner/dev_dwc2.c` |
| `0x2` | DCTL soft disconnect | when the driver sets it the core drops off the bus and a host on the cable sees a disconnect and re-enumerates; the harness reads this bit instead of guessing from timers | code | `int dwc2_device_off_bus(void)` in `firmware/runner/dev_dwc2.c` |
| `GPIO group 11 PDAT bit 4` | charger status input | the charger's open-drain status at 0x3CF00164: low while the battery model is charging ('c'), high when full ('f'), external resting ('r') or on battery | code | `s5l.batt_state == 'c' ? 0u : (1u << 4)` in `firmware/runner/s5l8702.c` |
| `WHEEL_UNITS env, 8 units` | units per list row | the front end sets counts per UI item; retail defaults to 8 and the open firmware to 4 because its driver reads one count per detent; a value of 0 must not divide by zero | code | `read_env_u32("WHEEL_UNITS", 8u)` in `firmware/runner/s5l8702.c` |
| `WHEEL_STEP_US env, 4000 us` | packet spacing | the model inter-packet gap defaults to 4000 us with an 80000 us lift guard, matching the original few-millisecond finger feed rather than the UI frame rate | code | `g_wheel_step_us = 4000` in `firmware/runner/dev_soc.c` |
| `rtc_offset, 0x0a` | RTC offset applied to host UTC | the model stores host UTC plus the guest own offset, so a guest that treats the value as local time gets a shifted date; this is the clock defect the plan T0.13 fixes | code | `pmu.rtc_offset = utc_seconds(&tm)` in `firmware/runner/dev_i2c.c` |
| `0x3CC00010 bits 0x178` | UARTC UTRSTAT IRQ flags | RX_TOUT (bit 3), RX_INT (bit 4), TX_INT (bit 5), ERR_INT (bit 6), ABR_INT (bit 8); write-1-to-clear in UTRSTAT before URXH drain | code | `UARTC_UTRSTAT_IRQ_MASK` in `firmware/runner/uartc.h` |

## Interrupts

| Address | Name | Meaning | Grade | Evidence |
| --- | --- | --- | --- | --- |
| `20` | USB OTG interrupt | level-triggered controller IRQ raised from USBSTS/USBINTR and OTGSC bits | code | `intc_set_irq(IRQ_USB` in `firmware/runner/dev_arc.c` |
| `36` | SER0 receive interrupt | high bank bit 4; level, asserted while IER bit 0 is set and a received byte waits | code | `high bank, bit 4: the 30-pin connector's UART` in `firmware/runner/dev.h` |
| `8` | TIMER | 16-bit timer channels A-D share VIC0 line 8 | code | `#define IRQ_TIMER_ABCD` in `firmware/runner/s5l8702.c` |
| `29` | ATA | disk controller interrupt on VIC0 line 29 | code | `#define IRQ_ATA` in `firmware/runner/s5l8702.c` |
| `23` | WHEEL classic | S5L8702 clickwheel interrupt on VIC0 line 23 (+0x14 W1C ack bits 0..2, +0x18 packet) | code | `#define IRQ_WHEEL` in `firmware/runner/s5l8702.c` |
| `23` | click-wheel controller interrupt | the controller asserts it when a scan it started completes or a command it was sent has a packet to hand back; guest enable write 0x00800000 to 0x38E00010 from IRAM 0x22004E14, no VECTCNTL priority programmed | code | `#define IRQ_WHEEL` in `firmware/runner/s5l8702.c` |
| `3` | PMU interrupt output | PCF50635 INT output wired to EIC group 3 bit 3 (GPIO 123, level, active low), group g on line 6-g to VIC0 line 3 | code | `uint32_t r = 6u - g;` in `firmware/runner/s5l8702.c` |
| `18` | audio DSP interrupt (VIC0) | level: +0xA98 status and +0xA8C enable of the DSP at 0x38500000; the OS installs 0x0802EB20 on it, which halts the DSP and posts the job semaphore | code | `vic_raise(0, (int)IRQ_DSP,` in `firmware/runner/s5l8702.c` |
| `24` | UART0 interrupt (VIC0) | level-triggered serial port interrupt for the 30-pin accessory UART (ports 0..3 map to VIC0 lines 24..27) | code | `IRQ_UART0` in `firmware/runner/s5l8702.c` |

## NOR flash and identity offsets

| Address | Name | Meaning | Grade | Evidence |
| --- | --- | --- | --- | --- |
| `0x20004034` | FireWire GUID | 64-bit serial source; the 16 hex digits a USB iSerial is built from | code | `0x20004034` in `docs/handoff-archive-2026-12.md` |
| `0x4001fe00` | boot handoff block | `IsyS` structure carrying board, serial, GUID and model to the OS | code | `0x4001fe00` in `firmware/runner/machine.c` |
| `0x20000000` | NOR mirror | the flash readable at its boot address inside the guest | code | `NOR_MIRROR` in `firmware/runner/machine.c` |

## USB device behaviour

| Address | Name | Meaning | Grade | Evidence |
| --- | --- | --- | --- | --- |
| `0x05ac:0x1209` | device id | the Video's own id; the bridge presents the guest's descriptor unchanged when it names one | code | `(05ac:1209 for the Video)` in `firmware/runner/usb_bridge.c` |
| `0x05ac:0x1261` | device id | id the bridge writes over a template descriptor when the identity file names a Classic | code | `return 0x1261` in `firmware/runner/usb_bridge.c` |
| `ep 0x82` | bulk IN | guest's declared mass-storage data-in; the bridge remaps it onto a UDC slot musb exposes | code | `like 0x82 (EP2 IN)` in `firmware/runner/usb_bridge.c` |
| `ep 0x01` | bulk OUT | guest's declared mass-storage data-out; remapped with 0x82 and tested | code | `Bulk OUT 0x01` in `firmware/poc/tests/test-usb-remap.c` |
| `ep 0x81` | audio streaming IN | second configuration, alt 1; reserved so the HID pipe (0x82) is never remapped onto it | code | `audio streaming endpoint 0x81 lives in alt 1` in `firmware/runner/usb_bridge.c` |
| `EP0 SETUP` | control stage | 8-byte setup packet, then data, then status; prime and complete per transfer | code | `SETUPSTAT` in `firmware/runner/dev_arc.c` |
| `ctx+0x90` | USB context setup packet | 8-byte setup request at usb_context+0x90: bmRequestType, bRequest, wValue, wIndex and wLength; the vendor read and the no-data dispatch read it there | code | `USB_OFF_SETUP` in `tools/classic-hwprobe/main.c` |
| `ctx+0xb4` | EP0 control buffer pointer | usb_context+0xb4 holds the buffer pointer the vendor read fills for an IN data stage | code | `USB_OFF_EP0BUF` in `tools/classic-hwprobe/main.c` |
| `SET_CONFIGURATION 1` | MSC configuration | configuration 1 is the mass-storage function; declining it keeps the port off disk mode while configuration 2 and EP0 stay live | code | `HWPROBE_CTL_CHARGE_ONLY` in `tools/classic-hwprobe/main.c` |
| `vendor 0xD0-0xD4` | probe requests | EP0 vendor requests the extension answers; the range is above Apple's own 0x40 and stalls when the extension is not loaded | code | `HWPROBE_REQ_PING` in `tools/classic-hwprobe/hwprobe_proto.h` |
| `05ac:1261 configs` | two USB configurations | configuration 1 is one mass-storage interface (08/06/50); configuration 2 is "iPod USB Interface" with audio control, audio streaming and HID | live | `iPod USB Interface` in `docs/CLASSIC-HWPROBE.md` |
| `vendor 0x40` | Apple vendor read | EP0 IN, wValue 0x02, wIndex = 4 KiB chunk; forwarded to the guest and logged (OUT 0x40 is the charging request, answered by the bridge) | code | `apple: vendor read wValue` in `firmware/runner/usb_bridge.c` |
| `EVPD 0xC0` | Checkpoint page directory | lists the Checkpoint pages (each >= 0xC2); podium-msc serves it, the bridge path logs the guest's | code | `Page 0xC0 lists supported checkpoint page codes` in `firmware/poc/podium-msc.c` |
| `EVPD 0xC2+` | Checkpoint pages | SysInfoExtended XML in 248-byte pages from 0xC2, at most 62 (0xE9 is the 40th) | code | `>= 0xC2 (up to 62 pages)` in `firmware/poc/podium-msc.c` |
| `05ac:1245` | Classic recovery mode | iPod Recovery; bcdDevice 0.01; 64-byte endpoint 0; high speed | live | `05ac:1245` in `docs/CLASSIC-6G.md` |
| `0xFE/1/2` | DFU interface | application specific / DFU / mode 2, no endpoints | live | `0xFE/1/2` in `docs/CLASSIC-6G.md` |
| `0x03` | DFU functional descriptor | bmAttributes 0x03; wDetachTimeout 10 ms; wTransferSize 2048; bcdDFUVersion 1.00 | live | `wTransferSize 2048` in `docs/CLASSIC-6G.md` |
| `0x9e3b27` | device descriptor template | 18 bytes the guest's stack patches at run time: bcdUSB 0x0200, class 0/0/0, 64-byte control packets, vendor 0x05ac | code | `0x9e3b27` in `firmware/runner/usb_classic.c` |
| `0x9680c` | product id table | the guest's own product-id table names 0x1261 among 0x1202..0x1290; that is the Classic's id, not the template's placeholder 0x1200 | code | `0x9680c` in `firmware/runner/usb_classic.c` |
| `0xa1d590` | mass-storage interface template | 09 04 00 00 02 08 06 50 00: interface 0, alternate 0, two endpoints, class 8 subclass 6 protocol 0x50 | code | `0xa1d590` in `firmware/runner/usb_classic.c` |
| `0xa1d596` | bulk pair | the template's two endpoints: 0x83 IN and 0x02 OUT, bulk, packet size left 0 and filled at run time (512 on this core) | code | `EP_BULK_IN` in `firmware/runner/usb_classic.c` |
| `block 512` | one LUN of 711,336 blocks | READ CAPACITY answers last LBA 711,335 and 512-byte blocks, the drive's own logical sector size, so a host LBA is the same LBA the guest's ATA driver uses | code | `usb_classic_block_bytes` in `firmware/runner/usb_classic.c` |
| `config byte 7` | self-powered, 500 mA | the Classic body's config template carries bmAttributes 0xc0 and MaxPower 0xfa (500 mA); its wTotalLength and interface count are zero there and filled at run time | code | `0xc0 and 0xfa` in `firmware/runner/usb_classic.c` |
| `0x38400000` | the guest's own USB 2.0 OTG core (DWC2), served in the host-buildable Classic machine | the Classic machine answers the whole 0x38400000 window from the same core the player's runner uses, and carries the same mass-storage function over its own disk hooks, so a host walking it sees 05ac:1261, one 8/6/0x50 interface and one LUN whose block 23381 is the volume's FAT32 boot sector | code | `dwc2_reset();` in `firmware/runner/s5l8702.c` |
| `0x810-0x81c` | device interrupt block | DIEPMSK, DOEPMSK, DAINT and DAINTMSK sit at 0x810/0x814/0x818/0x81C on this core family; a model that places them at the textbook DWC2 offsets hands the guest a zero and its handler never finds the endpoint behind an interrupt | code | `R_DIEPMSK` in `firmware/runner/dev_dwc2.c` |
| `DCTL bit 1` | soft disconnect | bit 1 of DCTL detaches the device from the bus (the driver writes 0x2 to detach and 0x0 to connect); treating bit 0 as the disconnect bit makes the guest's connect look like a detach | code | `SFTDISCONNECT` in `firmware/runner/dev_dwc2.c` |
| `0x00/0x08/0x10/0x14` | endpoint register file | per-endpoint registers are addressed by offset, so their slots are 0x00 CTL, 0x08 INT, 0x10 TSIZ and 0x14 DMA; packing them as consecutive fields puts INT, TSIZ and DMA where the driver never reads them | code | `endpoint register file is indexed by offset` in `firmware/runner/dev_dwc2.c` |
| `PMU 0x12 bit 2` | cable report | the guest learns the cable is in from OOCSTAT EXTON2 (USB Vbus, high when present): pmu_read_inputs_ooc() turns that bit into usb_insert_int(), and with it clear the stack is never started | code | `OOCSTAT (0x12) EXTON2` in `firmware/runner/s5l8702.c` |
| `0xB00/0x900 EPENA` | a setup is not an endpoint transfer | the core accepts a SETUP for endpoint 0 whether or not the endpoint is enabled and writes it to the buffer DOEPDMA names, so a driver that shuts ep0 down between transfers still receives its next setup | code | `if (psts != PKTSTS_SETUP && !(d.oep[ep][EPI_CTL] & EPCTL_EPENA))` in `firmware/runner/dev_dwc2.c` |
| `0x900 bit 21` | the control endpoint's halt | STALL is how the stack refuses a request, and the host reads it as an answer; the next SETUP clears it on endpoint 0, or every later request would be answered with the previous refusal | code | `d.iep[0][EPI_CTL] &= ~(EPCTL_EPENA | (1u << 21));` in `firmware/runner/dev_dwc2.c` |
| `0x014 bits 18/19/4` | interrupt summary | IEPINT, OEPINT and RXFLVL are level conditions derived from the endpoint interrupts under DIEPMSK/DOEPMSK/DAINTMSK, and the same view drives the IRQ line; a latched summary bit keeps the line asserted after the guest acknowledges the endpoint and its handler then spins for ever | code | `static uint32_t gintsts_value(void)` in `firmware/runner/dev_dwc2.c` |
| `0x900 EPENA write` | the core fetches the buffer when the endpoint is enabled | the DMA read of the buffer DIEPDMA/DOEPDMA names happens on the EPENA write, after the control word is stored: reading it before the store sees a disabled endpoint and never fetches the packet | code | `if (which == EP_CTL && (val & EPCTL_EPENA))` in `firmware/runner/dev_dwc2.c` |
| `0x050 bits 29:26` | dedicated transmit FIFOs | GHWCFG4 bit 25 says the core has dedicated transmit FIFOs and bits 29:26 count them; the driver divides its FIFO memory into them and takes the quotient for its IN endpoints, so a count of zero leaves every IN endpoint unconfigured, the class driver's endpoint request fails and it disables itself. The target's own plan (0x360 receive, 0x40 non-periodic, 3 x 0x180 in 0x820 words) leaves three | code | `d.core[0x50 / 4] = 0x0e000000u;` in `firmware/runner/dev_dwc2.c` |
| `0x930/0x920 DIEPTSIZ/DIEPCTL` | an IN transfer ends when the host takes its last byte | the core subtracts the bytes the host's IN token took from DIEPTSIZ, and at zero it raises XFERCOMP and disables the endpoint; a core that only fills the transmit FIFO leaves the guest's driver waiting for a completion that never comes, so the command is executed and its answer never announced | code | `left = left > n ? left - n : 0;` in `firmware/runner/dev_dwc2.c` |
| `0x920 EPENA` | an empty transfer completes at once | a transfer of zero bytes needs nothing on the bus, so the core completes it as soon as the endpoint is enabled; without that a device that queued an empty reply waits for ever and the status block behind it never goes out | code | `there are no bytes to fetch` in `firmware/runner/dev_dwc2.c` |
| `0xB00 OUT token` | an OUT token to an unarmed endpoint is NAKed | the host keeps its packet and offers it again; a core that queues it into the receive FIFO instead hides it from a DMA-mode driver that never reads that FIFO, and the command is silently lost | code | `if (dma_enabled() && !(d.oep[ep][EPI_CTL] & EPCTL_EPENA))` in `firmware/runner/dev_dwc2.c` |
| `0x900/0xb00 bit 31` | endpoint enable ownership | EPENA stays as the driver wrote it; a completed setup does not clear it, because this firmware scans EPCTL.EPENA to find the endpoint with work | code | `EPENA is the driver's bit` in `firmware/runner/dev_dwc2.c` |
| `0xB14 DOEPDMA + bytes taken` | where a setup packet lands | the core writes each OUT packet, a setup included, at DOEPDMA plus the bytes this arming already took, and takes them off XFERSIZE. The open firmware reads the setup at the buffer it armed; retail arms DOEPTSIZ0 0x60080040 (0x080e4d74), takes 0x40 - XFERSIZE as the bytes received (0x08076964) and reads base + received - 8 (0x080fc954), so one setup is at the base for both. An earlier rule of base + 0x30 only fitted a model that set XFERSIZE to 8 instead of decrementing it; the open firmware then read zeroes, answered GET_DESCRIPTOR with 2 bytes and faulted at 0xeadaead8 | code | `at = d.oep[ep][EPI_DMA] + d.out_off[ep];` in `firmware/runner/dev_dwc2.c` |
| `0xB00/0x900 EPENA` | packet the endpoint cannot take | is answered with a NAK instead of being parked in the receive FIFO when GAHBCFG.DMAEN is on, because a driver using the core's internal DMA never reads GRXSTSP: a parked packet raises RXFLVL for ever and the stack spins clearing a bit its own queue re-raises (measured as repeated `wr 0x014 <- 0x10`) | code | `if (dma_enabled() && psts != PKTSTS_SETUP)` in `firmware/runner/dev_dwc2.c` |
| `DOEPTSIZ bits 18:0 / 28:19` | transfer size and packet count fall as packets land | XFERSIZE (bits 18:0) is the bytes the transfer has left and PKTCNT (bits 28:19) the packets, and the core subtracts each arriving OUT packet from both; a size that keeps the value the driver armed makes a completed command block read as incomplete and the driver waits for data that will never come. Measured on the retail stack: DOEPTSIZ2 assigned rather than decremented left 0x2000001f after a 31-byte block, and the guest re-armed the OUT endpoint instead of answering | code | `if (!xfer && psts != PKTSTS_SETUP)` in `firmware/runner/dev_dwc2.c` |
| `0xB00/0x900 EPENA` | endpoint enable belongs to the driver | a completed OUT transfer does not clear EPCTL.EPENA: the core reports the completion in DOEPINT and the driver re-arms or disables the endpoint itself. A model that clears it tells the driver its endpoint was shut, and this stack then stops asking for the next packet | code | `EPENA is the driver's bit and a completed OUT transfer does not touch it` in `firmware/runner/dev_dwc2.c` |
| `DOEPTSIZ bits 18:0` | enabled endpoint with no room answers NAK | an enabled OUT endpoint whose transfer has no bytes left NAKs another data packet instead of writing it into the same buffer; without the check one completed transfer keeps swallowing command blocks the driver never asked for (measured: 58 copies into 0x0bef4960 in a 900 M run) | code | `if (psts != PKTSTS_SETUP && len && !(d.oep[ep][EPI_TSIZ] & 0x7ffffu))` in `firmware/runner/dev_dwc2.c` |
| `0x08156358` | the guest's command block parser | the only `USBC` signature literal in the retail body sits at 0x08156358 and is read at 0x08156190, in the parser at 0x08156174 that the blocking mass-storage loop at 0x081565f4 calls with a 31-byte buffer; the wrapper in front of it (0x0815615c) returns at once when its object pointer in r0 is null, and the table slot naming the wrapper is 0x0898f9d8. Decoded with tools/arm-disasm | code | `tools/arm-disasm 0x0815615c 0x08156164` in `firmware/poc/tests/test-arm-disasm.sh` |
| `GPIO group 12 PDAT bit 3` | USB-inserted input | the retail power path's USB-inserted input at 0x3CF00184: high while the live cable (pmu_vbus) is in, low when it is out | code | `if (o == 0x184u / 4u)` in `firmware/runner/s5l8702.c` |
| `presented LBA 0` | Classic USB disk origin | the 2.0.5 OS presents over USB the 4096-byte blocks from the end of the firmware partition to the end of the disk; a Mac lists a real Classic as FDisk_partition_scheme, so the view puts a one-entry partition table in that first block | code | `presents the blocks from the end of the` in `firmware/poc/podium-drive` |
| `presented LBA 0 WRITE(10)` | restart after USB | a host write to presented block 0 while it held the bare FAT32 boot sector ended in the OS's software reset (0x0835E934) after the cable left; the same unchanged write to a partition table there, or to the volume's boot sector behind it, did not | code | `OS's own software reset (0x0835E934)` in `firmware/poc/podium-drive` |

## SCSI commands the firmware answers

| Address | Name | Meaning | Grade | Evidence |
| --- | --- | --- | --- | --- |
| `op 0x00` | TEST UNIT READY | first command after a reset; a stale pre-reset CSW answering it loops macOS in resets, so the ARC model drops it | code | `TEST UNIT READY got a CSW with the` in `firmware/runner/dev_arc.c` |
| `op 0x12` | INQUIRY | standard 36-byte answer (vendor/product from the identity) plus EVPD 0x00/0x80/0x83/0xC0/0xC2+ | code | `handle_inquiry(ctx, lun, cdb` in `firmware/poc/podium-msc.c` |
| `op 0x1A` | MODE SENSE(6) | page 8 is refused by the guest; the bridge forwards the host's halt clear so the CSW follows the stall | code | `MODE SENSE page 8 on every Linux mount` in `firmware/runner/usb_bridge.c` |
| `op 0x1B` | START STOP UNIT | LoEj with Start=0 syncs and ejects the LUN and reports the eject to podium-usbd | code | `ejected by host` in `firmware/poc/podium-msc.c` |
| `op 0x28` | READ(10) | up to 256 blocks per CBW = 2048 guest 64-byte TDs; the ARC model walks 4096 and coalesces 512-byte packets | code | `A host READ(10) of 256 blocks is 131072 bytes.` in `firmware/runner/dev_arc.c` |
| `op 0x2A` | WRITE(10) | one host OUT transfer spans several packets; the bridge reads the whole CBW length or a short read stalls the guest | code | `WRITE(10) with 8 blocks is 4096 bytes` in `firmware/runner/usb_bridge.c` |
| `VIC0 line 16` | PL080 DMA controller completion (unit 0) | the controller raises this line when a channel finishes: dma_run sets INTTCSTATUS and calls vic_raise(c, 0, which == 0 ? 16 : 17), so unit 1 is 17 | code | `vic_raise(0, which ? IRQ_DMAC1 : IRQ_DMAC0, 1);` in `firmware/runner/s5l8702.c` |
| `0x38900000` | display pipeline layer 0 geometry | the retail boot describes layer 0 as 320x240 and enables the pipeline with six words and no buffer address: +0x20c=2, +0x210=0x00010110, +0x214=0x013F00EF, +0x208=0, +0x004=1 and +0x000=1; vPod keeps the block as a register file only | code | `s5l.disp_reg[0x214 / 4] = 0x013f00efu;` in `firmware/runner/s5l8702.c` |

## Dock connector contacts

| Address | Name | Meaning | Grade | Evidence |
| --- | --- | --- | --- | --- |
| `contact L3` | FireWire power | asserted it makes the retail firmware treat the cable as FireWire; held high (never asserted) | code | `L3 is the FireWire power input.` in `firmware/runner/dev_i2c.c` |
| `contact L4` | USB host detect | high while a USB host is attached; the bridge holds it while it owns the port | code | `the bridge holds it while it owns the port, and only then` in `firmware/runner/dev_i2c.c` |
| `contact L5` | USB power sense | active-low power present; the retail USBPowerSense task (0x284a54) reads pin 101 | code | `The retail firmware's USBPowerSense task` in `firmware/runner/dev_i2c.c` |

## Linux interfaces on the player

| Address | Name | Meaning | Grade | Evidence |
| --- | --- | --- | --- | --- |
| `/sys/class/udc/usbip-vudc.0` | virtual UDC | the interface USB/IP exports the gadget through | code | `usbip-vudc.0` in `docs/handoff-archive-2026-12.md` |
| `usbipd tcp 3240` | export daemon | the player's own usbipd; usb-matrix probes it on 3240 (no passing row in USB-MEASUREMENTS yet) | code | `usbipd not answering on` in `tools/usb-matrix` |
| `/sys/devices/platform/vhci_hcd.0/attach` | attach switch | root-only sysfs write behind `usbip attach`, which usb-matrix runs on the player | code | `usbip attach -r` in `tools/usb-matrix` |
| `/run/podium/uart-path` | dock UART host link | first line names a PTY, file or Unix socket that carries SER0's bytes; retried every 2 s; absent = the built-in FM remote answers | code | `f = fopen("/run/podium/uart-path", "re");` in `firmware/runner/dev_soc.c` |
| `0x4400000` | Y2 LOGO partition | native EMMC_USER start of the 0x300000-byte picture store LK reads before the kernel; packages write logo.bin here | code | `LOGO_START = 0x4400000` in `firmware/make-flash-package.py` |
| `/sbin/y2-offline-charge` | offline charging display | initramfs PID1 runs this before switch_root; Iridium replaces it with the Classic Charging screen | code | `Classic Charging / Charged / Connect to Power` in `firmware/poc/iridium-offline-charge.c` |

## Adding to this map

1. Find the fact in a file in this tree (source or design document).
2. Add one tab-separated row to `hardware/ipod-map.tsv`, quoting the literal
   text that proves it.
3. `tools/hwmap check` must pass; `tools/hwmap doc` regenerates this page.
4. If the work was measured on the player, say `live`, not `code`.
