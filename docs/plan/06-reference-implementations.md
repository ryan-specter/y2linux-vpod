# Reference implementations: what each one proves, and what vPod may take

Status: survey, 2026-12-14. Owner-authorised exception to `AGENTS.md` §1: this
folder may name reference projects. Product docs, code, comments, UI strings and
commit messages must not.

The question this file answers is not "which emulator is best". It is: **for each
subsystem, which existing project is the cheapest trustworthy oracle, and what may
we legally and technically take from it?**

`vpod-linux` ships a GPL-2.0 runner (`README.md`: derived from retailos-y1,
GPL-2.0). That fixes the licence boundary:

- **GPL-2.0 / MIT / LGPL:** code may be linked or ported with attribution.
- **GPL-3.0:** code may not be linked into a GPL-2.0-only work. Use it as a
  separate tool or as knowledge, unless this project relicenses.
- **No licence file / custom non-commercial:** knowledge only. Do not copy code.

A fact about hardware is not copyrightable. A register sequence, a packet layout
and a measured timing can be restated. Code, comments and tables cannot be copied
without the licence.

---

## At a glance

| Project | Kind | Target | Licence | Runs today | Best at |
|---|---|---|---|---|---|
| qemu-ipod-classic | full-system emulator (QEMU fork) | Classic 6G (S5L8702), Video 5G (PP5022C) | GPL-2.0 | Retail 6G with music, 5G to menus, Rockbox 5G menu | S5L8702 devices, compositor, audio DSP contract |
| clicky | full-system emulator (Rust) | PP5020/PP5022 iPods | none found in tree | RetailOS, Rockbox, iPodLinux on several models | PP502x device semantics, diagnostics coverage |
| ipod-emulator | full-system emulator (Rust, from scratch) | Video 5.5G (PP5022) | GPL-3.0 | RetailOS, Rockbox, diagnostics; Brick playable | PP502x oracle, bypass-ledger discipline, boot matrix |
| retailos-y1 | native HLE runner | Video 5G/5.5G on Y1 (ARMv7) | GPL-2.0 | plays music on Y1 | the vPod runner's own ancestry: trap model, audio/IPC |
| nugget-y1 | Linux-hosted Rockbox + liby1 | Y1 (MT6572) | MIT | Rockbox, BT, iPod 5.5G USB mode | Linux USB gadget identity, iTunesDB in Rockbox |
| fliwheel | HLE game runtime | 5G + nano eApps | GPL-3.0 | 63 5G + 49 nano games to gameplay | eApp/OpenGLES HLE, wheel touch, agent control channel |
| wInd3x | DFU exploit + tools | Classic 6G, nano 3–7G | GPL-2.0 | haxed DFU, decrypt, dump, CFW | getting and decrypting `osos` |
| S5Late | DFU exploit | nano 7G (offsets) | GPL-2.0 | hax + load unsigned image | minimal DFU image path |
| emCORE / freemyipod | bootloader + tools | Classic 6G, nano | GPL-2.0 | install, USB, AES decrypt | on-device AES decryption, NAND layout |
| iPodLinux / podzilla2 | Linux port + app framework | 1G–5G | GPL-2.0 | historical | hardware docs, `sysinfo_t`, module model |
| PodEmu | 30-pin accessory emulator | Android phone as iPod | GPL-3.0 | car/head-unit control | iAP/serial accessory behaviour |
| Classy | Android launcher + wheel firmware | Y1/Y2 | custom, non-commercial | wheel pads, games, BT/Wi-Fi | the Y2 wheel controller, host-side |
| ipod-classic-firmware-research | RE notes + patch | Classic 6G | see repo | n/a | S5L8702 architecture, decryption guide |
| RepriseOS / RevisionOS | custom firmware for real Classic | Classic 2.0.5 | GPL-3.0 (extensions) | on hardware | the guest's extension and eApp model |
| libgpod / podnak | host libraries | iTunesDB / iPod protocol | LGPL / see repo | everywhere | database format and sync semantics |

---

## 1. qemu-ipod-classic — the S5L8702 device oracle

