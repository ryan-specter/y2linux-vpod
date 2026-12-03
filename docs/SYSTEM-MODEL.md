# System model

How the Innioasis Y2 works, how the iPod Classic platform works, and how the two
fit together so that a real iPod Classic OS can be the player's interface on top
of a full Linux system.

This document is the shared mental model. It states facts, contracts and
interfaces. It does not discuss where any of the knowledge came from.

> Status (2026-12-03): this is the target model. The runtime in this tree
> (`firmware/runner`) implements the iPod Video 5G/5.5G platform (PP502x).
> The Classic 7G platform described in section 5 is the design for the next
> platform, not code that ships here yet. The storage side of games is ready
> for either platform; see `docs/GAMES.md`.

---

## 1. What we are building

A firmware for the Innioasis Y2 that:

1. boots a complete Linux system (kernel, root filesystem, platform services),
   exactly as the existing Linux port does, but
2. runs **RetailOS 2.0.5** (the iPod Classic 7G Rev C operating system) as the
   only user-facing interface, and
3. lets RetailOS reach **all** of the Y2's hardware — display, wheel, buttons,
   DAC, speaker, storage, SD card, Bluetooth, Wi-Fi, FM radio, USB, battery,
   sleep — through a runtime that translates the iPod's hardware accesses into
   Linux calls, and
4. adds a package system that extends the real iPod menus with new features
   and third-party tweaks.

Success is not "an iPod emulator". It is "this Y2 is an iPod Classic that happens
to have a 2012 Apple OS inside, with better hardware underneath".

---

## 2. Target device: Innioasis Y2

Board `eastaeon82_wet_kk`. Everything below is a property of the hardware we
must serve.

### 2.1 Compute and memory

| Item | Value | Consequence for us |
| --- | --- | --- |
| SoC | MediaTek MT6582 | Quad Cortex-A7, ARMv7-A, NEON, VFPv4 |
| Cores | 4 × up to ~1.3 GHz | Guest runs on one core; the others serve decode, UI composition and services |
| RAM | 992 MiB visible (`0x80000000`+`0x3e000000`) | The Classic needs 64 MiB for its guest; we have room for page cache and a decode pipeline |
| GPU | Mali-400 MP2 | Free for 1.5× upscaling and Cover Flow-adjacent effects |
| Storage | 7.8 GB eMMC | Internal music volume ~5.4 GiB; SD card on a second controller |

### 2.2 Memory map facts that shape the design

| Region | Address | Meaning |
| --- | --- | --- |
| DRAM | `0x80000000` | Linux physical memory base |
| Kernel entry | `0x80008000` | Where the bootloader jumps |
| Bootloader | `0x81e00000` | LK image, loaded by the preloader |
| Ramdisk | `0x84000000` | Where LK places the initramfs |
| Framebuffer | `0xbfb00000` | 480×360 RGB565, 960-byte stride, 5 MiB window |
| Connectivity carve-out | `0xbdf00000` + `0xbe000000` | Radio MCU firmware and shared memory; must never be reused |
| Modem/radio window | `0xbf600000` | Reserved; the Linux side does not touch it |

### 2.3 Display

- Panel: 480 × 360, MIPI-DSI, controller GC9503V or ST7701S (two panel types
  ship; both must work).
- Pixel format handed over by the bootloader: RGB565, stride 960 bytes.
- Linux drives it through the MediaTek display pipeline (OVL/RDMA/COLOR/DSI).
- 480 × 360 is exactly **1.5×** the iPod Classic's 320 × 240. This is the single
  most useful coincidence in the project: the guest's frame can be presented
  with a fixed 3:2 upscale and no letterboxing.

### 2.4 Input

- **Click wheel**: a separate APT32F-class microcontroller, not GPIO. It reports
  detents and touches over a serial link; Linux exposes it as an input device.
- **Buttons**: five GPIO keys — previous, menu/back, next, play/pause, select.
- **Haptics**: vibration motor on its own regulator, driven as force feedback.
- The iPod wheel is a quadrature/position device with a centre button and four
  switches. Mapping is therefore: Y2 detents → wheel position deltas; Y2 keys →
  iPod switch states; Y2 motor → iPod "clicker" requests.

### 2.5 Audio

- Path: MT6582 audio front-end → I2S → **Cirrus CS43131** DAC → **AW87559**
  speaker amplifier, plus the headphone jack.
- The DAC is substantially better than the iPod's Cirrus CS42L55. Guest PCM is
  passed through untouched; no resampling unless the source rate demands it.
