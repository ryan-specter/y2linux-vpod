# The device map: everything the HAL must answer for

Status: 2026-12-14. This page is the **accounting sheet**. Every execution path,
interrupt, trap and firmware function that touches hardware is listed here once,
with the address, the owner and the ledger that proves it. If a fact is not on
this page, the HAL is not allowed to rely on it.

Read with `11-hal-contract.md` (what the layers may do) and `12-coverage.md`
(how the proof is produced). `hardware/ipod-map.tsv` is the machine-checked
subset of this page; this page is the reasoning, the tsv is the guard.

## 0. How to read a row

| Column | Meaning |
|---|---|
| Window | guest physical address the firmware uses |
| What the firmware does | the operation, in the guest's own terms |
| Model | the file that answers it |
| IRQ | the line the model raises, or `-` |
| Ledger | which counter proves the access happened (`12-coverage.md`) |

A row with no model is a **hole**. A hole must be listed in the hole table in
§14 and must fail the coverage gate. It may not be silently zero.

## 1. CPU, memory and boot state

| Window | What the firmware does | Model | Ledger |
|---|---|---|---|
| `0x00000000` | fetches the boot ROM entry, reads the DFU/Menu+Select path | `s5l8702.c` ROM mirror | `boot` |
| `0x08000000` | executes and reads/writes 64 MiB DRAM, stacks, heaps, code pages | host mapping of the guest DRAM | `pc` |
| `0x18000000` | maps a 1 MiB eApp/game window onto the top of DRAM | `s5l8702.c` window register | `mmio` |
| `0x20000000` | reads SysCfg, IMG1/IMG2, the disk-mode flag | NOR model, 1 MiB mirror | `nor` |
| `0x22000000` | uses internal SRAM for kernel state, thunks, audio mailboxes | SRAM array | `mmio` |
| `0x38000000` | the 128 MiB peripheral window (see §2) | per-peripheral models | `mmio` |

Coprocessor and CP15 state that the firmware programs at boot (MMU tables, cache
controls, write buffer, TCM) is part of the boot contract: the model must hold the
values the firmware wrote and return them unchanged. A read that returns zero
here changes behaviour, so it is a **fail**, not a gap.

## 2. Peripheral windows

