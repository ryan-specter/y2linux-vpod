# Firmware matrix: every body that can run on the iPod hardware vPod carries

Status: 2026-12-14. Owner-authorised internal planning page. Unlike product
documentation, this page names reference projects, because the plan must reason
about them. Names stay in `docs/plan/`.

This page answers one question: **which firmware runs on which iPod hardware,
what does each one expect from the machine, and what does vPod actually do with
it today?** A behaviour is only "working" when it is marked measured, with the
run that measured it. Everything else is code-read, expected, or unknown.

Evidence grades used below:

| Grade | Meaning |
| --- | --- |
| **M** | Measured on the player or on a host run of the production binary; the log/frame path is named |
| **T** | Host test of the same code and contract (`firmware/poc/tests/`, `tools/test-*`) |
| **C** | Read from the shipped code or repository (file:line or doc section) |
| **W** | Public documentation (URL); date-sensitive |
| **U** | Unknown or hypothesis. Never a claim. |

---

## 1. The hardware split that decides everything

There are two machines, not one. A firmware is written for one of them.

| | iPod Video 5G / 5.5G | iPod Classic 6G / 6.5G / 7G |
| --- | --- | --- |
| SoC | PortalPlayer PP5022, two ARM7TDMI cores (CPU + COP) | Samsung/Apple S5L8702, one ARM926EJ-S (ARMv5TEJ) |
| RAM | 32 MiB (30 GB) or 64 MiB (60/80 GB) | 64 MiB |
| Boot | NOR flash, IMG1-style firmware, PP boot ROM | BootROM + SPI NOR (`0x20000000`, 1 MiB), `IMG1` encrypted body |
| Display | Broadcom BCM2722 at `0x30000000`, 320x240 | 2D layer compositor `0x38900000` + LCD `0x39200000`, 320x240 |
| Audio codec | Wolfson WM8758, I2C `0x1A` | Cirrus CS42L55, I2C `0x4A`; MeCCA/SM1 DSP at `0x38500000`/`0x39000000` |
| Disk | 1.8" ATA at `0xC3000000` | CE-ATA at `0x38700000`, LBA48 |
| USB | ARC/ChipIdea OTG at `0xC5000000` | Synopsys DWC2 OTG at `0x38400000`, VIC0 19 |
| PMU | PCF50605, I2C `0x08` | PCF50635, I2C `0x73` |
| Wheel | OPTO at `0x7000C140` | dedicated controller at `0x3C200000`, IRQ 23 |
| Extra silicon | VideoCore video decoder behind BCM2722 | AES/SHA-1 engines, MeCCA DSP, Mikey accessory chip |

Sources: `docs/CLASSIC-6G.md` §1–2, `docs/ROCKBOX-DRIVERS.md` §1. The Classic
facts are read from Rockbox's own drivers and the shipped 2.0.5 code, not
assumed.

**Consequence for the plan.** The PP5022 machine is a two-core ARM7 model with a
device set already exercised by the Video retail OS and every fork zip. The
S5L8702 is a single ARMv5 core executed natively; the work is device coverage,
memory and timing, not instruction emulation (`docs/ROCKBOX-DRIVERS.md` §1). A
fix for one machine must not change the other's contract.

---

## 2. Retail iPod OS 2.0.5 (Apple)

### 2.1 Identity and versions

| Fact | Value | Grade |
| --- | --- | --- |
| Body tracked by this tree | `firmware/guest/classic-2.0.5/osos.bin`, 10,634,496 B | C |
| Container | 0x800-byte `IMG1` header; AES-128-CBC with the chip-family GID key; plaintext only from physical silicon | C (`docs/CLASSIC-6G.md` §1) |
| Versions in the field | 6G shipped with 1.0–1.1.x; 6.5G/7G with 2.0–2.0.5. RepriseOS tracks 2.0.5 for all Classic hardware and keeps 2.0.1/2.0.4 only as historical Ghidra targets | C/W (`repriseos-main/README.md`, `docs/osos.md`) |
| Resource volume | MBR type `0x00`/`0x3F` entry, `]ih[` at `+0x100`, 4096-byte blocks; fonts and UI resources come from it | C (`docs/CLASSIC-6G-FIRMWARES.md`) |
| Data volume | `iPod_Control/` on FAT32 or HFS+, `iTunesDB` version 13 (`0x0d`) on the tracked library | M (`docs/STATUS.md`) |

