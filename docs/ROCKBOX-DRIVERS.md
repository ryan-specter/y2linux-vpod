# Rockbox drivers: the 5G and 6G hardware model

This page maps what Rockbox asks the hardware to do on the iPod Video (5G/5.5G)
and the iPod Classic (6G), and where the vPod machine answers each call.
Rockbox is the readable reference here: its drivers are small and commented,
and the stock firmware makes the same calls at the same addresses. The map is a
checklist for the HAL, not a port plan.

Rockbox paths are relative to the rockbox/rockbox tree (a checkout lives in
`firmware/.cache/rockbox-src`; it is a cache, not tracked). Status words:

- **live** — seen working on the player.
- **code** — implemented and tested, but not part of a live 6G boot path yet.
- **gap** — not implemented.

## 1. Two machines and three products

| | Video 5G / 5.5G | Classic 6G | Nano 3G |
| --- | --- | --- | --- |
| SoC and core | PP5022, two ARM7TDMI (CPU + COP) | S5L8702, ARM926EJ-S (ARMv5TE) | S5L8702 |
| RAM | 32 MiB (30 GB) or 64 MiB | 64 MiB | 32 MiB? model takes a setting |
| Click wheel | OPTO at `0x7000C140`, `DEV_OPTO` gate | `WHEELRX` at `0x3C200000 + 0x18`, IRQ 23 | same controller |
| Display | BCM2722 at `0x30000000` | LCD port at `0x38300000` | own panel driver |
| Audio codec | WM8758, I2C address `0x1A` | CS42L55, I2C address `0x94` | WM codec (`wmcodec-nano3g.c`) |
| Storage | 1.8" ATA at `0xC3000000` | CE-ATA at `0x38700000` | NAND + FTL (`nand-`, `ftl-nano3g.c`) |
| USB | ARC OTG at `0xC5000000` | DWC2 at `0x38400000` | DWC2 |
| PMU | PCF50605, I2C address `0x08` | PCF50635, I2C address `0xE6` | PCF50635 |

Two facts set the plan for the Classic:

1. The ARMv5 instruction set is not the risk. The runner executes it natively
   (`cpu.c`); only privileged instructions and device-register accesses trap.
   The work is device coverage, not instruction compatibility.
2. The 6G tree is one driver set with product folders that hold only deltas.
   The Classic and the Nano 3G share the S5L8702 core drivers (clocking, VIC,
   I2C, GPIO, EINT, timers, DMA, PCM, USB, wheel). A machine that runs the
   Classic is most of the way to the Nano 3G; the deltas are the codec, the
   NAND flash and its FTL, the panel, the backlight and the PMU variant.

## 2. Classic 6G: driver to model