| Window | Peripheral | Notes | Model |
|---|---|---|---|
| `0x38000000` | SHA-1 engine | hardware SHA-1 for image/signature checks | `s5l8702.c` |
| `0x38100000` | MIU | memory interface configuration | `s5l8702.c` |
| `0x38200000` | DMAC0 (PL080) | channels 0-7: I2S TX/RX, LCD scanout | `s5l8702.c` |
| `0x38300000` | LCD controller | command/data FIFO, `FR_GO` (`+0x70`) | `s5l8702.c` |
| `0x38400000` | USB OTG (DWC2) | device-mode registers, endpoints, DMA/FIFO | `dev_dwc2.c` |
| `0x38500000` | audio DSP (SM1) | program window in IRAM, job mailbox, status | `s5l8702.c` DSP |
| `0x38700000` | ATA / CE-ATA | identify, read, write, flush | `s5l8702.c` ATA |
| `0x38900000` | DISP compositor | layer descriptors, scanout, planar-YUV plane | `s5l8702.c` `disp_compose` |
| `0x38C00000` | AES-128 engine | FairPlay / IMG1 crypto | `s5l8702.c` |
| `0x38E00000` | VIC0 | 32 lines; enable/status/priority/vector | `s5l8702.c` |
| `0x38E01000` | VIC1 | second bank, source of lines >31 (daisy VIC0 31) | `s5l8702.c` |
| `0x38E02000` | EDGEIC | edge interrupt pending W1C (`+0x08`/`+0x0C`) | `s5l8702.c` |
| `0x39000000` | ADM | secondary audio/DSP register file | `s5l8702.c` |
| `0x39200000` | LCD_WIN | direct LCD window | `s5l8702.c` |
| `0x39900000` | DMAC1 (PL080) | channels 8-15: ATA, SPI | `s5l8702.c` |
| `0x39A00000` | EIC (SYSALV) | external interrupt banks (`+0x80..+0xEC`) | `s5l8702.c` |
| `0x3C100000` | RNG | hardware random generator | `s5l8702.c` |
| `0x3C200000` | wheel controller | position, touch, mask, IRQ 23 (`0x8000001A`) | `s5l8702.c` |
| `0x3C300000` | SPI0 | NOR boot flash SPI | `s5l8702.c` `spi0` |
| `0x3C400000` | USB PHY (UPHY) | transceiver status, D+/D- charger detect | `s5l8702.c` |
| `0x3C500000` | CLKCON | clock gates, `PWRCON0/1`, `PLLMODE` | `s5l8702.c` |
| `0x3C600000` | I2C0 | PMU (`0x73`), CS42L55 codec (`0x4A`), Mikey (`0x72` open) | `s5l8702.c` |
| `0x3C700000` | timers (A-H) | 1 MHz tick (Timer E), Timer A PWM piezo | `s5l8702.c` |
| `0x3C800000` | watchdog (WDT) | reset timer | `s5l8702.c` |
| `0x3CA00000` | I2S0 | PCM TX/RX FIFO + `CLKDIV` | `s5l8702.c`, `dev_i2s.c` |
| `0x3CC00000` | dock UARTC (ports 0-3) | accessory/iAP serial (`0x4000` stride); see §10 | `uartc.c`, `dock.c` |
| `0x3CE00000` / `0x3D200000` | SPI1 / SPI2 | auxiliary SPI buses | `s5l8702.c` |
| `0x3CF00000` | GPIO groups | buttons, hold, VBUS/charger, backlight, piezo mux | `s5l8702.c` |

Note on reference docs: `ipod-classic-firmware-research-main/architecture/MEMORY_MAP.md`
contains wrong S5L8702 MMIO base addresses (swapping Clock, LCD, I2S, GPIO, USB
and ATA). Every base above was cross-checked directly against `firmware/runner/s5l8702.c`,
`hardware/ipod-map.tsv`, `rockbox-src/firmware/export/s5l87xx.h`, and `qemu-ipod-classic`.

## 3. Interrupt ledger

| Line | VIC | Source | Raised when | Handler the guest installs |
|---|---|---|---|---|
| 3 | VIC0 (EIC grp 3) | PMU | RTC tick, charger change, button | PMU service |
| 7, 8 | VIC0 | Timers | timer match (`E-H` line 7, `A-D` line 8) | OS tick / drivers |
| 14 | VIC0 | LCD | frame / command IRQ | display driver |
| 16 | VIC0 | DMAC0 | transfer complete / error | DMA completion |
| 17 | VIC0 | DMAC1 | second DMA bank complete | DMA completion |
| 18 | VIC0 | audio DSP | job done (status `+0xA98` bit 2) | `0x0802EB20` |
| 19 | VIC0 | USB OTG | endpoint complete, setup, reset | guest USB stack |
| 21 | VIC0 | I2C0 | byte / STOP complete | I2C driver |
| 23 | VIC0 | wheel controller | new wheel position, touch, button | wheel decoder `0x08093718` |
| 24-27 | VIC0 | UARTC 0-3 | `UTRSTAT` IRQ (`0x178`) & `UCON` enabled | `0x0836485c` (port 0 dock) |
| 29 | VIC0 | ATA | command complete / ready | disk arbiter |
| 31 | VIC0 | VIC1 daisy | any enabled line >= 32 (incl. VPU-B IRQ 35 / VIC1 bit 3) | VIC1 dispatcher |

Rules for every line:

1. A line is raised **only** by a state change the model performed. No polling
   emulation, no "always pending".