### 2.2 Boot chain

1. BootROM loads the `IMG1` body; its first stage copies `0xaed8` bytes to IRAM
   `0x22000000`, clears BSS and moves main code to `0x08000000`. The runner must
   place the body flat and let the guest's loader run; placing IRAM in the model
   hid the boot for weeks (`docs/CLASSIC-6G.md` §3).
2. MMU on, identity sections, table at `0x2200c000`, caches on. The guest never
   maps NOR.
3. RTXC starts 20 tasks (`ATAWorkLoopTask`, `DiskReaderTask`, `USBDeviceTask`,
   `TouchwheelTask`, `HoldSwitchTask`, `MikeyTask`); GraphicsManager enters at
   `0x08388570`. Resource volume 4 (`rsrc`) must mount before the font registry,
   or the OS panics at `0x0817b444` (`docs/CLASSIC-6G-FIRMWARES.md`).

### 2.3 Rendering

The DISP 2D compositor blends five layer descriptors (RGB565, ARGB1555,
ARGB4444, ARGB8888) from DRAM. The production model `disp_compose()` reads the
live registers and emits 320x240 frames through `frameout`; the front end
upscales 1.5x to the Y2's 480x360 (`docs/CLASSIC-COMPATIBILITY-PLAN.md` §2).
The retail OS does not write FRGO per frame, so the model composes on register
change, layer flip, or a 33 ms fallback. The white "backplane" was the conduit's
Device Preparation overlay, not the compositor (`journal/2026-12-13.md` 14:25Z);
a white pane can also be the guest's own placeholder while it decodes artwork.

Measured: first frame is Language/Welcome, ~837–843 M instructions, 339 sampled
colours (`docs/CLASSIC-COMPATIBILITY-PLAN.md` M0/M1). Cover Flow runs 24.0–24.4
fps with the 33 ms cap; the guest is the limit (~1.95–2.01 s of handlers per
2 s), not the compositor (`journal/2026-12-13.md` 15:05Z, 15:30Z).

### 2.4 Audio

Retail playback is not a simple I2S feed. The OS uploads a program to the
MeCCA/SM1 DSP through `0x22020000`, posts a job to `+0x100` and waits on
`+0xA98` bit 2; VIC0 18 signals completion. The result block `0x08a172b4` holds
status, error, samples/frame and a ring of seven 2304-sample slots; `0x080BDDA8`
takes one slot per job (AGENTS.md 2026-12-12 09:25–10:45Z).

vPod's bridge decodes each job natively: MP3 through vendored minimp3
(`firmware/runner/s5l8702.c:53-56`) and AAC-LC through vendored FAAD2
(`firmware/runner/s5l8702.c:5125-5147`). ALAC, AIFF, WAV and Audible are **not**
decoded; the guest supports them, so this is a real parity gap.

Measured: the bridge fills slots and the host plays PCM (2026-12-12 10:45Z); a
later device pass (2026-12-13 15:30Z) could not open Now Playing with a track,
so "music plays from the library" is **not closed**. `SetVolume 0x08155d00`
calls the output setter twice; only channel 0 (user level) reaches the host,
channel 1 is the fade stage (2026-12-12 15:57Z).

The clicker is not the guest's piezo. The model mixes a 2.5 ms 3 kHz tick at
8/32767 into the PCM, after the guest volume, gated only by the guest's Clicker
mode (`docs/CLASSIC-WHEEL.md`); the guest's own PWM pulse is unmodelled.

### 2.5 Input

