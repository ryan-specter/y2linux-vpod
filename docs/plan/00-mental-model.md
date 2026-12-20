# The mental model

The shortest accurate description of the whole system, from the panel to the
host. Detail lives in the companion files; this one is what you hold in your
head while you work.

If this page and a measured trace disagree, the trace wins and this page is
fixed.

---

## 1. What we are building

The Y2 is a Linux handheld: MediaTek SoC, 480x360 panel, wheel, side buttons,
Wi-Fi, Bluetooth, FM tuner, SD card, speaker, 3.5 mm jack, USB-C.

Iridium is a Linux distribution for it. A **vPod** is the package that runs an
iPod firmware natively on that hardware:

- the guest firmware image, unmodified (or a signed patch set such as RepriseOS),
- a hardware model for the machine that firmware expects (PP502x or S5L8702),
- a virtual disk built from a real iPod volume,
- a display path that presents the guest's 320x240 frames on the 480x360 panel,
- a USB path that lets the guest's own stack, or Linux on its behalf, face a
  computer,
- Linux services for the things the iPod never had (Wi-Fi, Bluetooth, YouTube).

The measure of success is behavioural: the same bytes on the wire, the same
pixels on the panel, the same sound in the air, the same files on the disk as the
real device. Not "the emulator implements a feature".

### 1.1 What "replace a real iPod Classic" means

A person must be able to use the Y2 for a week and not miss the iPod:

1. **Boot and resume** to the same screen they left, in about the same time.
2. **Browse and play** the whole library: artists, albums, songs, genres,
   composers, playlists, shuffle, repeat, gapless, ratings, play counts.
3. **Hear it** at the right volume on speaker, headphones and Bluetooth, with
   the clicker at a realistic level, and no hiss, pop or underrun.
4. **Sync it** with iTunes/Finder/Music on a Mac and with Apple Devices/iTunes on
   Windows, including photos, videos, podcasts and audiobooks.
5. **Use the extras**: clock, alarms, stopwatch, notes, calendar, contacts,
   games, videos, photos, radio, screen lock, brightness, EQ, volume limit.
6. **Sleep and charge** like a device: suspend on idle, wake on input, correct
   battery gauge, no heat in a pocket.
7. **Run the other firmwares** people actually use: Rockbox 6G and Video,
   PodBox, RockPod, RepriseOS — each with its own look and its own features.
8. **Do the new things** without breaking the old ones: Wi-Fi settings,
   Bluetooth audio, YouTube Music, all inside the guest UI, with graceful
   network-down screens.

Anything less is a milestone, not the goal.

---

## 2. The two machines inside the machine

The iPod family spans two completely different SoCs. The vPod carries both.

| | iPod Video 5G/5.5G | iPod Classic 6G/7G |
|---|---|---|
| SoC | PortalPlayer PP5022 (2x ARM7TDMI) | Samsung S5L8702 (ARM926EJ-S) |
| RAM | 32 or 64 MiB | 64 MiB |
| Display | 320x240 RGB565, BCM2722 video | 320x240 RGB565, DISP compositor +VideoCore |
| Audio | WM8758 codec, I2S | CS42L55 codec, I2S, SM1/MeCCA DSP |
| Storage | 1.8" ATA (PATA) | 1.8" ATA, later 6G uses CE-ATA? (verify per model) |
| PMU | PCF50605 | PCF50635/36 |
| USB | ARC/ChipIdea OTG | Samsung DWC2 OTG |
| Wheel | GPIO quadrature + buttons | SPT5115S controller over I2C, 8051 firmware |
| Target in vPod | `ipodvideo` (Rockbox), retail 1.3 | `ipod6g` (Rockbox), retail 2.0.5, Reprise |

A guest is not "an app". It is a full OS that owns the CPU, talks to MMIO
registers, drives DMA, and expects interrupts at real times. The model must be
faithful enough that the guest's own drivers work unmodified.

**Consequence:** the two families share the Linux services (disk, panel, audio
route, USB port, power) but not the device models. A fix in `s5l8702.c` does not
help `pp5022` code and vice versa. The shared layer is `cpu.c`, `machine.c`,
`frameout.c`, `vdisk.c`, the front end and the USB bridge.

---

## 3. The layer map