| Subsystem | Rockbox driver | What it calls | vPod model | Status |
| --- | --- | --- | --- | --- |
| Clocking | `firmware/target/arm/s5l8702/clocking-s5l8702.c` | `CLKCON` at `0x3C500000`, PLL and gates | `s5l8702.c` `CLKCON_BASE` | code |
| Kernel / VIC | `firmware/target/arm/s5l8702/kernel-s5l8702.c` | VIC0/1 at `0x38E00000`/`0x38E01000`; wheel 23, ATA 29 | `s5l8702.c` | live |
| I2C0 | `firmware/target/arm/s5l8702/i2c-s5l8702.c` | `0x3C600000`, IRQ 21, byte-complete bit 4 | `s5l8702.c` | live |
| GPIO / EINT | `firmware/target/arm/s5l8702/gpio-s5l8702.c` | `0x3CF00000`; hold switch on PDAT10 bit 6 | `s5l8702.c` | live |
| Timers | `firmware/target/arm/s5l8702/timer-s5l8702.c` | `0x3C700000`; TimerE is the 1 MHz clock | `s5l8702.c` | live |
| DMA | `firmware/target/arm/s5l8702/dma-s5l8702.c`, `pl080.c` | PL080 at `0x38200000`, IRQ 16 | `s5l8702.c` | live |
| Click wheel | `firmware/target/arm/ipod/button-clickwheel.c` | `WHEELRX` `0x3C200000 + 0x18`, IRQ 23, 96 clicks per turn | `classic.c`, `s5l8702.c` | live |
| PMU | `firmware/drivers/pcf50635.c`, `firmware/target/arm/s5l8702/ipod6g/pmu-6g.c` | I2C0 `0xE6`: LDOs, charger, wake, RTC | `s5l8702.c` | code |
| Power and battery | `ipod6g/power-6g.c`, `powermgmt-6g.c`, `adc-6g.c` | PMU ADC, cable and wake pins | `classic.c`, `s5l8702.c` | code |
| Codec | `ipod6g/cscodec-6g.c` | CS42L55 at `0x94`, reset on PDAT3 bit 3, `CLKCON3` | `s5l8702.c` | code |
| Audio | `s5l8702/pcm-s5l8702.c` | PL080 to IIS0 TX at `0x3CA00000` | `s5l8702.c` | live |
| LCD | `ipod6g/lcd-6g.c`, `lcd-s5l8702.c` | panel port `0x38300000`, command and pixel FIFO | `s5l8702.c` | live |
| Backlight | `ipod6g/backlight-6g.c` | PMU register `0x28` (brightness), `0x29` (enable) | `s5l8702.c`, `mach_backlight()` | code |
| Disk | `ipod6g/storage_ata-6g.c` | CE-ATA `0x38700000`, IRQ 29, task file | `s5l8702.c`, `hle.c` | live |
| USB | `s5l8702/usb-s5l8702.c` | DWC2 `0x38400000`, endpoint blocks at `+0x900`/`+0xb00` | `dev_dwc2.c` | code |
| RTC | `ipod6g/rtc-6g.c` | PMU RTC through I2C0 | `classic.c` (SoC window `0x3D200000` also answered) | code |
| Serial / dock | `ipod6g/serial-6g.c` | UART `0x3CC00000` | `classic.c` | code |
| Video out / VPU | `ipod6g/videoout-6g.c`, `vpu-6g.c` | TV out and the video decoder | none | gap |
| Earphone remote | `ipod6g/mikey-6g.c` | Mikey at I2C0 `0x72`: mic bias, center, volume edges | none | gap |
| Nano 3G deltas | `ipodnano3g/nand-*.c`, `ftl-nano3g.c`, `wmcodec-nano3g.c`, `lcd-nano3g.c` | NAND and FTL, WM codec, panel | none | gap |

The stock firmware's boot follows the same dependency order. Rockbox's
`system_init()` in `s5l8702/system-s5l8702.c` shows it: gate SM1, program the
clocks, preinit GPIO and I2C, preinit the PMU, then init GPIO, EINT, VIC, DMA
and UART, and enable the wheel, timer, ATA and MMC interrupts. The runner must
answer at each step or the guest spins; the boot spin at `0x22008948` that the
I2S0 TX-ready fix removed was one of these steps.

## 3. Video 5G: driver to model

| Subsystem | Rockbox driver | What it calls | vPod model | Status |
| --- | --- | --- | --- | --- |
| SoC / clocking | `firmware/target/arm/pp/system-pp502x.c` | `DEV_EN`/`DEV_RS`, cache, remap | `machine.c`, `dev_soc.c` | code |
| Click wheel | `firmware/target/arm/ipod/button-clickwheel.c` | `CLICKWHEEL_DATA` `0x7000C140`, `DEV_OPTO` | `dev_soc.c` | code |
| Backlight | `firmware/target/arm/ipod/backlight-nano_video.c` | GPIO B3/L7/D7 and the pulse unit at `0x7000C300` | `dev_backlight.c` | code |
| LCD | `firmware/target/arm/ipod/video/lcd-video.c` | BCM2722 at `0x30000000` | `dev_bcm.c` | code |
| Codec | `firmware/target/arm/pp/wmcodec-pp.c` | WM8758 on the I2C bus at `0x1A` | `dev_i2c.c` | code |
| Audio | `firmware/target/arm/pp/i2s-pp.c`, `pcm-pp.c` | I2S at `0x70002800`, DMA channel 1 | `dev_i2s.c` | code |
| Disk | `firmware/target/arm/pp/ata-pp5020.c` | ATA at `0xC3000000` | `dev_ide.c` | code |
| USB | `firmware/target/arm/usb-drv-arc.c` | ARC OTG at `0xC5000000` | `dev_arc.c` | code |
| Dock UART | `firmware/target/arm/pp/uart-pp.c` | SER0 at `0x70006000` | `dock.c` | code |
| PMU and battery | `firmware/drivers/pcf50605.c`, `ipod/adc-ipod-pcf.c` | PCF50605 at `0x08`, ADC | `dev_i2c.c` | code |