The wheel is a 96-position ring. Decoder `0x08093718` keeps state at `0x089d2b8c`
(dead zone, held counts, total, touch count, previous/current packet; bit 30 =
finger down). The UI read `0x080dae38`/`0x080d1a78` consumes counts, so packet
size decides movement: volume doubles each count (`0x081ed7a4`), lists consume
counts per row. The model sends four 2-count packets per detent with a 4-count
settle inside the 6-count dead zone; Rockbox uses 4 units, one packet, no settle
(`docs/CLASSIC-WHEEL.md`).

The touch surface is read from the Y2 controller over I2C (`0x51`, test mode
register 5 = 2, mask in 7/8) and sent as `@ position` / `&` lift; the runner
turns it into the stock touch packet. The pad is 30 half-pads/turn; measured
zones are top 0, Next 28, Play 60, Previous 92, scaled to 0..95.

Open: whether the stock firmware keeps sending step keys in test mode, the
absolute origin of the 0..119 ring position, the volume direction with a track,
and the Spore character. The stock controller gives 12 degrees at best; Classy's
1.8-degree angle needs its patched wheel firmware and a kernel driver, which are
not in this tree (`journal/2026-12-13.md` 00:45Z).

### 2.6 USB

Retail has its own DWC2 stack (`0x38400000`) and never claims the core in the
old runs; the bridge forwards the guest's descriptors. Measured history:

- 2026-12-04: a Mac saw the retail guest's APM and served a small read/write
  before eject (`docs/COVERAGE.md`); later runs did not repeat it.
- 2026-12-11: the guest enumerated `05ac:1261`, answered INQUIRY, then every
  TEST UNIT READY returned CSW 1 and REQUEST SENSE key 2 ASC 04 ASCQ 01 until
  macOS dropped it; the media arbiter's owner was not the USB client.
- 2026-12-12/13: Linux disk mode (`podium-usb`, not the guest) presents the
  real identity and a Mac mounts it read-write; no Finder/iTunes sync was
  clicked. The Rockbox DWC2 setup-packet fix is built, not deployed; RepriseOS
  still returns TUR 2/04/01.

So the retail USB stack is **not a repeatable host path**; the shipping sync path
today is Linux disk mode, not the guest's stack.

### 2.7 Power, clock and accessories

PCF50635 at I2C `0x73`: rails, charger, RTC, battery ADC, hold, backlight. The
cable test answered the post-boot second read (`docs/CLASSIC-FROM-VIDEO.md`).
The battery curve crosses the OS's 3600 mV gate at 3 %; channel 7 must read "no
accessory" or the OS shows Low Battery. Channel 1 must answer the real cell
voltage on and off the cable: the old full-scale-on-cable answer made a 27 %
pack show a full icon while charging (fixed and captured 2026-12-14). The clock
still reads **Nov 11 2053** after a cold boot (`journal/2026-12-13.md` 13:05Z).
The boot trace reads PMU `0x67..0x6a` (four bytes) and never the BCD clock at
`0x0a..0x10` or `0x59..0x5f`; the four-byte window is the active time-source
hypothesis. The Apple driver also writes/reads the BCD window, so both windows
are served.

Mikey (headset remote) sits at I2C `0x72` and only the retail family runs a task
for it (`MikeyTask 0x08389f50`); Rockbox reads buttons its own way
(`docs/CLASSIC-6G-FIRMWARES.md` §"The Mikey chip"). The dock serial and iAP
accessory model exist for the Video (`dock.c`); Classic's serial path is
present in Rockbox's driver map but the accessory contract on Classic is not
proven.

### 2.8 Library, games, video, photos, radio

