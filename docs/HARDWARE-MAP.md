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

## Memory-mapped registers

| Address | Name | Meaning | Grade | Evidence |
| --- | --- | --- | --- | --- |
| `0x00000000` | boot ROM | 64 KiB mirrored ROM; holds the DFU entry at Menu+Select | doc | `0x00000000` in `docs/CLASSIC-6G.md` |
| `0x08000000` | DRAM | 64 MiB of mobile DDR; the ceiling the layer must lift | doc | `0x08000000` in `docs/SYSTEM-MODEL.md` |
| `0x20000000` | NOR flash window | 1 MiB NOR, mirrored; SysCfg, IMG1/IMG2 and disk mode | doc | `0x20000000` in `docs/SYSTEM-MODEL.md` |
| `0x22000000` | internal SRAM | kernel state, thunks and audio mailboxes | doc | `0x22000000` in `docs/SYSTEM-MODEL.md` |
| `0x38000000` | peripheral window | 128 MiB SoC register window | doc | `0x38000000` in `docs/CLASSIC-6G.md` |
| `0x38200000` | LCD controller | panel controller registers | doc | `0x38200000` in `docs/SYSTEM-MODEL.md` |
| `0x38400000` | I2S | DMA-fed audio FIFO to the codec | doc | `0x38400000` in `docs/SYSTEM-MODEL.md` |
| `0x38900000` | video compositor | layer descriptors in DRAM, panel push (Classic SoC; the 5.5G guest draws through the BCM2722 instead, docs/RENDERING-PATHS.md) | doc | `0x38900000` in `docs/SYSTEM-MODEL.md` |
| `0x38C00000` | AES engine | AES-128-CBC for IMG1 firmware containers, family GID key | doc | `0x38C00000` in `docs/CLASSIC-6G.md` |
| `0x3C000000` | interrupt controller | SoC IRQ controller | doc | `0x3C000000` in `docs/SYSTEM-MODEL.md` |
| `0x3C100000` | RNG | random number generator | doc | `0x3C100000` in `docs/SYSTEM-MODEL.md` |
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
| `0x38E00000` | VIC0 | PL192 interrupt controller, lines 0-31; timers 8 and 7, ATA 29, DMAC0 16, DMAC1 17 | code | `0x38E00000u` in `firmware/runner/classic.c` |
| `0x38E01000` | VIC1 | second PL192, daisy-chained into VIC0 line 31 | code | `0x38E01000u` in `firmware/runner/classic.c` |
| `0x3C700000` | timers | 8 channels at 0x20 stride, CON/CMD/DATA0/DATA1/PRE/CNT, TSTAT at +0x118 | code | `0x3C700000u` in `firmware/runner/classic.c` |
| `0x3C600000` | I2C0 | IICCON/IICSTAT/IICADD/IICDS, byte ready in IICCON bit 4 | code | `0x3C600000u` in `firmware/runner/classic.c` |
| `0x38700000` | ATA | CE-ATA host: control at +0x00 (bit 0 enable, bit 1 clocked down), soft reset +0x0C, IRQ latch +0x10 (write one to clear), mask +0x14, config +0x18, task file at +0x54, command at +0x70, READY +0x78, IRQ 29; 4096-byte logical sectors | code | `0x38700000u` in `firmware/runner/classic.c` |
| `0x38200000` | PL080 DMAC0 | channels at +0x100 + 0x20, terminal count at +0x04, IRQ 16 | code | `0x38200000u` in `firmware/runner/classic.c` |
| `0x38E00F00` | VIC0 source number and acknowledge | the register at +0xF00 returns the number of the source being serviced, which the IRQ dispatcher shifts into a bit mask and indexes a table with, and a write to it acknowledges that source | code | `vic_current_source(` in `firmware/runner/classic.c` |
| `0x38E01F00` | VIC1 vector address | the same register in the second controller, 0x1000 above VIC0's; the boot code's handler references both | code | `case 0xF00:` in `firmware/runner/classic.c` |
| `0x38E02000` | interrupt-pending block behind the two VIC pages | write-1-to-clear of a serviced source: +0x08 retires VIC0 sources, +0x0C VIC1; the IRQ dispatcher writes 1<<source there after servicing it | code | `0x38E02000u` in `firmware/runner/classic.c` |
| `0x38100000` | memory interface unit | config word at +0x00, read-modify-written with bits [2:0] set to 1, 3 or 5 while every other bit is preserved | code | `0x38100000u` in `firmware/runner/classic.c` |
| `0x38500000` | clock divider | divider written at +0x1000 just before the GPIO pins that select the same clock | code | `0x38500000u` in `firmware/runner/classic.c` |
| `0x3C200000` | click-wheel controller | scan handshake: +0x14 bit 0 starts a scan and the controller clears it, +0x0C bit 0 is the result ready, +0x0C bit 3 answers a command written to +0x04 bit 0, +0x18 is the position | code | `The scan handshake the driver waits on` in `firmware/runner/classic.c` |
| `0x3CC00000` | serial port | control, config, interrupt, divisor and FIFO registers the boot programs | code | `0x3CC00000u` in `firmware/runner/classic.c` |
| `0x39A00000` | external interrupt controller (SYSALV) | status words read by the boot at +0x8c, +0x98, +0xac, +0xcc and +0xec | code | `0x39A00000u` in `firmware/runner/classic.c` |
| `0x3C700100` | timer channel 8 control | ninth timer channel: the tick dispatcher builds each control address as 0x3c700020 + n*0x20, and its last iteration is 0x3c700100 | code | `0x3c700100` in `firmware/runner/classic.c` |
| `0x38300000` | LCD controller classic | S5L8702 TFT port: +0x04 WCMD, +0x1C STATUS (bit 1 ready, bit 4 busy), +0x40..+0x5C WDATA FIFO, +0x70 FR_GO | code | `#define LCD_BASE` in `firmware/runner/s5l8702.c` |
| `0x3C7000B4` | TimerE TECNT | 1 MHz microsecond counter (+0xB4 in 0x3C700000) polled for delays | code | `1 MHz` in `firmware/runner/s5l8702.c` |
| `0x3CA00000` | I2S0 classic | S5L8702 I2S audio TX interface (+0x10 FIFO, +0x40 CLKDIV) fed via PL080 DMAC0 | code | `#define I2S0_BASE` in `firmware/runner/s5l8702.c` |
| `0x08B3C000` | RepriseOS CFW base | relocated CFW payload tail: the body carries it appended after the stock OS image and the loader places it here, above the OS BSS end 0x08b3b1b0 | code | `0x08b3c000u` in `firmware/runner/classic.c` |
| `0x38900000` | DISP composer classic | S5L8702 5-layer display pipeline (+0x08 enable, +0x58 layer descriptors, +0x214 geometry) | code | `#define DISP_BASE` in `firmware/runner/s5l8702.c` |
| `0x3C300000` | SPI0 bootflash controller | S5L8702 SPI0 NOR flash controller (+0x08 status ready bits 0x3E00, +0x10 RXDATA, +0x20 TXDATA) | code | `#define SPI0_BASE` in `firmware/runner/s5l8702.c` |
| `0x3CE00000` | SPI1 controller | S5L8702 SPI port 1 (+0x08 status 0x3E00) | code | `#define SPI1_BASE` in `firmware/runner/s5l8702.c` |
| `0x3D200000` | SPI2 controller | S5L8702 SPI port 2 (+0x08 status 0x3E00) | code | `#define SPI2_BASE` in `firmware/runner/s5l8702.c` |
| `0x3C800000` | Watchdog / reset classic | S5L8702 watchdog/reset register (+0x00 bit 20 triggers reboot) | code | `#define WDT_BASE` in `firmware/runner/s5l8702.c` |
| `0x38400000` | USB OTG DWC2 classic | S5L8702 Synopsys DWC2 OTG controller (+0x10 GRSTCTL bit 31 AHB idle) | code | `#define USB_OTG_BASE` in `firmware/runner/s5l8702.c` |
| `0x3CF00144` | GPIO hold switch classic | S5L8702 PDAT10 bit 6 (+0x144) active-high hold switch state and PDAT14 bit 7 (+0x1C4) | code | `s5l8702_set_hold` in `firmware/runner/s5l8702.c` |
| `0x38300000` | LCD panel command port | command byte at +0x04, parameters and pixels at +0x40..+0x5C; 0x2A/0x2B set the window from big-endian byte pairs, 0x2C starts a memory write, 0x28/0x29 display off/on; 320x240 RGB565, one pixel per 16-bit access | code | `case 0x2cu:` in `firmware/runner/classic.c` |
| `0x38300000+0x1C` | LCD status | idle status reads 0x0106, so the write-FIFO busy bit (4) is clear and the guest can send; +0x8C bits 1:0 read zero | code | `panel: status reads 0x0106 (idle, write FIFO clear)` in `firmware/runner/classic.c` |
| `0x38700000` | ATA controller registers | control at +0x00 (bit 0 enable, bit 1 clocked down), soft reset +0x0C, IRQ latch +0x10 (write one to clear), mask +0x14, config +0x18, DMA count +0x34, buffer start +0x3C, device registers from +0x54 | code | `ATA controller register offsets` in `firmware/runner/classic.c` |
| `0x38700000` | disk logical sector | the Classic's disk addresses 4096-byte logical sectors: the image's FAT32 volume starts at LBA 23381 x 4096 = byte 95,768,576 | code | `LBA 23381 x 4 KiB is the FAT32 boot sector` in `firmware/runner/classic.c` |
| `0x3C600000` | render/engine block | written and polled from 0x083621b4/0x083621dc by the tick handler; VIC0 line 18 is enabled by no image here, so the block is driven by the timer tick rather than its own interrupt | code | `0x083621b4` in `tools/test-vpod-classic.sh` |
| `0x3C600000 +0x00` | IICCON reset value | the boot ROM leaves 0x184 (CK_REG 4, ACK_GEN, byte interrupt enabled) and the retail driver only read-modify-writes the register, so a model must carry the inherited value for the driver's own writes to land on top of it | code | `iiccon = 0x184` in `firmware/runner/classic.c` |
| `VIC0 line 21` | I2C0 interrupt | raised while IICCON[13:8] and IICSTAT2[13:8] are both set; START and STOP are sources too, so a driver that waits for the STOP interrupt wakes | code | `vic_raise(c, 0, 21)` in `firmware/runner/classic.c` |
| `0x3C600000 +0x00 bit 4` | I2C0 byte completion | a byte completes on the next machine tick, not on the start write: the retail drivers start the next byte before retiring the previous interrupt, so an instant completion is wiped by their own acknowledge | code | `c->i2c_armed = 1;` in `firmware/runner/classic.c` |