```
 owner / agents / council / mailbox / git / journal
                         |
 ==================== Linux (Y2Linux) ====================
  conduit + selector      front end (podium-emulator)
  podium-usbd/usb/msc     podium-drive   podium-library
  podium-video            podium-radio   platform (Wi-Fi/BT/PMU)
                         |
        raw-gadget | mmap | ALSA | DRM | input | sysfs
                         |
 ============== compatibility layer (firmware/runner) ==============
  cpu.c  machine.c  frameout.c  vdisk.c  hle.c  overlay
  s5l8702.c (Classic)      pp5022*.c / ipodvideo (Video)
  dev_dwc2.c  dev_arc.c  usb_bridge*.c  dev_i2s.c  dev_i2c.c
                         |
              the guest's own unmodified code
                         |
 ================ guest firmware ================
  retail 2.0.5 | RepriseOS | Rockbox 6G | Rockbox Video |
  PodBox | RockPod | (eApp/RVX payloads on top of retail)
```

Key entry points:

| Area | File |
|---|---|
| Classic machine and devices | `firmware/runner/s5l8702.c` |
| Neutral spine | `firmware/runner/cpu.c`, `machine.c`, `frameout.c` |
| Hooks / paravirtual calls | `firmware/runner/hle.c` |
| Disk view and overlay | `firmware/runner/vdisk.c`, `poc/podium-drive` |
| USB device model | `firmware/runner/dev_dwc2.c`, `dev_arc.c` |
| USB to the host | `firmware/runner/usb_bridge*.c`, `poc/podium-usbd` |
| Audio out | `firmware/runner/dev_i2s.c`, `poc/podium-emulator.c` |
| Front end / input / menu | `firmware/poc/podium-emulator.c` |
| Boot and repair | `firmware/poc/podium-conduit.c`, `S90conduit`, `iridium-repair` |
| Host sync | `firmware/poc/podium-usb`, `podium-msc.c`, `tools/ipod-sync/` |

---

## 4. The guest lifecycle

Every family follows the same shape, with different details.

```
power on -> conduit -> front end -> choose mode -> load guest image
   -> seed machine state -> guest boots -> interactive
   -> USB attach -> guest stack or Linux disk mode -> host
   -> idle -> guest sleep / host suspend
   -> Quick Menu > Shut down iPod -> exit to selector (or wedge; see gaps)
```

1. **Conduit** (`S90conduit`, `podium-conduit`) prepares the disk, checks the
   overlay, starts the front end and keeps repair honest.
2. **Front end** (`podium-emulator`) builds the machine, maps the disk view,
   opens the panel and audio, and starts `runner-y2` with the right image and
   per-firmware wheel/panel settings.
3. **Runner** loads the guest segments, seeds the boot state the bootloader
   would have left, and runs until exit.
4. **Guest** brings up its own drivers, mounts its disk, draws its UI.
5. **USB attach** is the hard fork: either the guest's USB stack talks to the
   real port through the bridge, or the guest is stopped and Linux presents the
   disk. Both are supported; they must never fight for the port.
6. **Exit** returns to the selector and must leave the disk consistent.

**The disk is the shared state.** Two writers corrupt FAT/HFS+. The rule is one
owner at a time: guest, or host, never both. The "guest-session broker" (pause,
snapshot, host write, verify, resume) is the designed answer and is not built.

---

## 5. The contracts

Each subsystem is a contract between what the guest expects and what Linux can
give. A bug belongs to the contract, not to a firmware name.

### 5.1 CPU, MMIO and interrupts

- The guest runs natively on the Y2's ARMv7 core (ARM926 code is compatible).
- Privileged instructions and device pages are trapped or hooked. The hot path
  (interrupt mask, timer) uses paravirtual stubs, not signals, where possible.
- The VIC model must deliver the level/edge semantics the guest's handlers
  expect. A missed acknowledge becomes a storm; a wrong level becomes a hang.
- The guest's own threads and RTXC scheduler run as guest code. Linux must not
  preempt the guest in a way the guest can see, except at the trap boundary.

**Known traps:** EDGEIC acknowledge semantics (wheel ISR read one packet late),
VIC0 line 18 for the DSP, line 19 for USB, line 23 for Rockbox's wheel.

### 5.2 Memory and MMU

- The guest expects its physical map: IRAM, DRAM, device windows.
- The Classic OS builds a first-level table and maps virtual `0x18000000` onto
  `0x0BF00000` for DRAM-backed game sections. The model must follow the guest's
  table, not assume identity mapping (`s5l8702_ram_ptr`).
- Cache and TLB behaviour must be modelled where the guest depends on it
  (invalidate after a mapping change; write-back before DMA).

### 5.3 Storage

A vPod disk is a **whole disk**, not a filesystem:

```
Windows/MBR layout                 Mac/APM layout
0     MBR, type-0 @63              0     'ER' driver descriptor
63    firmware (guard window)      1     'PM' map, entry 1 = 1..63
32768 FAT32 "IPOD"                 2     Apple_MDFW @63 (firmware)
                                   3     Apple_HFS "IPOD" @262208
```

- `firmware/runner/fwguard.h` refuses any write that overlaps the firmware area.
  This is why a whole-disk Mac erase is refused, and why a host format of the
  volume is safe.
- The guest sees ATA (PATA) or CE-ATA depending on model; the model serves
  sectors from the backing file/partition, with a RAM overlay for writes when the
  source is read-only.
- The real library view is a full-size sparse map of the 103.5 GB volume:
  MBR and firmware from the IPSW, data from the card. Writes go to the overlay.
- Linux can also mount the volume (HFS+ read-only, FAT32 read-write) for Reborn,
  the desktop, MTP and the library service.

### 5.4 Display and frame pacing

- The guest draws into its own framebuffer/compositor. On Classic, DISP layers
  live in DRAM; the OS writes layer registers per frame but does not always
  trigger a frame-end.
- `disp_compose()` samples the live registers. If it samples mid-update, the
  panel shows a white or half-composed frame. The fix is to present only a stable
  state (or hold the last good frame), not to slow the guest.
- The front end scales 320x240 to 480x360. Scaling must be one pass, on the GPU
  where possible, and must not add a frame of latency.
- Frame evidence is the runner's `presents` counter plus `gt` (guest time), and a
  panel or camera frame. Impressions are not evidence.

**Target:** 30 fps in lists and Cover Flow under the runner's cap, no white
frame, transitions that match a real iPod's pacing.

### 5.5 Audio

The chain on Classic:

```
file -> guest reader -> guest decoder job -> DSP block 0x38500000
     -> IRAM ring slot -> guest I2S DMA -> CS42L55 -> speaker/jack/BT
```

The model's job is to answer the DSP contract, not to replace the guest's
pipeline:

- The OS posts one compressed frame per job and reads one slot back.
- The runner decodes MPEG (minimp3) and AAC (FAAD2), fills the slot, and lets
  the guest's own I2S path carry PCM to ALSA.
- Volume: the guest's SetVolume calls the output setter twice (user level, then
  fade stage). Only channel 0 may reach the host; channel 1 is the guest's fade.
- The clicker is a separate piezo-like tick, generated by the model, mixed
  outside EQ/compressor, at a fixed post-volume gain, muted only by the guest's
  clicker mode (Off / Speaker / Headphones / Both). It must not get louder when
  the music does.

Rockbox is simpler: its own codec and DSP produce PCM, its CS42L55/WM8758 driver
writes the codec, and the model only needs to move I2S samples and codec
registers faithfully.

**Target:** 10 minutes of real music with no underrun, measured by microphone,
at a low level, on each route.

### 5.6 Input

The wheel is the most visible contract and the most fragile.

**Electrical:** Classic uses a SPT5115S controller (8051 firmware) over I2C. The
stock firmware reports a tick only when the finger crosses one of eight 45°
borders; better drivers patch the firmware to report a pad mask and touch angle,
and add a kernel driver. Rockbox reads its own GPIO/I2C wheel and needs a small
accumulated delta.

**Guest-side decoding (Classic):** the OS decoder at `0x08093718` turns counts
into a delta and a touch bit. The UI reads it through `0x080dae38` /
`0x080d1a78`. Lists consume a fixed number of counts per row; volume consumes a
different number per step; Cover Flow another. The numbers differ by screen
(6, 8, 12, 24 and 2 appear in the code and docs) and **only one set has been run
on the device**. Settle the per-screen divisors before changing packetisation.

**Target mapping:** Next zone moves right, Previous left, Play/Pause down,
Menu/Back up, and the eight positions blend (NE between Next and Menu, etc.).
The mapping lives in one place (`iridium-wheel-pad.h` / the front end's wheel
config), not at call sites.

**Packetisation:** a detent must move exactly one row in a list, one cover in
Cover Flow, and a small, smooth step in volume. A touch begins with a dead zone;
the model must not lose its counts.

### 5.7 USB

Two strategies, one port:

1. **Guest stack through the bridge.** The guest enumerates, answers SCSI and
   owns the cable; Linux forwards the DWC2/ARC controller to the real port via
   raw-gadget. This is the authentic path and the only one that can sync while
   the guest runs.
2. **Linux disk mode.** The guest stops (or yields the disk) and `podium-usb`
   exports the volume with the captured identity. This works and is proven; it
   is not the same as the guest owning USB.