| Area | What the firmware does | vPod today | Grade |
| --- | --- | --- | --- |
| Library | `iTunesDB` v13, `iPod_Control/Music`, artwork database | Real 103.5 GB view boots; Songs/Music lists render; database signing/hash is implemented and traced; full-library sync not proven | M/C |
| Games | `iPod_Control/Games_RO/<bundle>/Manifest.plist`, FairPlay with `IC-Info.sidb` bound to the serial | Encrypted, signed games run (Asphalt 4, Tetris); decrypted payloads are refused by the OS's own signature check; Spore crash open | M (`AGENTS.md` 2026-12-12 20:45Z) |
| Video | ARM demux + VideoCore `mplayer.vll`/`h264dec.vll`; `mp_selectplay` names a passthru stream | Video retail path (5.5G) plays through host FFmpeg, selection follows the guest's own disk read; Classic VPU path not modelled; movie audio silent | M (`docs/VIDEO-PIPELINE.md`) |
| Photos | `Photos/Photo Database`, JPEG decode | `make-photos.py` exists; Classic photo/slideshow path unimplemented; Full-screen photo black | C/T |
| Radio | FM via 30-pin remote/accessory, iAP authentication | Dock/iAP responder and FM commands host-tested; retail menu + authentication on Classic not run | T |

---

## 3. RepriseOS (the retail body plus a payload)

### 3.1 What it is

RepriseOS is **not a rewrite**: Apple's 2.0.5 body with a payload appended after
the stock image. The packaged body is 10,719,044 B; the payload links at
`0x08b3c000` and is the first Thumb code the Classic machine runs, through a
veneer at `0x08b3ecf4`. Its panic handler `0x08b3d750` masks I and F and ignores
keys, the signature the wedge guard detects (`docs/CLASSIC-6G-FIRMWARES.md`).
Boot selection: **no buttons → RepriseOS, Menu → Apple OS, Play → Rockbox**
(`repriseos-main/README.md`).

### 3.2 Extension model (RVX)

One `.rvx` in `/Reprise/Extensions/` (also `/Revola/Extensions/`) holds ARM
modules, assets, a `manifest.toml` and a firmware-id binding. A module can add
rows/screens/settings to stock menus, hook named sites (`rv_sites.h`; all but
`RV_SITE_IRQ_Dispatch_entry`), filter output PCM at
`RV_SITE_AudioOutputQueue_Get_call`, read/write its data folder and content
folders, read media items, and call the core's libc-like exports.

There is **no socket API**. A network feature is a UI plus a request a host
answers: `radio.c` issues `UDF` hypercalls `0x100`/`0x101`, the runner/front end
answers, the extension renders the result
(`repriseOS-extensions/extensions/shared/radio.c`). That boundary must stay.

### 3.3 eApp model (apps and games)

Separate from RVX. A flat image ≤1 MiB with an RGB565 `frame` callback,
`Manifest.plist` and a 55x55 icon in `/Reprise/Apps/<id>/` (or `Games/`); data
lives in `/Reprise/Data/Apps/appdata_RW/<id>/`. The SDK exposes allocation,
sleep, platform, battery, language, backlight, clock, file/data/save calls,
folders, drawing and input — **no network call**. The Homebrew extension lists
packages under Extras (`eapp-sdk/docs/`). A YouTube Music front end is therefore
an eApp or RVX screen plus a host daemon; it cannot fetch by itself.

### 3.4 Installed set in this tree

Tracked in `firmware/guest/classic-2.0.5/extensions/` (14):

`album-artists`, `appearance`, `bluetooth`, `clicker-modes`, `dsp`,
`equalizer`, `eu-volume-limit`, `file-info`, `homebrew`, `iap-auth-bypass`,
`playback-queue`, `reprise-update`, `wifi`, `youtube-music`.

The catalog has ~30. Not tracked: `balance`, `bass-enhancement`, `channels`,
`chapter-marks`, `chapter-menu`, `compressor`, `cover-grid`, `crossfeed`,
`fast-seek`, `fatigue-reduction`, `library-sorting`, `long-audio-fix`,
`night-shift`, `playback-log`, `progress-indicator`, `sleep-timer`,
`sound-menu`, `surround`. Sources for all are local. The plan must choose the
default set rather than assume the catalog is the product.

### 3.5 What works in vPod