## Register bits that change behaviour

| Address | Name | Meaning | Grade | Evidence |
| --- | --- | --- | --- | --- |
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

## Interrupts

| Address | Name | Meaning | Grade | Evidence |
| --- | --- | --- | --- | --- |
| `20` | USB OTG interrupt | level-triggered controller IRQ raised from USBSTS/USBINTR and OTGSC bits | code | `intc_set_irq(IRQ_USB` in `firmware/runner/dev_arc.c` |
| `36` | SER0 receive interrupt | high bank bit 4; level, asserted while IER bit 0 is set and a received byte waits | code | `high bank, bit 4: the 30-pin connector's UART` in `firmware/runner/dev.h` |
| `8` | TIMER | 16-bit timer channels A-D share VIC0 line 8 | code | `(1u << 8) | (1u << 7)` in `firmware/runner/classic.c` |
| `29` | ATA | disk controller interrupt on VIC0 line 29 | code | `vic_raise(c, 0, 29)` in `firmware/runner/classic.c` |
| `23` | WHEEL classic | S5L8702 clickwheel interrupt on VIC0 line 23 (+0x14 W1C ack bits 0..2, +0x18 packet) | code | `#define IRQ_WHEEL` in `firmware/runner/s5l8702.c` |
| `23` | click-wheel controller interrupt | the controller asserts it when a scan it started completes or a command it was sent has a packet to hand back; guest enable write 0x00800000 to 0x38E00010 from IRAM 0x22004E14, no VECTCNTL priority programmed | code | `vic_raise(&m, 0, WHEEL_IRQ)` in `firmware/runner/classic.c` |