**What it is.** A QEMU 8.2 fork (from a qemu-ios branch) adding two machines:
`iPod-Classic` (Samsung S5L8702, ARM926EJ-S) and `iPod-Video` (PortalPlayer
PP5022C). It loads a decrypted `osos` raw at `0x08000000` and reproduces what the
boot ROM left in memory by hand; it does not emulate the boot ROM. Read
`README.md`, `wiki/02-s5l8702-hardware.md`, `wiki/19`, `wiki/20`.

**What it models.** `hw/arm/ipod_classic/`: SDRAM and IRAM0/1 with the address-0
alias, VIC0/VIC1, clock block, timers, GPIO, I2C, PCF50635 PMU, CS42L55 codec,
ATA, display pipe + LCD, clickwheel, two PL080 DMA controllers, I2S, SHA-1
accelerator and the SM1 audio engine. `hw/arm/ipod_video/`: PP5022C, interrupt
controller, DMA, IDE, I2C, PCF50605, BCM video protocol.

**What it proves.**

- Retail 2.0.5 boots to the main menu and **plays music through the guest's own
  render pump, DMA and I2S**; the host decodes MP3 only where the on-chip DSP
  would. Captured I2S is 77–80 % non-silent.
- The compositor is **front-to-back with source-over alpha**, not back-to-front.
  The player UI was always drawn; a back-to-front order and a dropped alpha
  channel hid it. This is a directly reusable fact for the vPod white-panel and
  layer bugs.
- The audio engine keeps state in IRAM and publishes buffer geometry; it is not
  a register file. The render pump went from 8 activations to 1343 at ~20/s
  (44.1 kHz slot cadence) once the model wrote memory back.
- The battery ADC was correct; the missing piece was the charger-present signal.
- Navigation: wheel, SELECT, MENU, prev/next, play/pause; a real `iTunesDB` on a
  FAT32 volume built by its tools.

**What it does not do.** No USB, NAND, CE-ATA or RTC. Elapsed time stays 0:00;
pause does not resume; a track change gives a burst then silence. Every audio and
display fix sits behind an environment flag; the default build is unchanged.
VideoCore is a protocol model, not a CPU. The wheel does not move the 5G
retailOS language screen (measured, undiagnosed). The wiki is Spanish.

**What vPod takes.** Device semantics for S5L8702 (already the same family of
models in `firmware/runner/s5l8702.c`), the compositor order/alpha rule, the SM1
slot geometry and render-pump contract, and the PMU charger bit. The QEMU C files
are GPL-2.0 and could be ported with headers, but vPod's models are already
further along on USB and games; port knowledge, not files.

**Risk.** A QEMU device model is shaped around one driver. Two of its constants
are explicitly `ASSUMED`. Never treat a QEMU-only value as hardware truth.

---

## 2. clicky — the PP502x reference, but not a licence to copy

**What it is.** A Rust click-wheel iPod emulator. Interpreter, memory
interconnect, LCD, ATA block device, timers, I2C, RTC, audio (partial), clickwheel.
It boots RetailOS, Rockbox and iPodLinux on PP5020 models, and runs Apple's
service diagnostics with a per-test status table (`STATUS.md`).

**Why it matters even though vPod targets S5L8702.** The PP502x path (Video,
PodBox, RockPod) needs exactly the device set clicky documents: dual ARM7TDMI
cores, the COP mailbox, cache behaviour, the LCD controller, ATA-2, the power
chip. Its `docs/` and `resources/` corpus is the clearest independent description
of the PP5020 memory map after Rockbox itself.

**What it does not do.** USB is explicitly deferred ("a huge rabbit hole"),
audio is late and partial, and the project says it is not ready for general use.
Cache effects are deliberately not modelled.

**Licence.** No `LICENSE` file and no `license` field in the root or core
`Cargo.toml` were found in the local tree. Absent a licence, default copyright
applies: **knowledge only, no code**.