| Area | State | Grade |
| --- | --- | --- |
| Boot to main menu | Normal conduit boot lands on the menu with no preparation overlay (2026-12-13 14:25Z); a stale runner caused a reset loop and was fixed (12:18Z) | M |
| UI input | Wheel compass and per-position feed; menu row moves; four zones measured | M |
| Audio | Same DSP bridge as retail; clicker synthesized; volume channel 0 only | M/T |
| Extensions | `wifi.rvx`, `bluetooth.rvx`, `youtube-music.rvx` installed on the player 2026-12-12; Bluetooth power/scan/pair path uses hypercalls; Wi-Fi secured join hands off to the Iridium page; YTM sign-in/browse queue host work | C/M (owner-reported crashes not reproduced in a logged session) |
| Games | Same retail path; eApp host (`homebrew.rvx`) exists | C/M |
| Video | Same retail path; Classic VPU absent | C |
| Updates | `reprise-update.rvx` writes a request; Iridium drains it; atomic install/rollback host-tested, not pressed on device | T |

Open against the owner's report: "YouTube Music crashes when selecting sign in"
and "radio control isn't available". The extensions were installed at 2026-12-12
21:15Z, but no logged session shows the sign-in screen, the hypercall answered
or the Wi-Fi screen reached. Acceptance items, not closed bugs.

---

## 4. Rockbox for iPod Classic 6G/7G (`ipod6g`)

### 4.1 Standing

Rockbox calls the Classic port **stable**: "nearly all features work and battery
life is extremely good"; a dual-boot bootloader installs with Rockbox Utility
≥1.4.1 (W: `rockbox.org/wiki/IpodClassicPort.html`). A September 2026 commit
added hardware H.264 playback on `ipod6g` (W: commit `e0136bc7`).

### 4.2 What it expects

- Its own image: `rockbox.bin`, 745,876 B in the local 4.0 build, loaded flat at
  DRAM base, SP `0x22020000`; no resource volume. Fonts/themes live in
  `/.rockbox` (`docs/CLASSIC-6G-FIRMWARES.md`).
- Its own drivers for every block (clocking, VIC, I2C, GPIO/EINT, timers, DMA,
  wheel, PMU, codec, LCD, ATA, DWC2 USB, RTC, UART); the table is
  `docs/ROCKBOX-DRIVERS.md` §2. It drives the USB core **itself**, which makes a
  Rockbox boot the control when a disk is suspect and makes the setup-packet
  contract matter most here.

### 4.3 What works in vPod

Measured: Rockbox 6G boots, paints, takes wheel/keys, reads the real vPod disk,
and its own USB stack enumerates `05ac:1261` and serves a read-only disk through
the bridge (2026-12-12 15:57Z: Mac saw a 103.6 GB `IPOD` FAT32 volume and read
`iTunesDB` md5 `6d6539ac…`; guest `presents` advanced, no FATAL).

Not closed:

- The DWC2 setup-packet fix is built (`33b839a2…`) but **not deployed or
  re-tested**; the old build faults at `eadaead8` after enumeration.
- Wheel in Rockbox uses one count per detent, so the model overrides the
  Classic packetisation; a Rockbox run does not test the Classic decoder.
- Video: Rockbox 6G has H.264 hardware playback upstream; the local 4.0 build
  predates it, and no Rockbox video acceptance run exists.
- Recording and FM have no Classic hardware path; do not promise them. Plugins,
  themes and fonts are host-side file work once disk and input are stable.

---

## 5. Rockbox for iPod Video 5G / 5.5G (`ipodvideo`)

Standing: "Very stable", **lacking support for the video decoder chip** (W:
`rockbox.org/wiki/IpodPort.html`). Its readable drivers make the PP5022 machine
cheap to model, and it makes the same calls retail does
(`docs/ROCKBOX-DRIVERS.md` §3). vPod state: the PP5022 machine, ARC USB, WM8758,
BCM2722, ATA and dock UART are implemented; Rockbox 5G boots and the Video
retail path is the one that plays movies.