The bridge must forward the guest's descriptors and interfaces unchanged (it may
drop a function the controller cannot serve, never invent one). Identity is four
things that must agree: USB descriptor, SCSI INQUIRY, EVPD Checkpoint pages, and
the volume's `SysInfo`/`SysInfoExtended`.

**Known fault:** the Classic's media arbiter never releases the disk to its own
USB client, so TEST UNIT READY returns `02/04/01` forever. Do not answer SCSI on
the guest's behalf; find the holder and the event it waits for.

### 5.8 Power, PMU and thermal

- The PMU model answers voltage, charger, accessory ID and cable state. Channel 7
  is the dock accessory ID: it must read "nothing attached", or the OS thinks an
  accessory is present and refuses playback.
- The battery curve must cross the OS's low-battery gate at the right percentage.
- Charging state must reach the UI (the bolt icon) through the guest's own path.
- Idle: the guest's idle loop must become host sleep, or the player burns a core
  and runs hot. The kernel trip is 80 °C; `podium-thermal` caps the guest.

### 5.9 Time

The guest RTC and the host clock must agree. A host sets the iPod clock over USB
(WRITE BUFFER, a 12-byte payload); the model must accept it. A wrong clock breaks
"recently added", alarms and calendar.

### 5.10 Accessories

The 30-pin dock is USB + UART + audio + power. The model answers the accessory
protocol (iAP) for FM remotes and car stereos. This is emulation of the
*accessory*, not of the iPod; PodEmu is the reference for the wire.

### 5.11 Networking and Bluetooth

The guest firmware has no network stack. The vPod adds it at the edge:

- An RVX extension injects Settings rows (Wi-Fi, Bluetooth) and screens.
- The extension talks to a **host service** through a hypercall/mailbox ABI.
- Linux owns the radio (wpa_supplicant, BlueZ), the credentials and the state.
- The guest UI only renders and sends intents; it must handle "not connected"
  and "radio unavailable" without crashing.

The same pattern carries YouTube Music: an eApp front-end plus a Linux host
daemon that does OAuth device-code sign-in, library fetch and downloads.

---

## 6. The firmware families

Full detail in `02-firmware-matrix.md`, `03-rockbox-internals.md` and
`04-retail-and-reprise-internals.md`. What matters for planning:

| Family | What it is | What it needs from us | Current status |
|---|---|---|---|
| Retail 2.0.5 | Apple's Classic OS, encrypted, signed | S5L8702 model, DSP, DISP, DWC2, PMU | boots, menus, games; audio/sync/video open |
| RepriseOS | Retail body + signed payload (RVX, eApps) | same, plus hook/extension surface | boots; extensions crash |
| Rockbox `ipod6g` | Open firmware for Classic | CS42L55, I2C wheel, PMU, USB | boots; USB broken; wheel contract 4 counts |
| Rockbox `ipodvideo` | Open firmware for 5G/5.5G | PP5022, WM8758, ARC USB | the older, more mature path |
| PodBox | Rockbox fork, Video-first | as Rockbox, plus its own UI | local builds are Video-only |
| RockPod | Rockbox fork with MFi digital audio | as Rockbox + MFi | not tested on Classic |
| emCORE/iPodLinux | Historical Linux on iPod | not a target | knowledge only |

A fix must be tested on every family that shares the path. A test that passes
for one guest is incomplete.

---

## 7. Library and sync

The guest and the host share one disk. The model of a successful sync:

```
host library -> iTunes/Finder -> USB MSC -> volume (iTunesDB, Music, Artwork)
             -> guest reads the same bytes -> play counts written back -> host
```

The hard parts are not the file copy:

- **Database version and signature.** v13 is what 2.0.5 reads; libgpod upgrades
  to v48/0x30 and the guest may reject it. The hash scheme (`hash58` vs `hash72`)
  must be settled against the unit's own database before any writer changes.
- **Disk ownership.** The retail arbiter holds the disk. The host cannot write
  while the guest does. The guest-session broker is the answer.
- **Identity and mount gate.** macOS needs `iTunesPrefs` with disk-use enabled
  and a coherent Checkpoint/SysInfo; otherwise it ejects the volume.
- **Writeback.** Play counts and ratings go back on eject; a rebuild by
  `podium-library` must never race a host.

Full ladder, experiments and risks: `05-sync-and-library.md`.

---

## 8. Extensions

RepriseOS is retail 2.0.5 plus a payload. Two extension kinds:

- **RVX**: a C module in `/Reprise/Extensions/`, with rows, settings and hooks.
  It can patch the OS, draw in its UI, and call the host through our ABI.