**What vPod takes.** Register facts and test recipes for PP502x; the diagnostics
checklist as a device acceptance list; its confirmation that two independent
implementations can agree on the undocumented bits (it and ipod-emulator found
the same two register bits by different methods on different SoC revisions).

---

## 3. ipod-emulator — the PP502x oracle and the honesty model

**What it is.** A from-scratch ARM7TDMI/PP5022 machine (not QEMU) that boots
Apple's real Video 5.5G firmware from the reset vector, plus Rockbox 4.0,
`ipodloader2` and iPodLinux. It synthesises a NOR boot ROM from a 197-row model
table or accepts a real dump, fetches and verifies Apple IPSWs, builds a drive,
and exposes boot/install/trace tools (`tools/ipod-machine`, `ipod-boot`,
`ipod-film`, `ipod-inspect`, `eapp-inspect`).

**What it proves.**

- RetailOS 5.5G **formats its own FAT32 volume, draws its menus, takes wheel
  input and plays Brick**; Rockbox reaches its menu, Doom runs and is played.
- A second and third OS stack find device-model bugs that one stack cannot. Three
  concrete examples: Rockbox reads the ADC once and never polls (so a
  two-transfer-completion model powered the machine off); Rockbox arms the wheel
  receiver its own way (the model only answered Apple's opcode); `ipodloader2`
  reads the chip-id register and needs byte 16 = `'2'`.
- Its `research/04-bypass-ledger.md` is the best available template for honest
  emulation: every shortcut has a status, a "live in" location and a retirement
  condition.
- Its 1.0 definition is a model for an acceptance gate: Apple menus, music,
  video, built-in games, settings persistence; Rockbox audio and plugins;
  iPodLinux usable; no active bypasses; real-time cold boot.

**What it does not do.** `ipod-emulator-dev` models WM8758 (`hw/wm8758.rs`),
PP5022 I2S audio sink (`hw/audio.rs`), and the Piezo clicker (`hw/piezo.rs`),
though it has no USB (no disk mode or restore), runs roughly a quarter of real
time headless, iPodLinux stalls in userland, and VideoCore GL is unexecuted.

**Licence.** GPL-3.0. Cannot be linked into the GPL-2.0 runner. A separate
process is defensible aggregation, but do not rely on that without counsel.

**What vPod takes.** The bypass ledger and boot-matrix discipline; the PP502x
device facts; the "two stacks disagree, the disagreement names the hardware"
method. For the PP502x path (Rockbox 5G/PodBox) this is the first oracle to run
before changing a model.

---

## 4. retailos-y1 — the runner's ancestor and the native-execution proof

**What it is.** An Android app plus a root native runner for the Y1 (MT6572,
Cortex-A7). The iPod 5.5G PP5022 firmware's ARM code **runs natively**; only
privileged instructions, devices, IRQs, the second core and time are modelled.
The app supplies keys, battery and display, receives PCM on stdout and frames on
a FIFO, and hibernates with a snapshot on SIGTERM.

**What it proves.**

- ARMv7 executes ARMv4T firmware without translation, and on a 1 GHz Y1 that is
  the difference between a 5-minute first frame (QEMU) and ~18 s, with real-time
  music.
- A signal-handler trap layer is a practical device-model boundary for a closed
  firmware: the guest is a normal Linux process, and each faulting access is
  decoded and applied.
- The whole delivery shape vPod uses (IPSW ingest, `iTunesDB`/`ArtworkDB` writer,
  manifest mapping iPod paths to host files, PCM pipe, frame FIFO, hibernate)
  works on a cheap handheld.

**What it does not do.** It is 5G/5.5G only, has input delay, and does not model
USB or the Classic. Its `iTunesDB` writer is minimal (one master playlist, no
smart playlists).

**Licence.** GPL-2.0. This is the one project whose code is already inside vPod;
keep the header and `licenses/THIRD-PARTY.md` entry intact.

**What vPod takes.** Already the trap/runner architecture. Still worth mining:
its IPSW layout handling (5G 512-byte vs 5.5G 2048-byte headers, `+0x600`), its
`ArtworkDB`/`.ithmb` writer, and its A/V channel split.

---

## 5. nugget-y1 — the Linux-side iPod identity and sync oracle

**What it is.** A minimal Linux (kernel 3.4.67) for the Y1 that boots Rockbox as
PID 1, with `liby1` for audio (`/dev/eac`), Bluetooth (A2DP/SBC/AAC), power and
storage. It also implements an **iPod 5.5G USB mode**: a gadget with
`05ac:1209`, single LUN, config 2 and an EVPD identity provided by
`ipod_vpd.ko`, plus native `iTunesDB`, `ArtworkDB`, `.ithmb`, `Play Counts` and
`OTGPlaylistInfo` readers/writers inside Rockbox.

**What it proves.**

- A Linux gadget can present an identity convincing enough for iTunes, Finder,
  libgpod, Foobar2000 `foo_dop`, MediaMonkey and Clementine, and let Rockbox read
  the same database in RAM without translated side files.
- The bidirectional model: host writes `iTunesDB`; guest writes play counts,
  ratings, bookmarks and OTG playlists back on play/rate/favourite.
- Bluetooth audio and Wi-Fi on the same class of MediaTek handheld are solved
  problems, including the `/dev/stpwmt` / `/dev/stpbt` CONNSYS path.

**What it does not do.** It is Rockbox, not retail OS; it spoofs a 5.5G, not a
Classic; it does not run Apple's firmware.

**Licence.** MIT. Design and code are compatible with vPod.

**What vPod takes.** The USB EVPD identity shape, the config-2/single-LUN
choice, the exact host matrix and the read/write split for play counts. Compare
with `docs/USB-SYNC.md` before changing `podium-usb`; nugget-y1 is evidence that
the host side can be satisfied by a Linux gadget without a guest in the loop.

---

## 6. fliwheel — the eApp runtime oracle

**What it is.** A Rust runtime that loads an iPod click-wheel game executable,
runs its ARM code, and high-level-emulates what the game expects: OpenGLES,
audio, file I/O, the wheel and the framework. It has a library launcher, a web
server for phones, and a local control socket (`fliwheel-ctl`) that applies
presses at guest frame boundaries.

**What it proves.**

- All 63 5G game builds and all 49 nano/Classic builds reach real gameplay; the
  5G build imports one framework table and the nano build another, compiled for
  ARMv5.
- A game reads the **finger position**, not only rotation: the wheel needs both
  a press mode and a touch mode.
- A deterministic control channel at frame boundaries is the right way for an
  agent to play a game without synthesising host key events.

**What it does not do.** It is not a full iPod: no OS, no music library, no USB.
It HLEs the frameworks rather than modelling the hardware.

**Licence.** GPL-3.0. Knowledge only for the GPL-2.0 runner. The control-channel
design and the game behaviour matrix are facts and can be reimplemented.

**What vPod takes.** The per-title matrix as the games acceptance list; the
frame-boundary input rule; the distinction between press and touch wheel modes.
vPod runs the real OS, so its game path should be compared against fliwheel's
per-title result: if a title plays there and not in vPod, the gap is in the vPod
model, not the game.

---

## 7. wInd3x and S5Late — acquiring and decrypting the firmware

**What they are.** Tethered DFU exploits and toolchains for click-wheel iPods.
wInd3x supports Classic "6G" and nano 3–7G: haxed DFU (unsigned images),
`run`, `dump`, `decrypt` (IMG1, using the device's own key), `makedfu`.
S5Late is the minimal Nano 7G exploit that overwrites DFU parser state and loads
an unsigned image with a prepended header.

**What they prove.**

- A Classic can be put into a state that boots unsigned code without permanent
  modification; its `osos` can be decrypted by the device itself.
- The boot ROM cannot be read from the running device; decryption is the only
  path to a usable image.

**What they do not do.** They are not emulators and do not document the OS.

**Licence.** GPL-2.0 (both). Tools, not link targets.

**What vPod takes.** The acquisition runbook: DFU → haxed DFU → decrypt/dump →
keep the image out of git. `docs/CLASSIC-DFU-RE.md` and
`ipod-classic-firmware-research-main/DECRYPTION_GUIDE.md` are the local
companions. The real Classic attached to the Mac is the decryption oracle; never
ship the result.

---

## 8. emCORE, iPodLinux and podzilla2 — the historical register map

**What they are.** emCORE is freemyipod's open bootloader for S5L87xx iPods, with
USB, NAND and an AES helper. iPodLinux is a 2.4/2.6 kernel port with
`ipodloader2`, `podzilla2` and a module framework.

**What they prove.** The MMAP window encoding and `sysinfo_t` layout originate
here; the S5L8702 AES path is the practical way to decrypt `osos`; podzilla2
shows a module/extension model on a tiny screen that predates RVX by 15 years.

**What they do not do.** They are not the retail OS and do not cover the
Classic's DSP, compositor or games.

**Licence.** GPL-2.0. Code compatible; in practice knowledge only, because vPod
already has its own models.

**What vPod takes.** Register facts with a traceable provenance, and the
extension lesson: a module boundary must be cheap when unused.

---

## 9. PodEmu — the accessory side, not the guest side

**What it is.** An Android app that makes a phone look like an iPod to a 30-pin
dock or car head unit. It speaks the serial/iAP accessory protocol in Simple and
Advanced (AiR) modes, supports USB host, FT311D/FT312D dongles and Bluetooth
serial, and draws metadata on the head unit.

**What it proves.** The accessory side is a state machine with a small,
enumerable command set; a generic "now playing" source can satisfy a head unit
if it fabricates list size and position.

**What it does not do.** It is not the device; it cannot answer a guest's USB or
dock questions.

**Licence.** GPL-3.0. Knowledge only.

**What vPod takes.** A cross-check for `firmware/runner/dock.c` and
`docs/CAR-STEREOS.md`: packet order, mode request, metadata fields. vPod's dock
model is already deeper (it answers a real head unit's handshake on the host).

---

## 10. Classy — the Y2 wheel and the host-side product

**What it is.** An Android launcher/music player for Y1/Y2 that imitates the
Classic UI, with Cover Flow, games, Bluetooth, Wi-Fi, FM and Play On. Its
`tools/y1_wheel` and `tools/y2_wheel` carry a **patched SPT5115S firmware** and
kernel modules that expose the pad mask (`/proc/tpd_testAdcCh`) and keep the
controller awake.

**What it proves.**

- On Y2 hardware the wheel controller can report **which pads the thumb covers**,
  not only rotation. The stock Y2 firmware already has `/proc/tpd_testAdcCh`;
  Classy's Y1 modules add the same interface by patching the 8051 firmware at run
  time (regs 7/8 = mask, reg 9 = `0xa5` marker, reg 5 = 2 keeps it awake).
- Games that read finger position need that mask; rotation alone is not enough.

**What it does not do.** It is not an iPod and does not run Apple's firmware. The
wheel work is host-side Android, not a guest device model.

**Licence.** Custom, non-commercial. **Knowledge only; no code, no firmware
bytes.**

**What vPod takes.** The register-level understanding of the Y2 wheel and the
proof that the hardware can supply a pad mask. For vPod the consumer is the
guest's click-wheel controller model, so the relevant question is whether the
model can present the same touch/touch-valid signals a real wheel does; Classy is
evidence about the sensor, not about the guest contract.

---

## 11. ipod-classic-firmware-research — the S5L8702 notebook

**What it is.** Architecture notes, comparison tables and a decryption guide for
the Classic 6G, plus a wInd3x patch. Local copy:
`ipod-classic-firmware-research-main/`.

**What it proves.** Not behaviour by itself; it is a secondary source that
corroborates register and boot-chain facts. Treat each claim as a lead to verify
against a trace, not as evidence.

**Licence.** See the repository `LICENSE`; no code is needed.

**What vPod takes.** Cross-checks for the boot chain, the image container
(`]ih[`) and the decryption steps already recorded in `docs/CLASSIC-DFU-RE.md`.

---

## 12. RepriseOS and RevisionOS — the guest we are actually hosting

**What they are.** Custom firmware for a real Classic on 2.0.5: RepriseOS adds
RVX extensions (C modules in one `.rvx`, rows/settings/hooks, no network API) and
`.eapp` native apps (flat ≤1 MiB image, RGB565 frame callback, `Manifest.plist`,
data under `/Reprise/Data/Apps/appdata_RW/<id>/`). RevisionOS builds on the same
architecture with car audio, themes and games.

**Why they are in a reference survey.** They define the extension surface vPod
must not break, and the eApp surface a YouTube Music client must fit. They are
the best evidence that the retail OS can be extended without patching it.

**Licence.** GPL-3.0 for the extensions; the guest firmware itself is Apple's.
Do not redistribute Apple code or decrypted images.

**What vPod takes.** The RVX/eApp ABI as a fixed contract (see
`docs/CLASSIC-REPRISE.md` and `repriseOS-extensions/`), and the rule that an
extension disabled in Settings must cost zero RAM.

---

## 13. libgpod, podnak and the host libraries (one paragraph)

`libgpod` is the LGPL host library that reads and writes `iTunesDB` and
`ArtworkDB`; it is the de-facto oracle for database versions and checksums, and
it upgrades a v13 database to v48 on write, which retail 2.0.5 may not accept.
`podnak` is a modern host implementation of the iPod sync protocol worth reading
for the same reason. Neither is a guest component. vPod's rule stands: the
device's own parser is the acceptance test, not libgpod's opinion. See
`docs/plan/05-sync-and-library.md`.

---

## 14. Y2Reborn — not an iPod emulator, but the host floor

Reborn is the Y2's native Rust player: FFmpeg decode, OpenGL ES, SQLite library,
60 fps, Cover Flow, 17 skins. It is MIT. It proves the Y2 can draw a Classic-like
UI at 60 fps and decode audio without help, which is the performance floor a
guest must be measured against. It is not a source of guest behaviour.

---

## Synthesis: which oracle for which question

| Question | First oracle | Second opinion | Do not use |
|---|---|---|---|
| S5L8702 register meaning, IRQs, DMA | qemu-ipod-classic | retail disassembly + `hardware/ipod-map.tsv` | blog posts |
| S5L8702 audio DSP contract | qemu-ipod-classic (`wiki/19`, `wiki/20`) | the guest's own `0x08A172B4` state and `/proc/<pid>/mem` | host-side decode guesses |
| Classic compositor / white panel | qemu-ipod-classic's z-order + alpha finding | guest display trace and decoded frames | "it looks fine" |
| PP502x devices, COP, cache | ipod-emulator | clicky, Rockbox `pp5020.h` | one-driver models |
| Native ARM execution and traps | retailos-y1 | vPod's own runner | QEMU timing |
| USB identity a host accepts | nugget-y1 (Linux gadget) + vPod's `podium-usb` | `docs/USB-SYNC.md` host matrix | a descriptor that only enumerates |
| Guest USB stack / disk mode | qemu-ipod-classic (no USB) → vPod's `usb_bridge.c` only | real Mac + `ioreg` + SCSI traces | emulator claim |
| iTunesDB / artwork / play counts | nugget-y1 readers/writers, libgpod | the guest's parser and its own writes | a library that rewrites the version |
| Click-wheel games | fliwheel per-title matrix | vPod's encrypted-game run | a single title that boots |
| Wheel finger position | Classy (sensor), fliwheel (game contract) | the guest wheel decoder and pad mask | rotation-only |
| Firmware acquisition / decrypt | wInd3x, emCORE | the attached Classic | a downloaded decrypted image |
| 30-pin accessory / car | vPod's `dock.c`, PodEmu as cross-check | a real head unit trace | protocol summaries |
| Extension / eApp ABI | RepriseOS/RevisionOS sources | the guest's own loader | invented APIs |

## What none of them cover

1. **The Y2 as a host.** No project runs a guest on a MediaTek Y2 with Linux
   serving panel, audio, wheel, USB and power. That is vPod's own work.
2. **Retail 2.0.5 on ARMv7 natively with USB and games.** qemu-ipod-classic has
   the OS but no USB; retailos-y1 has native execution but no Classic; vPod is
   the only place all three meet.
3. **iTunes/Finder sync against a *guest that owns the USB port*.** nugget-y1
   syncs from Linux; vPod must arbitrate between the guest's own mass-storage
   stack and the host, which none of these projects do.
4. **Bluetooth and Wi-Fi inside the guest's own Settings UI.** Classy and
   nugget-y1 do it host-side; RepriseOS has no such extension. vPod must inject
   or extend the guest UI.
5. **A real-time Classic with working video, photos and games through the guest's
   own frameworks.** qemu-ipod-classic reaches music; vPod reaches video through
   a helper, and games through the OS's own signature path. No reference project
   has the complete set.
6. **A measured, camera-backed acceptance harness.** ipod-emulator has the
   bypass ledger; nobody has the Mac-camera/mic dogfood loop this project needs.

## Reuse decision table

| Project | Licence | Reuse class | What exactly | Risk |
|---|---|---|---|---|
| retailos-y1 | GPL-2.0 | **link/port** | trap runner shape, IPSW layout, ArtworkDB writer | keep attribution; 5G-only assumptions |
| qemu-ipod-classic | GPL-2.0 | **port facts, maybe code** | compositor order/alpha, SM1 slot contract, PMU charger bit | QEMU-shaped models; ASSUMED constants |
| nugget-y1 | MIT | **port design/code** | EVPD identity, config-2 single LUN, play-count writeback | 5.5G spoof, not Classic |
| ipod-emulator | GPL-3.0 | **knowledge only** | bypass ledger, boot matrix, PP502x facts | cannot link; verify every claim |
| clicky | none found | **knowledge only** | PP502x device map, diagnostics list | no licence = no copying |
| fliwheel | GPL-3.0 | **knowledge only** | per-title game matrix, frame-boundary input, press/touch modes | cannot link |
| wInd3x / S5Late | GPL-2.0 | **tool** | DFU, decrypt, dump, `makedfu` | never ship decrypted images |
| emCORE | GPL-2.0 | **tool + facts** | on-device AES decrypt, NAND layout | bootloader install is destructive; owner approval |
| iPodLinux / podzilla2 | GPL-2.0 | **facts** | MMAP window, `sysinfo_t`, module model | historical, unmaintained |
| PodEmu | GPL-3.0 | **knowledge only** | accessory state machine, metadata fields | cannot link |
| Classy | custom NC | **knowledge only** | Y2 wheel pad mask, firmware patch points | no code, no firmware bytes; non-commercial |
| Y2Reborn | MIT | **host reference** | 60 fps UI floor, FFmpeg/GL stack | not a guest |
| RepriseOS/RevisionOS | GPL-3.0 (ext) | **contract** | RVX/eApp ABI, zero-cost disabled extensions | Apple firmware not redistributable |

### Note on `ipod-classic-firmware-research-main`

Verified 2026-12-14: `ipod-classic-firmware-research-main/architecture/MEMORY_MAP.md`
lists wrong S5L8702 MMIO base addresses (e.g., placing Clock at `0x38000000`,
LCD at `0x38200000`, I2S at `0x38400000`, GPIO at `0x39000000`, USB OTG at
`0x3CC00000`). **Never copy MMIO addresses from that file**; verify against
`rockbox-src/firmware/export/s5l87xx.h`, `qemu-ipod-classic`, and
`hardware/ipod-map.tsv`.

## The rule this file exists to enforce

A reference project is an **oracle**, not a dependency. Before vPod changes a
device model, run the same question against the oracle that owns it and record
the disagreement. When the oracle and vPod agree, the fact is stronger than
either. When they disagree, the trace decides, and the losing document is fixed.

Shortcut taken: this survey reads local trees and project docs, not every source
file; per-function detail belongs in the subsystem docs. Risk: clicky has no
licence file, so treat it as all-rights-reserved until its author says otherwise.