Gap: Rockbox does not use BCM2722, so "video in Rockbox" is a software-decode
question, not HAL work. The fork zips in the cache are Video builds and install
as `.rockbox/rockbox.ipod`; Classic builds are `rockbox.bin`+`.rockbox`, a
different shape (`docs/CLASSIC-6G-FIRMWARES.md`).

---

## 6. PodBox

A Rockbox rewrite by anthonyfletcher. It began as a RockPod fork, moved its base
to Rockbox in July 2026 and tracks upstream. It supports **Classic 6G/7G, Video
5G/5.5G, iPod 4G greyscale and photo/color** (W: `github.com/anthonyfletcher/podbox`,
notes 2026-12-13). It adds covers and artist photos beside every list, colours
from the playing album, listening statistics, lyrics, per-audiobook position,
eBooks and click-wheel games ("Arcade"), keeping Rockbox's playback, database
and plugin core.

Local state: **stale (Video-only in cache)**. The cache holds only
`podbox-ipodvideo-5g-2026-12-13.zip` (`Target: ipodvideo`, magic `ipvd`), so a
Classic offer needs the `rockbox-ipod6g.zip` release installed in the Classic
shape, then the same acceptance suite as Rockbox 6G. No PodBox build has run in
vPod. It is a Rockbox derivative (GPL-2.0): shipping the zip is fine, bundling
code needs the notice in `licenses/`. Grade: W/C.

## 7. RockPod

A Rockbox fork by nuxcodes for **Classic 6G/7G and Video 5G/5.5G** (W:
`github.com/nuxcodes/rockpod`, v5.5, 2026-08-01). It adds **MFi digital audio
over the dock, Classic only** (full iAP authentication, rate negotiation,
bit-perfect PCM to a DAC, DSP chain preserved), a rewritten seven-slide Cover
Flow, colours from the playing album, SSD/iFlash power management, codec
power-down, charger detection, held-button fixes, 48 kHz fixes, and USB audio on
Classic 6G only.

Local state: **stale (Video-only in cache)** — only `rockpod-ipodvideo-5g-v5.5.zip`
(`Target: ipodvideo`, magic `ipvd`) is in the cache; the Classic zip and its
digital-audio path are untested in vPod (while official Rockbox 4.0 zips *are*
cached locally for both `ipod6g` and `ipodvideo`). That digital-audio path is
strategically valuable: a second standards-based audio output, and it exercises
the dock/iAP model the car-stereo work already needs. Grade: W/C.

---

## 8. Loaders, adjacent firmware, and what not to port