## 4. What the drivers say about speed

Four drivers run continuously after boot, and each one polls a register:

- the button task reads `WHEELRX` (`0x3C200000 + 0x18`) on the wheel interrupt;
- the UI writes the LCD FIFO and waits for room;
- the disk code writes one task-file byte at a time, and each byte can spin on
  `PIO_READY` (the two leaves at `0x080B9D74` and `0x080B9D3C` in the shipped
  image, already in `hle.c`);
- the USB stack polls the DWC2 status word and the endpoint status.

Every poll is an MMIO access and one trap (about 24 us, `pv.c`). The measured
lesson in `hle.h` is that replacing the whole body of such a function with
native code pays, while patching one instruction inside it does not. The
current hooks are `memcpy` and `memmove` (default) plus `ata-read`/`ata-write`
(opt-in, because the default run must stay byte-for-byte unchanged). The
profile still puts 66 percent of samples at `0x0802EA40`, a byte-table swap
that is not attributed yet; the driver map above is the list of candidates to
name it against, and the next step is to identify that loop before adding a
hook for it.

## 5. What to build next, in order

1. **Nano 3G deltas.** The S5L8702 core is done. A Nano 3G guest needs the
   NAND and its FTL, the WM codec, its panel, its backlight and its PMU
   variant. That is the cheapest second guest the machine can carry.
2. **6G gaps.** The VPU and video out, the Mikey remote and the Nano 3G flash
   have no model. RTC, brightness, serial and the PMU are modelled.
3. **One measured hook.** Attribute `0x0802EA40`, then replace the driver
   function behind it and measure again with the profiler. Do not add hooks
   without the before/after numbers.
4. **RepriseOS on the real library.** The disk view is storage work, not
   driver work; see `docs/STORAGE.md` and
   `docs/HANDOVER-20261211-classic-real-disk-usb.md`.

## 6. RepriseOS deployment: state on 2026-12-11

The guest set is tracked in `firmware/guest/classic-2.0.5/`. The body
(`reprise.bin`, 10,719,044 bytes, md5 `cf03a063693d8cc2cdb52e440c96f55a`) is
the stock 2.0.5 image plus the RepriseOS tail; the extensions and the version
marker sit beside it. `docs/CLASSIC-REPRISE.md` covers the set and its updater.

On the player, `/data/podium/guest/classic/reprise.bin` is 10,721,092 bytes:
a 2,048-byte container header (`87021.0`, body size `0x00A38F44`) followed by
exactly the tracked body (the md5 of the file after the header matches the
tracked md5). The runner detects the header, skips it, and places the tail at
`0x08B3C000` (`classic.c: place_cfw_payload`, body offset `0xA23D00`;
`s5l8702.c` carries the same load address). This is the "over the original
osos 2.0.5" step: the guest runs the stock body with the Reprise tail loaded
above its BSS, not a rewritten OS.

The same machine also boots Rockbox 6G. The player is running that guest
today (`/data/podium/run/runner.log`: `guest: Rockbox 6G (Classic S5L8702
machine) image /data/podium/rb/ipod6g/rockbox.bin`); the front end chooses
the image, and the machine is the same. The real-view RepriseOS boot with a
live UI is recorded in `docs/CLASSIC-REPRISE.md`.

The open deployment gap is the guest disk: the Classic currently sees a
364 MB view, not the real 103.5 GB library. That is the storage path, not a
driver gap, and it is the next milestone for "RepriseOS over osos 2.0.5" on
the real device.