2. Level lines stay asserted until the model's own status bit is cleared by the
   guest. An endless level line is what melted the port at 64 kHz (§11).
3. Each raise is counted per line (`irq` ledger). A line that never fires in a
   path that must use it is a hole; a line that fires more than 10x the expected
   rate is a fault, and the run fails.
4. Mask state is honoured before the raise, not after.

## 4. DMA ledger

| Channel | User | Contract |
|---|---|---|
| DMAC0 | LCD scanout, I2S playback, NAND | source/dest/length; completion raises the line; the model must present the same byte order the guest programmed |
| DMAC1 | second bank: ATA, SPI | same |

A DMA row in the ledger records: channel, direction, length, the first 16 bytes,
and whether the transfer completed in one pass. A transfer that the guest
programs but the model never runs is a hole (§14).

## 5. Wheel: the input contract

The wheel is not a key. It is a position sensor with its own protocol, and it is
the single most visible part of "feels like an iPod".

### 5.1 What the hardware is

- 15 capacitive pads, 30 angular positions, one turn = 30 positions.
- The firmware polls the dedicated wheel controller (`0x3C200000`, IRQ 23); there is a **touch** flag and a
  **position** field, and a separate button path for Center/Menu/Prev/Next.
- Touch is independent of a button press. A finger on the ring must not click.

### 5.2 What the guest does with it

| Address | Function | What it decides |
|---|---|---|
| `0x08093718` | wheel decode | turns raw positions into an angle and a delta |
| `0x080a7bec` | `InputWheel_ConvertPosition` | ring position -> UI units; applies the per-screen divisor |
| `0x080dae38` | UI fetch | the list/scroll consumer |
| `0x081ED7A4` | volume | doubles the count it receives; this is why a coarse wheel jumps |
| `0x0807C9F4` | touch wake | wakes the panel on a touch, without a click |

The guest computes `guestAngle = ((0.25 - turns) * 256) & 0xff` (Right = 0,
Top = 64) and expects **96 detents** per turn for UI scrolling. A game reads a
256-step ring with sector codes `0x21/0x61/0xa1/0xe1` and tap codes
`0x30/0x70/0xb0/0xf0`.

### 5.3 The fine-angle contract (what we owe)

| Parameter | Value | Why |
|---|---|---|
| Resolution | 600 positions per turn | 1 px of volume per step; the coarse 30 is 20x too blunt |
| Quantisation | 3-step quanta inside the 600 | keeps the four quadrant sectors exact |
| Poll period | 8 ms idle, 4 ms while touched | matches the original's sampling, not the UI frame rate |
| Hold | 120 ms before acceleration | a slow hand does not accelerate |
| Slop | 2 positions | a resting finger does not creep |
| Lift | 60 ms confirm, 40 ms guard | a lift must not register as a reverse turn |
| After a button | 80 ms of ring ignore | the thumb rolls off the ring when it presses Center |
| Buttons | admitted up to 100 ms before the pad | a press is not lost when the ring is released first |
| Test mode | repeats the last step key | must be guarded, or the UI floods |

Rules:

- **One owner.** All of this lives in one wheel module and one host config. No
  screen, no firmware branch and no game path may re-scale the wheel.
- **Touch never clicks.** The model sets the touch flag and the position; the
  click only comes from the button path.
- **Faithful means same counts.** For a given hand motion the guest must receive
  the same number of units the original sends. The check is a recorded sweep on
  a real Classic and on the Y2, compared unit by unit (`13-delivery.md` §7).
- **Stability.** No jump up when a slow turn slows further, no bounce at the
  lift, no double step at the seam. Each is a regression row (`10-regression-matrix.md`
  R0.15–R0.19).

## 6. Buttons, hold and backlight