- The speaker is mono and has its own amplifier enable.

### 2.6 Connectivity (one subsystem, three functions)

A single MediaTek connectivity block provides Wi-Fi, Bluetooth and FM receive.
It has its own MCU, its own firmware in the reserved DRAM window, and a shared
mailbox/DMA interface to the application processor. Linux drives it through the
platform's connectivity driver and user-space radio daemons.

This matters because **the iPod OS has no Bluetooth stack, no Wi-Fi stack and no
tuner driver for this chip**. Everything the iPod menus offer in these areas is
something we add and bridge.

### 2.7 USB, power, sleep

- USB: peripheral-only MUSB controller; gadget mode (MTP, USB Ethernet/SSH).
- Charger and battery: MT6323 PMIC, with a platform charging policy.
- Sleep: deep suspend with a ~2 mA target; wake on power, charger, RTC.

### 2.8 Storage layout (stock partition table, 21 rows)

Only six rows concern us:

| Partition | Start | Size | Use in our firmware |
| --- | --- | --- | --- |
| BOOTIMG | `0x1d80000` | 16 MiB | Linux kernel + initramfs |
| RECOVERY | `0x2d80000` | 16 MiB | Independent recovery/update image |
| SEC_RO | `0x3d80000` | 6 MiB | Untouched (radio/security config) |
| ANDROID | `0x5180000` | 820 MiB | Root filesystem (ext4, label `Y2ROOT`) |
| CACHE | `0x38580000` | 126 MiB | Unused today; candidate for runtime staging |
| USRDATA | `0x40380000` | 800 MiB | Data (ext4, label `Y2DATA`) |
| FAT | `0x72380000` | ~5.4 GiB | Internal Storage (music), converted at first boot |

Everything else — preloader, UBOOT/LK, MBR/EBR, PRO_INFO, NVRAM, PROTECT_F/S,
SECCFG, MISC, LOGO, EXPDB, BMTPOOL — is never written by us.

---

## 3. Boot chain

```
BootROM
  └─ preloader (eMMC boot region)      DRAM training, loads LK
      └─ LK at 0x81e00000              validates the Android boot image,
          │                            copies kernel to 0x80008000,
          │                            ramdisk to 0x84000000 containing initramfs,
          │                            passes ATAGs, machine id, command line
          └─ Linux zImage + appended DTB
              └─ initramfs /init        mounts Y2ROOT, Y2DATA, internal media
                  └─ /sbin/init         platform service start-up
                      ├─ y2-platform    battery, sleep, Wi-Fi, Bluetooth, storage,
                      │                 updates, USB, error reports
                      └─ podium         <- the RetailOS runtime (replaces the
                                           previous GUI player)
```

Recovery is a second copy of the same kernel with a different initramfs; it
installs signed update packages and can roll back.

The key contract: **LK does not care what the payload is**, as long as it is a
valid Android boot image whose kernel runs on this machine id with these tags.
That is what makes a non-Android userland possible at all.

---

## 4. Linux side (what stays)

The existing Linux port is the foundation and is kept:

| Component | Role for us |
| --- | --- |
| Kernel 6.18 with the board drivers | Display, input, audio, MMC, USB, PMIC, connectivity |
| Buildroot userland | Toolchain, libraries, service management |
| `y2-platform` service API | Battery, charging, suspend, Wi-Fi, Bluetooth, storage setup, OTA, error reports |
| Recovery/update machinery | Signed packages, rollback, "restore previous system" |
| USB gadget (MTP + Ethernet) | File transfer and the SSH test channel |

What is **removed**: the existing GUI player. Nothing else in the platform is
tied to it; the GUI consumed the platform API, and so will `podium`.

What is **added**:

- `podium` — the RetailOS runtime (section 6).
- `podiumd` — a Linux sidecar daemon that owns the features RetailOS does not
  have (Bluetooth pairing, Wi-Fi join, FM tuning, YouTube playback, extension
  installation).
- A media indexer that produces the iPod database from the Linux music library.
- The extension (package) manager.

---

## 5. Guest platform: iPod Classic (S5L8702)

### 5.1 Hardware we must present