| Body | Runs on Classic? | What it is | Plan relevance | Grade |
| --- | --- | --- | --- | --- |
| Apple bootloader / DFU | Yes | BootROM DFU `05ac:1223/1224/1225`, USB disk mode | Recovery path; the Y2's own flashing must never depend on it | C |
| Rockbox bootloader | Yes | Dual-boot loader; installs with Rockbox Utility | The supported second-boot path; `emCORE` is not needed | W |
| emCORE | Yes, but **deprecated for Classic** | freemyipod bootloader/UMSboot; DFU install | Historical; do not build a dependency on it. It is the reason a raw-memory/DFU toolchain exists | W |
| RepriseOS loader | Yes | Chooses Reprise/Apple/Rockbox by buttons | The model's boot-selection contract | C |
| iPodLinux (uClinux/podzilla) | **No** | Linux on 1G–5.5G, partial on 5G, never Classic | Do not port. Its value is historical device knowledge only | W |
| iPod nano 3G Rockbox & Retail (incl. Hackaday #173985 MLC NAND hack) | Shares S5L8702 | NAND+FTL, WM codec, own panel. Hackaday #173985 patches Nano 3G flash IDs/FTL geometry for TSOP-48 NAND swaps — not a Classic library-size unlock | Cheapest next guest after Classic; Classic 2.0.5 `osos.bin` REA shows ATA (`0x38700000`, 15+ refs) + MMC/CE-ATA (`0x38A00000`, `0x08360bc8`) with no NAND FMI driver (`"NAND FLASH DRIVE"` at `0x08130d20` is a 32 MiB stub; `"MaxTracks"` at `0x0814727c` is an XML plist key); library cap is 64 MiB DRAM (`VPOD_CLASSIC_RAM_MB` lifts to 96 MiB) and vPod ATA already has 0 ms spin-up | C (`docs/ROCKBOX-DRIVERS.md` §5) |

---

**Storage note (revision 6).** The Nano row is the only NAND driver in the set.
The Classic container parses a `NAND` tag (40-byte image entries, tag at
`+0x00`), but the Classic build has no FMI/VFL driver, so a NAND mode cannot
raise its library cap or speed its boot. The verdict, the addresses and the one
experiment that could reopen it are in `14-storage-model.md` §5. Do not cite
the Hackaday swap as a Classic unlock. Owner decision 17:25Z: Classic-only,
one ATA bridge over simulated volumes; the Nano track is parked.

## 9. The matrix

Legend: **Yes** works; **Part** missing a required piece; **No** absent; **n/a** not offered.

| | Retail 2.0.5 | RepriseOS 0.5.3 | Rockbox 6G | Rockbox 5G | PodBox | RockPod |
| --- | --- | --- | --- | --- | --- | --- |
| Boots in vPod | Yes (M) | Yes (M) | Yes (M) | Yes (C) | No (U) | No (U) |
| UI at 320x240 | Yes | Yes | Yes | Yes | untested | untested |
| Wheel / buttons | Part (compass; volume w/ track open) | Part (same) | Yes (C) | Yes (C) | untested | untested |
| MP3 | Yes (bridge) | Yes | Yes | Yes | Yes | Yes |
| AAC-LC | Yes (FAAD2) | Yes | Yes | Yes | Yes | Yes |
| ALAC / AIFF / WAV | **No** (bridge has no decoder) | **No** | Yes (software) | Yes | Yes | Yes |
| FLAC / Vorbis / Opus | n/a | n/a | Yes | Yes | Yes | Yes |
| Gapless / crossfade | guest | guest | Yes | Yes | Yes | Yes |
| EQ / DSP effects | guest + RVX | guest + RVX + `dsp` | Yes | Yes | Yes | Yes |
| Clicker | synthesized | synthesized | synthesized? (model) | model | model | model |
| Cover Flow | Yes (24 fps) | Yes (24 fps) | Yes (theme) | Yes | Yes | Yes |
| Video | Part (5.5G host path; Classic VPU absent) | Part | Part (upstream H.264; local build predates) | No decoder (W) | untested | untested |
| Photos | No (Classic path) | No | slideshow | slideshow | Yes | Yes |
| Games | Yes (encrypted signed) | Yes + eApp | plugins/DOOM | plugins/DOOM | Arcade | plugins |
| iPod database | Yes (v13) | Yes | own DB/tagcache | own DB | own DB | own DB |
| USB device stack | Part (TUR 2/04/01) | Part | Part (fix built, not deployed) | Part (older path) | untested | untested |
| Host sync | Part (Linux disk mode only) | Part | read-only export (M) | Part | untested | untested |
| USB audio out | n/a | n/a | Yes (upstream/RockPod claim) | No | No | Classic only (W) |
| Bluetooth / Wi-Fi | No | Part (RVX + hypercall to host) | No | No | No | No |
| Extensions / apps | No | RVX + eApp | plugins | plugins | plugins | plugins |
| FM / dock / iAP | Part (Video dock model) | Part (+ auth bypass) | accessory path | accessory path | accessory path | MFi digital audio |
| Sleep / resume | open | open | guest | guest | guest | guest |
| Clock / RTC | reads PMU `0x67..0x6a` at boot; BCD window never read | 2053 on the player; host counter trial | guest RTC | guest RTC | guest RTC | guest RTC |
| Battery / charging | measured curve | same | guest | guest | guest | guest |

The point of the table is not the checkmarks. It is that **no single firmware
gives the owner every column**, and vPod must carry several without pretending
one is another (`AGENTS.md` rule 2a). For the Rockbox-family rows, a codec or
plugin "Yes" is the upstream feature set, not a measured vPod run; only the
rows with an **M** elsewhere in this page are measured.

---

## 10. How to tell which family a fault belongs to

From `docs/CLASSIC-6G-FIRMWARES.md`:

| Reading | Family and state |
| --- | --- |
| `pc=08b3d750 cpsr=400000f3`, IRQs frozen | RepriseOS, panicked in its own handler |
| `pc=22003b70 cpsr=60000013`, IRQs climbing | retail or Reprise, healthy kernel idle |
| `pc=08083844`, ~110 K insn/s, sleep ≈ irq | Rockbox 6G, asleep waiting |
| Rockbox boots, Reprise panics | suspect the disk (resource partition/`]ih[`) |

A test that only passes for one guest is incomplete. Every shared-path fix needs
a second firmware or a synthetic host (AGENTS.md rule 2a).

---

## 11. What this means for the plan

The firmware-side gaps, in priority order. Each one has a firmware-level
acceptance gate, not a code milestone.

1. **Close retail/Reprise music playback end to end.** Decode MP3/AAC, prove Now
   Playing advances with real audio at jack, speaker and Bluetooth, and add
   ALAC/AIFF/WAV. Gate: 10 minutes, no underrun, microphone matches the source.
2. **Close the Classic library and database.** The real 103.5 GB view, `iTunesDB`
   v13 signing, artwork decode and play-count write-back must survive a reboot
   and a host sync. Gate: boot, play, change, reboot, re-read.
3. **Make the guest's own USB stack a repeatable host path.** Reprise/retail
   `TUR 2/04/01` and Rockbox's setup-packet fault are two spellings of the same
   missing contract. Gate: one Mac and one Linux host enumerate the guest,
   mount, write a file, read it back, eject. Linux disk mode is not a substitute.
4. **Close iTunes/Finder sync.** A sync that writes `iTunesDB` and tracks, then
   the guest enumerates them, then play counts return. Gate: one real Finder
   sync and one real Windows/iTunes sync, each with a before/after hash.
5. **Games.** Keep the encrypted signed path as the only path; fix the Spore
   crash; prove save data persists; bring up the eApp host for homebrew; do not
   ship a decrypted payload path.
6. **Video.** Model the Classic VPU/VideoCore handoff or serve the guest's own
   decoder; add movie audio. Gate: a Classic movie plays with sound from its list.
7. **Photos.** `Photo Database`, JPEG decode and the slideshow `ss_*` service.
   Gate: 100 photos, full-screen, next/previous, no black frame.
8. **Rockbox family breadth.** Deploy the Rockbox 6G USB fix; add PodBox and
   RockPod `ipod6g` builds; run the same acceptance suite for each; decide
   whether RockPod's MFi digital audio is a supported output. Gate: each body
   boots, plays, syncs, and survives a reboot.
9. **Input parity.** The 1.8-degree angle, correct diagonals, one-pixel volume
   steps, hold-to-accelerate, and games that read the wheel as a surface. Gate:
   eight compass positions and a slow volume sweep from the guest's own screen.
10. **Performance, thermal and power.** The guest is the limit (~24 fps Cover
   Flow, 1.95–2.01 s handlers per 2 s) and burns a core at idle. Gate: frame
   rate, temperature, 8 h suspend/resume, battery within 5 % of a real iPod.
11. **Extension surface.** Keep BT/Wi-Fi/YouTube behind RVX + host hypercalls;
   prove the sign-in screen, the Wi-Fi password handoff, the network-down
   screens, and the Apps (not Music) placement. Gate: a camera-confirmed
   session per extension with the network both up and down.

Do **not** port iPodLinux, and do not emulate the Classic's VideoCore when the
guest's own decoder handoff can be served: neither closes a row above.