| Input | Path | Note |
|---|---|---|
| Center / Menu / Prev / Next | GPIO matrix, debounced 30 ms | Hold applies in the guest, not the model |
| Hold switch | GPIO input; the guest's own policy | The front end also refuses its own gestures |
| Backlight | PMU `0x28..0x2b`, brightness steps | Dim on idle, wake on any input |
| Piezo clicker | timer PWM, guest-set level and route | Never scaled by music volume |

The clicker has four routes (Off, Speaker, Headphones, Both). The route is the
guest's setting; the model obeys it per output instead of mixing a tick into the
music bus.

## 7. Display

| Item | Contract |
|---|---|
| Panel | 320x240, RGB565, one scanout per frame |
| Layers | guest descriptors at `0x058 + k*0x18`; format 8/9/10 selects the host plane |
| Order | controller background, host video plane at Z group 2, guest UI layers, guest OSD |
| Alpha | stage global alpha at `0x0D8 + stage*8`; planar YUV has no per-pixel alpha |
| Colour | BT.601 limited range; gamma tables stored, not applied |
| Rules | no host-authored UI; no guest frame replaced; no white frame |

`HAL-INTEGRATION.md` §3 is the normative text, with the mutation tests that
prove each clause. A pixel change is a model bug or a guest bug, never a patch.

## 8. Time

This is the row the owner sees every day, and it is wrong today: the guest shows
**Nov 2053** after a cold boot.

| Path | Current behaviour | Required behaviour |
|---|---|---|
| `s5l8702.c` / `dev_i2c.c` RTC windows | Classic serves `0x59..0x5F` only; Video serves UTC | serve host local time in the window the guest reads |
| PMU BCD clock `0x59..0x5f` | not read by retail; Rockbox reads it | present valid BCD local time always |
| `0x67..0x6a` | accessory ADC burst, **not** time | must not be used as a time source |
| Boot seed | none | seed the clock before the guest's first read |
| Resume | not handled | re-seed on resume and on charger attach |
| Iridium network time | no NTP client | run NTP when online, write the corrected time back |

The rule is **adaptive, not guessed**: the model serves every plausible time
window at once, with consistent values, so a firmware that reads any of them gets
the right date. Dates are proven by the Clock screen and the AOD (always-on
display) showing the host's date, not by a register dump.

## 9. Power, battery and charging

| Item | Address | Contract |
|---|---|---|
| Battery mux | PMU `0x10` -> channel 1 | `mv = raw*2000/1023 + 2250`; the cell curve follows the guest gauge table from 3500 mV at 0 % to 4011 mV at 100 %, on and off a cable |
| Cable predicate | PMU `0x4b` MBCS1 bit 2 | the guest tests this bit (`0x082dbe0c`) before the status bar reads the charger pin; MBCS1 is `0x07` on external power and `0x00` on battery. ADAPTOK stays clear |
| Charger present | GPIO group 11 PDAT bit 4 | low while the modeled battery is charging (`c`), high when full (`f`), external resting (`r`) or on battery |
| Charger state | PMU `0x4c` MBCS2 | `0x23` USB fast charge, `0x2a` battery full, `0x00` playing, `0x2b` powered but resting; bits 5:4 carry the USB source |
| Charger limit | PMU `0x4d` MBCS3 | `0xd0` charging (VBATSTAT|ILIM), `0xe0` full (VBATSTAT|VLIM), `0xc0` on battery or external resting |
| USB insert | GPIO group 12 PDAT bit 3 | follows the live cable, not a boot constant |
| Charge current | PMU `0xB6`, `0xC0` | reported, not forced |
| Charge disable | PMU `0xC1`, `0xC2` | honoured (suspend, full) |
| Suspend | PMU `0xB7` | guest sleep path |
| Accessory power | PMU channel 7 | open line reads 1023 (`15` in bits 7:4, nothing attached); a dock contact pulls it to 860 |