| Block | Guest-visible behaviour |
| --- | --- |
| CPU | ARM926EJ-S, ARMv5TEJ, MMU **off**, 32-bit physical addressing |
| DRAM | 64 MiB at `0x08000000` |
| SRAM | 64 KiB at `0x22000000` (RTXC kernel, interrupt stacks, SM1 mailboxes) |
| NOR | 1 MiB at `0x20000000` (SysCfg identity, boot images) |
| Interrupt controller | `0x3C000000` |
| RNG | `0x3C100000` |
| Click wheel | `0x3C200000` (position, touch, mask, mode) |
| LCD | `0x38200000` (controller registers) |
| Video compositor | `0x38900000` (layer descriptors in DRAM, panel push) |
| I2S | `0x38400000` (DMA-fed FIFO to the codec) |
| DMA | two PL080-class controllers |
| ATA | CE-ATA disk (the iPod's 1.8" drive, here a virtual volume) |
| I2C | PMU (battery, charger, hold switch) and CS42L55 audio codec |
| SHA-1/AES | used for firmware and FairPlay checks |
| SM1 | audio engine that publishes buffer geometry into IRAM |

### 5.2 Software structure of RetailOS 2.0.5

| Layer | Facts |
| --- | --- |
| Kernel | RTXC v3.2b, preemptive priority scheduling, ~19 tasks, 264 kernel thunks in SRAM, vectors at `0x800` |
| Tasks | `HostOSTask` (supervisor), `ATAWorkLoopTask`, `DiskReaderTask`, `MeCCAIOTask`, `USBDeviceTask`, `TouchwheelTask`, `HoldSwitchTask`, `MikeyTask`, `FirewireTask`, `GeniusMixesTask`, `TMusicLoadingTask`, … |
| UI | "Silver" C++ controller/view framework; controllers such as `TSilverMainMediaListCntlr_*`, `TSilverSettingsMenuListCntlr`, `TCCoverFlow*`, `TCNowPlaying*`; layouts and strings live in the `rsrc` FAT volume |
| Media | MeCCA codec framework: registry, stream cache, `MeCCAIOTask`, I2S output |
| Database | SQLite `iTunesDB` on the disk, artwork in `ArtworkDB` / `.ithmb` |
| Display | layers composed in DRAM by a hardware compositor, then pushed to the panel; no GPU |
| Extras | Notes, Clock, Calendar, Contacts, Games (EAPP bundles), Stopwatch, Screen Lock |
| Hidden | debug menu, disk browser, memory viewer, RTXCdebug, unit-test suite, demo mode |

### 5.3 What is expensive and what is free

- **Free**: the guest's own ARM code runs on our ARMv7 cores at full speed if we
  let it — same instruction set family, ARMv5 is a subset of what an A7 can
  execute in AArch32.
- **Expensive**: faithful cycle-level emulation of the CPU, compositor and DMA.
  Full-system emulation of a 200 MHz ARM9 on a 1.3 GHz A7 with TCG typically
  lands in the "menus work, audio and scrolling do not" range.
- **Impossible to skip**: the MeCCA hardware decoder. On the Classic, MP3/AAC
  decoding happens in an undocumented DSP block; the guest never decodes audio
  on the ARM. Any runtime must either model that DSP or supply PCM itself.

That last point is the design pivot: **the audio data path must be handed to
Linux**. It is not a shortcut, it is the only sane route.

---

## 6. Runtime architecture: `podium`

### 6.1 Principle

Run the guest's code natively, trap only what touches hardware, and replace the
few blocks that are either undocumented or better done by Linux. Do not translate
instructions that do not need translating, and never emulate a device that we can
serve directly.

This is "hooking the calls of the iPod OS ahead of time": most hooks are decided
at build time (patched call sites and dispatch tables in the guest image), and
the rest are fault-driven at run time.

### 6.2 Structure

```
+--------------------------------------------------------------+
| podium (userspace, one process)                              |
|                                                              |
|  loader      parse guest images, place segments at their      |
|              physical addresses inside one reserved mapping    |
|  patcher     rewrite privileged instructions, redirect hooked |
|              calls to our thunks, seed boot-time state         |
|  vcpu        ARMv5 state: modes, banked registers, CPSR,       |
|              exception entry/return, interrupt delivery        |
|  mmu-trap    device pages mapped PROT_NONE; SIGSEGV decoder     |
|              decodes the faulting load/store and calls the      |
|              device model                                       |
|  devices     wheel, LCD/compositor, PMU, codec, ATA, DMA, I2S   |
|  scheduler   guest time, timers, IRQ injection                  |
|  bridge      shared-memory mailbox to podiumd                   |
+-----------------------------+--------------------------------+
                              | memfd + eventfd + ioctl
+-----------------------------v--------------------------------+
| podiumd (Linux service)                                      |
|  media index, FFmpeg decode, ALSA out, DRM present,          |
|  Bluetooth/Wi-Fi/FM, extension manager, YouTube, OTA         |
+--------------------------------------------------------------+
```

### 6.3 Why not full-system emulation

A full-system emulator is the right tool for **developing and validating** the
device models and for booting the guest on a workstation. It is the wrong final
runtime on this hardware: it translates every guest instruction, the compositor
becomes a memory copy per layer, and audio timing collapses under load. The
player runs the guest natively and gives it a hardware abstraction layer.

### 6.4 Why not a virtual machine monitor

The Cortex-A7 has virtualization extensions, but the guest is a bare-metal RTOS
with a fixed physical memory map and no device tree. A hypervisor would still
need a complete device model for every peripheral, and would add a second kernel
between the guest and the hardware for no benefit. Trap-and-emulate in user space
gives the same isolation with a shorter path to the device models.

### 6.5 Fault cost control

- Device pages are unmapped, so every register access faults. That is acceptable
  only if faults are rare: the guest touches registers in bursts inside
  interrupt handlers and DMA setup.
- Two mitigations, both proven techniques: **run-ahead** (after a fault, execute
  the next N instructions in a small template JIT/interpreter until control
  returns to normal code) and **paravirtual stubs** for the two functions that
  mask/unmask interrupts thousands of times per second.
- Bulk data never goes through faults: framebuffers, PCM rings and disk buffers
  are ordinary memory the guest writes directly.

### 6.6 What is hooked at build time

| Guest call site | Replacement |
| --- | --- |
| MeCCA decoder entry | `podiumd` decode request; PCM is written into the guest's own output buffer |
| I2S DMA kick | ring buffer shared with `podiumd`; ALSA consumes it |
| Compositor layer commit | native present: read layer descriptors, upscale 3:2, hand to DRM |
| ATA command issue | virtual disk backed by a file (or by the real music volume, read-only for audio files) |
| Wheel read | evdev events translated into wheel position/touch |
| PMU battery/charger/hold reads | platform API values |
| Backlight writes | platform backlight |
| "clicker" requests | haptic motor |
| USB mode switch | gadget role change on the Linux side |

Everything not in this table runs as Apple wrote it.

---

## 7. Interconnect matrix

The complete mapping between the three worlds. Every row is a contract that must
be implemented and tested.

| Function | iPod Classic hardware | Y2 hardware | Linux service | Guest-visible result |
| --- | --- | --- | --- | --- |
| Frame | compositor + DSI | Mali + MT6582 display | DRM/KMS | 480×360, 1.5× upscaled iPod UI |
| Wheel | `0x3C200000` | APT32F MCU | evdev | identical detent feel, acceleration preserved |
| Buttons | wheel switches | 5 GPIO keys | evdev | Menu/Prev/Next/Play/Select |
| Click | piezo clicker | vibration motor | force feedback | optional, user setting |
| Audio out | I2S → CS42L55 | I2S → CS43131 | ALSA | bit-perfect PCM, gapless |
| Volume | codec register | DAC/amp gain | ALSA mixer | guest volume controls hardware |
| Decode | MeCCA DSP | CPU + NEON | FFmpeg | all iPod-supported formats, plus more |
| Library | SQLite iTunesDB on disk | ext4 music volume | indexer | guest sees a correct iPod database |
| Disk | CE-ATA | eMMC | file-backed block device | guest reads/writes its own volume |
| Artwork | `.ithmb` files | JPEG/PNG on disk | converter | covers at 1.5× resolution |
| Battery | PMU ADC | MT6323 ADC | platform API | correct icon and shutdown policy |
| Charger | PMU | MT6323 | platform API | correct charging screen |
| Hold | PMU register | GPIO/soft switch | platform API | hold works, backlight off |
| Sleep | guest idle loop | kernel suspend | platform API | real deep sleep, instant wake |
| Backlight | LED driver | PMIC backlight | platform API | guest brightness levels |
| USB | device controller | MUSB | gadget | MTP + disk mode + SSH |
| Bluetooth | none | connectivity combo | BlueZ | menus we add: pair, list, connect |
| Wi-Fi | none | connectivity combo | wpa_supplicant | menus we add: scan, join, status |
| FM | tuner in guest | connectivity combo FM | radio daemon | guest FM screen tunes real hardware |
| Time | RTC | MT6323 RTC | platform API | correct clock, time zone |
| Photos | JPEG decode | CPU | FFmpeg | photo viewer works |
| Video | MeCCA video | CPU | FFmpeg | H.264 in the guest's video menu |
| Games | EAPP ARM bundles | CPU | — | unchanged, runs natively |
| Extensions | none | — | package manager | new menu entries in real iPod UI |

---

## 8. Feature bridges

### 8.1 Bluetooth in the iPod menus

RetailOS has no Bluetooth concept, so this is additive:

1. A new controller (`TCBluetoothMenu`) is registered in the Silver UI at build
   time, reachable from Settings and from Now Playing.
2. It renders with the guest's own UI primitives, so it looks like Apple wrote it.
3. Its actions are thin call sites into the bridge mailbox: `scan`, `pair`,
   `connect`, `forget`, `status`.
4. `podiumd` performs them with BlueZ and posts results back as events.

The first iteration can be a smaller panel with the same behaviour; the menu
controller follows once the bridge ABI is stable.

### 8.2 Wi-Fi in the iPod menus

Same mechanism: scan results as a list, WPA2 passphrase entry using the guest's
text-entry screen, join/forget, and a status line. Underneath: the platform's
Wi-Fi service, which already handles the firmware blobs and regulatory rules.

### 8.3 FM radio

The guest's FM UI already exists and is complete. What it lacks is a tuner that
exists on this board. We model the guest's tuner device and forward tune/seek/RDS
requests to the connectivity block's FM receiver through the radio daemon, and
return signal strength and RDS text as the guest expects. Headphones remain the
antenna, as on the real player.

### 8.4 YouTube and other full-screen apps

RetailOS's UI is a fixed-resolution, non-composited framebuffer. A Linux video
app cannot share the screen with it. The model is **cooperative handover**:

1. An injected menu item asks the guest to release the display (it already has a
   screen-off/blank path).
2. `podium` stops presenting the guest frame and lets the app take DRM master.
3. The app runs full-screen at 480×360; wheel and buttons are forwarded to it.
4. On exit, the guest is redrawn from its last known state.

This is the same shape as the iPod's own game launch: the OS hands the screen to
an application and takes it back afterwards.

---

## 9. Extension system ("tweaks")

### 9.1 Package

A package is a signed archive containing:

| Part | Purpose |
| --- | --- |
| `manifest.json` | id, version, target OS build, declared hook points, permissions |
| `hooks/` | AOT patches: call-site redirections, dispatch-table entries |
| `ui/` | menu entries, strings in every guest language, icons, layout overlays |
| `bin/` | optional Linux helpers (daemons, scripts) |
| `assets/` | fonts, images, sounds |
| `signature` | Ed25519 over the manifest and payload hashes |

Installation writes to a package store on `Y2DATA`, applies overlays at guest
load time (never by rewriting the guest image in place), and can be disabled
without uninstalling.

### 9.2 Hook points (stable ABI)

| Hook | Kind | What it can do |
| --- | --- | --- |
| `menu.register` | declarative | add a list item to an existing menu |
| `screen.custom` | code | provide a controller for a new screen |
| `nowplaying.overlay` | declarative | extra lines/art on Now Playing |
| `audio.post` | code | DSP after decode (EQ, crossfeed, visualiser) |
| `format.decode` | code | add a container/codec via FFmpeg |
| `service.call` | IPC | call a `podiumd` capability |
| `power.policy` | declarative | battery/sleep tweaks |

Every hook is versioned and validated at load: a package built for another guest
build is refused rather than crashing the player.

### 9.3 Where users get them

A "Tweaks" entry injected into Settings, listing installed packages, toggles and
an install-from-file flow. Network installation can reuse the platform's update
transport later.

---

## 10. Display and assets at 360p

Three layers of quality, in order of cost:

1. **Present-time upscale (default)**: guest renders 320×240; `podium` upscales to
   480×360 on the GPU. 1.5× is not integer, so use a two-tap filter with a small
   sharpening kernel; text stays legible and cost is one full-screen pass.
2. **Asset substitution (optional)**: the UI reads fonts and images from `rsrc`.
   We can serve higher-resolution replacements at load time for the icon/art
   assets that matter, and 1.5×-rendered bitmap fonts.
3. **Native-resolution UI**: patch the guest's layout constants to 480×360 and
   provide 480×360 resources. Highest quality, highest risk; only worth doing for
   specific screens such as Cover Flow and Now Playing.

Cover art is separate: we control the artwork database, so covers are generated at
the panel's real resolution from the start.

---

## 11. Audio contract

- Decode: FFmpeg in `podiumd`, output S16/S24 stereo at the file's rate,
  resampled only when the guest's mixer requires it.
- Transport: shared ring buffer, 4 × 1024 frames, filled by `podiumd`, consumed by
  the guest's own I2S DMA model. No host-side playback shortcut: the guest's
  render pump, DMA and I2S must be the path.
- Gapless: the guest's stream cache expects back-to-back buffers; the bridge must
  never insert silence at track boundaries.
- Volume, EQ and balance: applied in the guest (so the UI stays truthful), with
  the DAC's hardware volume as the final stage.
- Bluetooth output (our addition): the same PCM ring is teed to BlueALSA when the
  user selects a headset in our injected menu.

---

## 12. Power and sleep

- The guest idles in its own low-power loop; `podium` detects a long idle and asks
  the platform to suspend.
- Before suspend: flush the decode ring, park the disk model, save guest state.
- Wake: restore guest state, redraw, resume audio only if it was playing.
- Target: parity with the current Linux firmware (≈2 mA asleep). The guest's
  timer interrupts must be coalesced during suspend, not run.

---

## 13. Media library and database

- Source of truth: the Linux music library on Internal Storage and SD card.
- Indexer writes the iPod's SQLite `iTunesDB`, artwork database and `.ithmb`
  files into a writable overlay.
- Paths presented to the guest map to real files; audio data is read-only to the
  guest.
- Guest-side edits (play counts, ratings, on-the-go playlists) are written back to
  the overlay and merged into the Linux index.
- Supported formats: whatever the guest supports, plus formats we add through the
  decode hook.

---

## 14. Packaging and flashing

Two first-class formats, one artifact set:

**SP Flash Tool** — a folder with the scatter file and the four images
(BOOTIMG, RECOVERY, ANDROID, USRDATA). "Download Only", exactly those rows.

**MTKClient** — the same images plus a partition list, driven by a script that
maps names to the device's partition table. This is the format for Linux hosts
and for automation.

Rules that both must obey:

- Never touch preloader, LK, NVRAM, protect or calibration partitions.
- First install includes the recovery image so updates and rollback work from the
  first boot.
- Data image is owner-personalised (SSH key) and must never be shared.
- A preserve-data scatter exists for updates: kernel and root filesystem only.
- Every package carries SHA-256 sums and a manifest naming exactly what it writes.

The stock system image is required once per device for the radio firmware
(Wi-Fi/Bluetooth/FM/modem). It is installed *on the device* from the owner's own
copy and verified file by file; it is never redistributed.

---

## 15. Test and debug channel

- USB gadget provides an Ethernet interface (`usb0` on the player); the player is
  `10.42.0.1`, the computer side is `10.42.0.2/24` with no gateway.
- The SSH server is Dropbear, key-only, bound to `10.42.0.1:22`, with a bounded
  keep-alive and idle timeout. No password authentication exists.
- Key contract: the platform service composes `/root/.ssh/authorized_keys` from
  every file in **`/data/ssh/authorized_keys.d/`** at start-up. That directory is
  on the data partition, so a key survives updates and is replaced only by a
  first install. The data image in our package therefore contains exactly one
  file there: `authorized_keys`, root-owned, mode `0600`.
- MTP runs alongside SSH for file transfer.
- `tools/y2` wraps: bring the interface up, wait for the device, run commands,
  push files, install the radio firmware, collect logs, run diagnostics.
- Automated checks that matter: boot to UI, wheel events, audio underrun count,
  suspend/resume cycles, radio firmware status, update install and rollback.

---

## 16. Known unknowns and blockers

| Unknown | Why it matters | How it closes |
| --- | --- | --- |
| Guest firmware is AES-encrypted with a per-silicon key | We cannot legally or technically run 2.0.5 without a decrypted image | Decrypt once on a physical Classic 6G/7G through its own AES engine; the image then stays local |
| Real frame budget of native execution on this SoC | Decides whether the UI is 60 fps or 30 | Measure with the first native bring-up |
| Guest audio DSP | Cannot be faithfully modelled | Handled by design: decode on Linux |
| Exact tuner/RDS protocol the guest expects | FM bridge correctness | Identify from the guest's driver once decrypted |
| Silver UI internals for injected menus | Extension system quality | Incremental: bridge panel first, native controllers later |
| Panel variant differences (GC9503V vs ST7701S) | Both must display correctly | Test on both units |

None of these blocks the first deliverable: a flashable Linux system with SSH,
which is the platform everything else is built and tested on.