## NOR flash and identity offsets

| Address | Name | Meaning | Grade | Evidence |
| --- | --- | --- | --- | --- |
| `0x20004034` | FireWire GUID | 64-bit serial source; the 16 hex digits a USB iSerial is built from | code | `0x20004034` in `AGENTS.md` |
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

## SCSI commands the firmware answers

| Address | Name | Meaning | Grade | Evidence |
| --- | --- | --- | --- | --- |
| `op 0x00` | TEST UNIT READY | first command after a reset; a stale pre-reset CSW answering it loops macOS in resets, so the ARC model drops it | code | `TEST UNIT READY got a CSW with the` in `firmware/runner/dev_arc.c` |
| `op 0x12` | INQUIRY | standard 36-byte answer (vendor/product from the identity) plus EVPD 0x00/0x80/0x83/0xC0/0xC2+ | code | `handle_inquiry(ctx, lun, cdb` in `firmware/poc/podium-msc.c` |
| `op 0x1A` | MODE SENSE(6) | page 8 is refused by the guest; the bridge forwards the host's halt clear so the CSW follows the stall | code | `MODE SENSE page 8 on every Linux mount` in `firmware/runner/usb_bridge.c` |
| `op 0x1B` | START STOP UNIT | LoEj with Start=0 syncs and ejects the LUN and reports the eject to podium-usbd | code | `ejected by host` in `firmware/poc/podium-msc.c` |
| `op 0x28` | READ(10) | up to 256 blocks per CBW = 2048 guest 64-byte TDs; the ARC model walks 4096 and coalesces 512-byte packets | code | `A host READ(10) of 256 blocks is 131072 bytes.` in `firmware/runner/dev_arc.c` |
| `op 0x2A` | WRITE(10) | one host OUT transfer spans several packets; the bridge reads the whole CBW length or a short read stalls the guest | code | `WRITE(10) with 8 blocks is 4096 bytes` in `firmware/runner/usb_bridge.c` |