The pack model is the source of truth: percentage, voltage and the charge state
must agree, so the AOD, the status bar and the charger screen cannot disagree.
The PMU's INT3 register (`0x04`) latches BATFULL bit 0 when charging reaches
full and CHGHALT bit 1 when charging stops with external power present; the
shared PMU interrupt pin (EIC group 3 bit 3) is asserted while an INT2, INT3 or
hold latch is pending, and each interrupt register is clear-on-read.
The guest firmware derives the battery icon, charging state and full state from
the ADC, MBCS2/3 and the charger-status pin; the host passes the platform gauge
through unchanged and does not force 100 % or full at 99 %. Full comes from
`full_latched`/`Full` (or a 100 % sysfs capacity with no status) or a `%NNNf`
fallback frame. A cable with a 100 % pack that reports `Not charging` is also
full (`f`, MBCS2 `0x2a`): charge current has stopped and a real iPod shows
the fully-charged icon while it stays plugged in. External resting (`Not
charging` below 100 %) reports state `r`, MBCS2 HALT
(`0x2b`) and a high charger-status pin, and the guest decides what to show. No
RepriseOS extension supplies battery or charge status. The 2026-12-14 capture of
an 80 % pack next to a "Connect to Power" AOD is the regression this row exists
to prevent.

## 10. Dock, accessory and FM radio

| Item | Detail |
|---|---|
| UART | `0x3CC00000` / `0x3CC04000`, 8N1, iAP framing, checksum per packet |
| Identify | accessory declares its mode mask (General, advanced remote, RF tuner) |
| Commands | play/pause/next/prev, mode request, name/version/model/protocol, options |
| FM | RF tuner mode: tune, seek, RDS group stream, signal strength |
| Line-out | accessory audio takes the same PCM sink, not a copy of the speaker mix |
| Auth | an accessory that demands authentication must be refused cleanly |

The host side is already written (`dock.c`, `podium-radio.c`): 62 host checks,
both the remote and the car profile. What is missing on Classic is the UART
window and its IRQ in the model, and the guest menu path that opens Radio.

## 11. USB

Three modes, one owner, decided per moment, never per firmware name:

| Mode | Who answers the host | Use |
|---|---|---|
| Guest passthrough | the guest's own stack, through the bridge | iTunes/Finder sync, Rockbox storage, HID |
| Disk mode | Linux gadget over the shared volume | recovery, bulk copy |
| Charger only | nobody; VBUS present, no reset and no SOF | the "USB Connected / please eject first" wall |

### 11.1 The toggle

- File: `/data/podium/usb-passthrough`. **Absence means on.**
- UI: a Quick Menu row, mirrored in Settings, with the current state shown.
- On: the guest's stack owns the port; host attach resets and enumerates it.
- Off: the port presents a charger only. No reset, no SOF, no setup packets.
  The guest therefore never enters its "Connected" screen and stays usable.
- The toggle must take effect on the next attach, and must not require a reboot.
- It must not change the disk, the library or the firmware bytes.

### 11.2 The rules the port already taught us

1. `DOEPTSIZ` counts down. Assigning the armed size again makes a completed
   command block look incomplete.
2. `EPENA` belongs to the driver. A completed OUT transfer must not clear it.
3. An enabled endpoint with no room answers NAK. Writing into the same buffer
   swallows command blocks the guest never asked for.
4. Disconnect must tear down INT, endpoint-complete, setup and armed TDs at once.
   A stale level line is what produced the 64 kHz storm.
5. The bridge forwards the guest's descriptor and adds no function. What the
   computer sees is what the guest presents.
6. A safe eject ends in a guest that is usable again, exactly like a real Classic.

## 12. Games and eApps

| Item | Detail |
|---|---|
| Window | `0x18000000`, 1 MiB mapped onto the top of DRAM |
| Header | `eapp` check at `0x080E91F8` |
| Encryption | `.ipg` payloads need FairPlay; the OS checks the signature itself |
| Input | the fliwheel ABI in §5.2: 256 ring, bit 30, four sectors, four taps |
| Titles | 55555 / 1B200 / 1D000 / 66666 (four shipped titles) |
| Saves | persisted through the guest's own files, not a host store |