- **eApp**: a flat image (≤1 MiB) with a 55x55 icon, a `Manifest.plist`, a
  framebuffer callback, and a data folder. No network API.

The rule for new features: **the guest UI is the product surface; Linux is the
engine.** Wi-Fi, Bluetooth and YouTube Music are host services with a thin guest
front-end. That keeps credentials and radio code out of the guest, survives guest
crashes, and lets the same screen work on Rockbox later.

Placement matters: YouTube Music belongs in **Apps**, not Music. A not-signed-in
screen must offer "Go to Wi-Fi" and explain the state, in the visual language of
the OS's own "Refreshing Library" / "Connected" panels.

---

## 9. The lab

The Mac is the test instrument:

- **Camera** sees the Y2's panel and the room; it is the only proof of what an
  owner sees.
- **Microphone** hears the speaker and the headphones; it is the only proof of
  what an owner hears.
- **USB** gives the host path (Finder, iTunes, disk mode, packet capture).
- **Wi-Fi SSH** gives command and log access that survives the guest owning USB.
- **A real iPod Classic** is the side-by-side baseline.

The ladder is host test -> headless guest -> device panel -> camera/mic ->
human. Each rung proves less than the one above it and more than the one below.
The rules, commands and evidence format are in `07-validation-lab.md` and
`08-agent-protocol.md`.

**The dogfood rule:** a change is not done because it builds, because a unit test
passes, or because a log looks right. Drive the feature on the player through the
same input an owner uses, and confirm the result the way an owner perceives it.

---

## 10. Truth ledger

Statuses: **LIVE** (seen on the player, dated), **HOST** (host test only),
**STATIC** (read from code/binary), **OWNER** (owner-reported), **UNKNOWN**.
A row without a date is a hypothesis.

| Claim | Status | Evidence |
|---|---|---|
| Retail boot to main menu under conduit | LIVE 2026-12-13 | `evidence/reprise-acceptance-20261213/boot-main-menu.png` |
| Menu/Clock with no white pane for 30 s | LIVE 2026-12-13 | `clockon-0/30.png` |
| Cover Flow ~24 fps | LIVE 2026-12-13 | presents/gt pairs in evidence README |
| Eight compass zones + blend | HOST + camera | `evidence/wheel-compass-20261213/` |
| Volume 1 px steps | HOST only | `test-wheel-direction.sh` (guest blocked) |
| Real library lists 148 tracks | LIVE | handoff 05:40Z |
| Re-signed v13 DB accepted | LIVE 2026-12-13 | commit `da1dfe0` |
| Encrypted games run | LIVE 2026-12-12 | Asphalt 4, Tetris |
| Decrypted games refused | LIVE | OS signature check |
| Music audible on speaker | UNKNOWN | no mic pass |
| MP3/AAC decode | HOST + bytes | `test-s5l8702`, ALSA running |
| ALAC/WAV/AIFF/gapless | NONE | no decoder |
| Video/photo/slideshow on Classic | NONE | not built |
| Guest USB mass storage | FAIL | `TUR 02/04/01` |
| Finder/iTunes library sync | NEVER | no run |
| Linux disk mode + Mac mount | LIVE | handoff 16:12Z |
| Rockbox 6G boot | LIVE | earlier sessions |
| Rockbox 6G USB | FAIL | setup packet fault |
| Bluetooth/Wi-Fi rows | OWNER fail | "radio control isn't available" |
| YouTube Music sign-in | OWNER crash | — |
| Idle CPU/thermal | LIVE bad | ~1 core, 54–62 °C |
| Sleep/resume | PARTIAL | guest sleeps, host does not |

---

## 11. Glossary

- **vPod**: the guest firmware plus the model, disk, display and USB around it.
- **Runner**: `runner-y2`, the ARM program that executes the guest.
- **Front end**: `podium-emulator`, the Linux program that starts the runner,
  draws the panel, routes audio and input.
- **Conduit**: the boot/repair service that prepares and launches the front end.
- **HAL**: the device models the guest sees (`firmware/runner/`).
- **RVX**: a RepriseOS extension module.
- **eApp**: a RepriseOS flat application.
- **HLE**: high-level emulation — answering a guest call or register contract
  instead of emulating the silicon behind it.
- **DSP**: the Classic's SM1/MeCCA audio block at `0x38500000`.
- **DISP**: the Classic's display compositor.
- **Full view**: the whole-disk sparse map of the owner's real iPod volume.
- **Gate**: a measured result that must be true before the next phase starts.