## Dock connector contacts

| Address | Name | Meaning | Grade | Evidence |
| --- | --- | --- | --- | --- |
| `contact L3` | FireWire power | asserted it makes the retail firmware treat the cable as FireWire; held high (never asserted) | code | `L3 is the FireWire power input.` in `firmware/runner/dev_i2c.c` |
| `contact L4` | USB host detect | high while a USB host is attached; the bridge holds it while it owns the port | code | `the bridge holds it while it owns the port, and only then` in `firmware/runner/dev_i2c.c` |
| `contact L5` | USB power sense | active-low power present; the retail USBPowerSense task (0x284a54) reads pin 101 | code | `The retail firmware's USBPowerSense task` in `firmware/runner/dev_i2c.c` |

## Linux interfaces on the player

| Address | Name | Meaning | Grade | Evidence |
| --- | --- | --- | --- | --- |
| `/sys/class/udc/usbip-vudc.0` | virtual UDC | the interface USB/IP exports the gadget through | code | `usbip-vudc.0` in `AGENTS.md` |
| `usbipd tcp 3240` | export daemon | the player's own usbipd; usb-matrix probes it on 3240 (no passing row in USB-MEASUREMENTS yet) | code | `usbipd not answering on` in `tools/usb-matrix` |
| `/sys/devices/platform/vhci_hcd.0/attach` | attach switch | root-only sysfs write behind `usbip attach`, which usb-matrix runs on the player | code | `usbip attach -r` in `tools/usb-matrix` |
| `/run/podium/uart-path` | dock UART host link | first line names a PTY, file or Unix socket that carries SER0's bytes; retried every 2 s; absent = the built-in FM remote answers | code | `f = fopen("/run/podium/uart-path", "re");` in `firmware/runner/dev_soc.c` |

## Adding to this map

1. Find the fact in a file in this tree (source or design document).
2. Add one tab-separated row to `hardware/ipod-map.tsv`, quoting the literal
   text that proves it.
3. `tools/hwmap check` must pass; `tools/hwmap doc` regenerates this page.
4. If the work was measured on the player, say `live`, not `code`.