We do not ship a decrypted-game loader. The signature check is the contract; a
decrypted payload is refused by the OS, and that refusal is correct.

## 13. Media formats

| Family | Retail | Rockbox |
|---|---|---|
| MP3 | yes | yes |
| AAC-LC / M4A | yes | yes |
| ALAC | yes | yes |
| WAV / AIFF | yes | yes |
| Audible AA | yes | no |
| H.264 video | yes | yes (mpegplayer) |
| JPEG / PNG photos | yes | yes |
| FLAC / Ogg / Opus | no | yes |
| Protected AAC | FairPlay keys from a real device only | no |

Retail playback is the guest's own DSP job path (IRQ 18); the host supplies the
job completion and the PCM sink. Rockbox decodes on the CPU. Neither path may be
replaced by a host decoder for a format the guest can already play.

## 14. The hole table

Every unmapped or unmodelled access lands here with a date and an owner. The
coverage gate fails while this table has an unowned row.

| Hole | Symptom | Owner & file | Date | Status |
|---|---|---|---|---|
| Retail media arbiter event `0x3c` / event 8 (`0x081DC004`) | guest never answers TEST UNIT READY | Freebuff / Antigravity (`dev_dwc2.c`, `s5l8702.c`) | 2026-12-14 | open |
| `iTunesPrefs` / mount gate | macOS unmounts after a write | Freebuff (`podium-usb`, `tools/ipod-sync`) | 2026-12-14 | open |
| Classic dock UART window, `UTRSTAT 0x178` W1C & IRQ 24 | no Radio menu, no remote (`URXH` never read) | Antigravity (`uartc.c`, `dock.c`, `s5l8702.c`) | 2026-12-14 | in progress |
| Real RTC window the OS reads | clock shows Nov 2053 | Antigravity (`s5l8702.c`, `reprise-full.txt`) | 2026-12-14 | open (T0.13) |
| FairPlay for `.ipg` | encrypted games need a signed path | Owner policy (`s5l8702.c` AES) | 2026-12-14 | open, by design |
| Classic H.264 VPU-B (IRQ 35) & VideoCore GL/slideshow | Rockbox 6G `h264_player`; Video `ss_*` black frame | Antigravity (`s5l8702.c`, `dev_bcm.c`) | 2026-12-14 | open |
| Spore Origins crash & static | game exits / tazer sound | Antigravity / Claude (`s5l8702.c`, `podium-games`) | 2026-12-14 | open |
| Idle CPU & `PV_CL_RESTORE` `0x0F000880` wedge | 99% of one core at idle, 54-62 C | Antigravity (`s5l8702.c`, `pv.c`, `cpu.c`) | 2026-12-14 | in progress |
| Held-Menu exit APT32F input wedge | selector & Quick Menu miss wheel steps | Antigravity (`podium-emulator.c`, `podium-conduit.c`, `iridium-wheel-pad.h`) | 2026-12-14 | in progress |
| Mikey inline remote (`I2C0 0x72`) & UPHY D+/D- charger detect | headset remote / charger current rating unmodelled | Antigravity (`s5l8702.c`) | 2026-12-14 | open |
| RepriseOS hypercall `goto run;` & `.rvx` stale builds | Wi-Fi/BT report unavailable; YTM crashes/misplaced | Antigravity / Claude (`s5l8702.c`, `repriseOS-extensions/`) | 2026-12-14 | in progress |

## 15. What this page guarantees

1. Every window, line and channel the firmware uses has exactly one model and
   one ledger.
2. A fact that is not here cannot be relied on in code; add it here first, then
   to `hardware/ipod-map.tsv`, then use it.
3. The maps are checkable: `tools/hwmap check` fails when this page and the code
   disagree, and `12-coverage.md` fails a run that touches an unlisted window.
