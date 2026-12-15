# Retail iPod Classic 2.0.5 and RepriseOS: internals and vPod state

Scope: what the shipped Classic guest does, where the code does it, and what
vPod models today. Rockbox, PodBox, RockPod and the sync protocol are separate
plan files. This file is internal engineering material and may name reference
projects; the rest of the tree may not (AGENTS.md rule 1).

Grades: **LIVE** = seen on the Y2 in a named run; **HOST** = host test or the
headless production machine; **STATIC** = read from the shipped body or
disassembly; **OWNER** = owner report, not reproduced; **UNKNOWN** = no evidence.

Address convention: guest virtual addresses. For
`firmware/guest/classic-2.0.5/reprise.bin`, `file offset = guest - 0x08000000 +
0xAF98`. The older form `file offset + 0x07FF5068` is the same mapping.

> The handoff log contains withdrawn claims. The media-arbiter addresses in the
> 2026-12-11 19:37Z entry were corrected at 00:45Z the next day; this file uses
> the corrected set (§10).

---

## 1. The machine the OS believes it is

| Block | Address | What the OS does | vPod model |
| --- | --- | --- | --- |
| ARM926EJ-S | `0x08000000` | ARMv5TEJ, MMU enabled (`TTB 0x2200C000`, maps `0x18000000 -> 0x0BF00000`) | `cpu.c`, `vcpu.c`, `s5l8702.c` |
| DRAM | `0x08000000` | 64 MiB stock; model caps at 96 MiB | `s5l8702.c` |
| IRAM/SRAM | `0x22000000` | RTXC kernel, stacks, TTB, DSP mailboxes (`0x22000000..0x2203FFFF`, 256 KiB) | `s5l.sram` |
| NOR | `0x20000000` | SysCfg identity, boot images | read-only window |
| VIC0/VIC1 | `0x38E00000`/`0x38E01000` | PL192, `+0xF00` active source | `vic_raise`, `vic_level` |
| EDGEIC | `0x38E02000` | edge sources, `+0x08`/`+0x0C` W1C | modelled |
| Wheel | `0x3C200000` | packet `+0x1C`, IRQ 23 | `wheel_input_msg` |
| DISP | `0x38900000` | layer descriptors in DRAM, panel push | `disp_compose` |
| LCD | `0x38300000` | command/data, window, `+0x70` frame go | `lcd_*` |
| I2S | `0x3CA00000` + PL080 | PCM to CS42L55 | `dev_i2s.c` |
| ATA | `0x38700000` | task file, IRQ 29 | ATA model |
| I2C0 | `0x3C600000` | PMU `0x73`, codec `0x4A` | `i2c_step` |
| AES | `0x38C00000` | FairPlay, CBC both directions | modelled |
| SM1 "DSP" | `0x38500000` | decode job mailbox + PCM rings | `dsp_job` |
| DWC2 | `0x38400000` | device core | `dev_dwc2.c` + bridge |
| PMU | I2C `0x73` (PCF50635) | battery, charger, hold, backlight | `pmu_read`/`pmu_write` |

There is one Classic machine: `firmware/runner/s5l8702.c`. `machine.c` selects
it and the host gate `tools/test-classic-ui` links the same file
(`docs/CLASSIC-COMPATIBILITY-PLAN.md` §1).

---

## 2. Boot

**Disk.** The stock `Firmware-38.9.0.5` volume sits at 4096-byte block 63 (ATA
LBA 504) and the data volume at LBA 187488; the resource volume
`IPODRESOURC` is inside the firmware volume. `osos.bin` is 10,634,496 bytes and
`reprise.bin` 10,719,044; both run at `0x08000000` behind a `0xAF98` loader
prefix. With no resource volume the font registry is empty, the font lookup
takes a null face, and the guest panics at `0x0817B444`. The current disk
mounts `IPODRESOURC`, so that path is not taken (**LIVE** main menu,
`docs/evidence/reprise-acceptance-20261213/boot-main-menu.png`).

**Body entry.**

| Step | Address | Behaviour | Grade |
| --- | --- | --- | --- |
| `dram_entry` | `0x08000000` | calls `iram_entry`, zeroes BSS `0x08A23D00..0x08B3B1B0`, copies `0xAE48` bytes to IRAM0 | STATIC |
| boot handoff | `0x2203FE00` | `+0x84` HwVr, `+0xE0` DRAM base, `+0xE4` size; pointer table `0x2203FF18` | STATIC |
| IRAM entry | `0x22008968` | RTXC start, vectors at `0x800`, 264 thunks in SRAM | STATIC |
| CFW payload | `0x08B3C000` | `reprise.body[0xA23D00..]`, `0x15244` bytes; must be relocated or patched calls land in zeroed DRAM | STATIC |

**RepriseOS chain.** Patched Rockbox bootloader reads
`/Reprise/Firmware/reprise.bin` and `loader.bin`; a RAM companion patches
Apple's PreEfi/DXE path; OSOS is presented as a RAM-backed file and the payload
is copied into a 1 MiB reservation (`repriseos-main/docs/boot.md`). The vendor
doc places the payload at `0x08B33000` with heap at `0x08C33000`; our body puts
it at `0x08B3C000`. **UNKNOWN** whether that is a release difference; the
tracked body wins for vPod.

Boot menu: no buttons = RepriseOS, Menu/Hold = Apple OS, Play/Pause = Rockbox,
Previous = RepriseOS without extensions. A crash writes
`/Reprise/Crashes/<id>.txt`; a crashing extension is skipped until its `.rvx` changes.

---

## 3. Kernel, tasks, exceptions

| Fact | Detail | Grade |
| --- | --- | --- |
| Kernel | RTXC v3.2b, preemptive priority, ~19 tasks, 264 thunks in SRAM | STATIC |
| Tasks | `HostOSTask`, `ATAWorkLoopTask`, `DiskReaderTask`, `MeCCAIOTask`, `USBDeviceTask`, `TouchwheelTask`, `HoldSwitchTask`, `MikeyTask`, `FirewireTask`, `GeniusMixesTask`, `TMusicLoadingTask` | STATIC |
| IPC | RTXC queues/semaphores; DSP completion uses `0x22008DA8` | STATIC |
| Panic | `OS PANIC / DATA ABORT` with PC/EXLR/DFAR/DFSR/R1; font fault at `0x0817B444` | LIVE + STATIC |
| Idle | WFI loop at `0x22008948`; model reports `wfi=0`, `asleep 0 ms` | LIVE |

An idle retail guest still holds one host core. That is a power bug in the
model, not a scheduler bug (§11).

---

## 4. UI, compositor, frame pacing

- **UI:** "Silver" C++ controllers/views (`TSilverMainMediaListCntlr_*`,
  `TSilverSettingsMenuListCntlr`, `TCCoverFlow*`, `TCNowPlaying*`); layouts and
  strings live in the `rsrc` FAT volume.
- **Compositor:** five UI layers and one video layer, descriptors in DRAM,
  Z-order permutation at `DISP+0x0D4[2:0]` (six entries), per-stage blend at
  `+0x0D8`, background at `+0x024`, `FRGO` at `LCD+0x70`. Formats: RGB565,
  ARGB1555, ARGB4444, ARGB8888. `disp_compose()` is `s5l8702.c:2139`;
  `s5l8702_frame_poll()` is `:2637`.
- **Present:** compose into a 320x240 buffer, compare with the last frame, mark
  dirty; the front end upscales 1.5x to 480x360.

Measured pacing (**LIVE**, `docs/evidence/reprise-acceptance-20261213/`):

| Case | Number | Note |
| --- | --- | --- |
| Cover Flow carousel | 24.4 / 24.4 fps over two warm 2 s intervals | 33 ms compose cap; guest presents ~24 fps |
| Main menu, 6 wheel steps / 2 s | 13.4–15.5 fps | guest ~1.95–2.01 s in handlers per 2 s |
| 16 ms compose cap A/B | no gain | reverted to `a44ed050…` |
| Present cost (older Video path) | 14.57 ms wall / 6.63 ms CPU per frame | `GAMES.md` baseline |

The white "backplane" is **not** a host clear: `s5l.fb` starts black and no
host decoder paints white (`journal/2026-12-13.md`, 00:45Z). The white panel the
owner saw earlier was the conduit's Device Preparation overlay, fixed by
removing the launch-time identity refresh. What remains is the guest's own
white placeholder while it loads a cover or a screen.

---

## 5. Media database and artwork

| Item | Fact | Grade |
| --- | --- | --- |
| Database | `iPod_Control/iTunesDB`, version `0x0D` (v13) on the owner's Classic | LIVE |
| Volume read | 148 tracks, 116,494 bytes, sha256 `206d7ee1…` | LIVE (`STATUS.md`) |
| Hash | SHA-1; the model must honour a context the OS writes back to `+0x20..0x30` before a chained start, or the guest says "No Music" | STATIC + HOST |
| Artwork | `ArtworkDB` + `.ithmb`; main menu art works, Cover Flow side covers can show a grid placeholder | LIVE |
| libgpod | Writes v48 (`0x30`); retail reading v48 is not observed, so v13 is the safe writer | UNKNOWN |

The guest reads the real 103.6 GB volume view, read-only with writes in the RAM
overlay. One 2026-12-13 run showed `songs 0` and no Now Playing; that is a
library/mount state, not proof the DB parser broke
(`docs/evidence/wheel-compass-20261213/README.md`).

---

## 6. Audio

### 6.1 Path

1. `ATAWorkLoopTask`/`DiskReaderTask` read the file through CE-ATA DMA.
2. The `MeCCA` playback engine (`MeCCAIOTask`) sends **one compressed frame per
   job** to the audio block at `0x38500000`.
3. The block decodes; the OS reads PCM back through a fixed IRAM layout, then
   DMAs it to I2S (`0x3CA00000`) and the CS42L55 (`0x4A`).
4. The codec's play-control registers carry attenuation; the model converts
   them to a host volume in centibels.

### 6.2 DSP contract

| Element | Address / value | Meaning |
| --- | --- | --- |
| Engine ID | `+0xC80 = 0x004E7309` | checked at `0x0808ECD0` |
| Start | `+0x984` write (`0x080D76F0`) | starts a program |
| Done | `+0xA98` bit 2, ack `+0xC48` | polled at `0x0809ADAC`/`0x080C1818` |
| Enable | `+0xA8C` bit 2 | core 1 |
| Mailbox | `+0x100` | job address; descriptor bit 0 = SDRAM |
| IRQ | VIC0 line 18, handler `0x0802EB20` | halts core, posts `0x22008DA8` |
| Playback state | `0x08A172B4` | status, ring, slots |
| Status | `0x2203FF28` | `+0` flags, `+2` error, `+4` slot size |
| Ring | `0x22038000` | `+2` slot count, `+4` slot size in 16-bit samples |
| Slots | `0x22038100`, 2304 samples each, 7 slots | ready `+10+4i`, count `+12+4i` |
| Reader | `0x080BDDA8` | one slot per job; no slot ends the track |

`dsp_job()` (`s5l8702.c:5248`) decodes MPEG Layer III with minimp3 and AAC-LC
with FAAD2, fills the next slot and sets the ready flag and both status bits.
The first AAC frame primes FAAD and gets a silent slot so the track does not
end. A job that is neither codec gets no slot. ALAC, WAV, AIFF and Audible have
no decoder here; **UNKNOWN** whether the OS routes them to the same block.

### 6.3 Volume, EQ, clicker

| Item | Detail | Grade |
| --- | --- | --- |
| `SetVolume` | `0x08155D00`; level in r1, capped at 168 with the limit, stored `[this+0x58]` | STATIC |
| Output setter | `0x081A66C0`: channel 0 = user level after limit (0..256), channel 1 = fade at 256 | STATIC |
| Hook | `classic-output` at file `0x1B165C` (`hle.c:340`); only channel 0 reaches the host, in cB | STATIC + HOST |
| Mapping | 128/256 -> 602 cB; 0 -> mute | HOST |
| EQ | `Audio_ProcessEffectsAndOutput 0x0818CBE0`; presets `0x082735C4`/`0x082734C0` | STATIC |
| Clicker (real) | piezo PWM; the external firmware research gives period 91, form `0x80`, 4 ms per tick. No `hardware/ipod-map.tsv` row yet | UNKNOWN in repo |
| Clicker (model) | host tick after guest volume: 2.5 ms decaying 3 kHz, peak 8/32767, gated only by the guest Clicker mode | HOST |
| Piezo | guest GPIO/PWM pulses are not modelled; the host tick is the click source | code-only |

### 6.4 What is proven

The runner logs `audio: guest now playing` on first non-silent samples
(`dev_i2s.c:309`), ALSA `pcm0p` RUNNING, `aplay -r 44100`, and
`audio 5816 KB (0 KB lost)` (`journal/2026-12-13.md`, 00:45Z). That is bytes,
not audible music. The 2026-12-13 wheel run could not open Now Playing
(`songs 0`, no `guest now playing`, volume `325 -> 325 -> 325 cB`), and no
microphone check has passed since the decode bridge landed. Status **PARTIAL**.

---

## 7. Video

The Classic ARM never decodes pixels. VideoCore programs in the resource volume
do (`mplayer.vll`, `h264dec.vll`, `mpg4dec.vll`, `aacdec.vll`,
`slideshow.vll`). The ARM sends text commands through `0x287664`:

| Command | Sender | Purpose |
| --- | --- | --- |
| `mp_selectplay passthru:%s %d` | `0x1FA394` | open a stream; the payload names a stream, not a file |
| `mp_play`/`mp_pause`/`mp_stop` | `0x1F8E84`/`0x1FA5B4`/`0x1F91BC` | transport |
| `mp_seek` / `mp_step` | `0x1FA470` / `0x1FA4C4` | seek (accepted no-ops in vPod; ff/rewind use the same command set) |
| `mp_get_status` | `0x1F9404` | duration, elapsed, paused, state |
| `mp_get_stats` | `0x1F9754` | counters, A/V clock |
| `mp_region` | `0x1F92F4`, `0x1F9354`, `0x163B98` | scaling, TV out |
| `mp_setvol 0` | `0x1F90F4` | movie audio is the VideoCore's |

The handover is `load_application mplayer.vll` (`0x28921C`), a held 33x33
surface, then `mp_selectplay`. vPod follows the guest's own FAT read to learn
the file and plays it with `podium-video` (FFmpeg), presenting 320x240 frames.
On the **Video 5.5G** guest, row 1 and row 4 played different clips and the
guest's own selection was followed (`docs/evidence/video-20261207/`).

On the Classic guest no movie has been played this way: the helper is not built
by `tools/build-poc.sh` and `media.c` cannot see the Classic view's movie files.
Movie audio, OSD composition, seek and the teardown hang are open.

---

## 8. Photos and games

**Photos.** A second VideoCore app, `slideshow.vll`, driven by `ss_*` commands.
The photo module (`0x16E8E8`) calls `set_mode` (`0x1C77B8`), then
`load_lookup(9)`/`load_application(9)`; `0x1C7840` sends the black region
**before** the load. vPod registers no `ss_*` service, so Center on a photo goes
black. Test images also carry no `Photos/Photo Database`, so the menu has
nothing to list. Photos are **not implemented**, not broken.

**Games.**

| Fact | Detail | Grade |
| --- | --- | --- |
| Layout | Classic `iPod_Control/Games_RO/<bundle>/Manifest.plist`; Video `iPod_Control/Games` | LIVE |
| Bundle | `.ipg` zip; keys `name`, `GUID`, `Version`, `ExecutablePath`, `DRM` | STATIC |
| Authorisation | `iPod_Control/iTunes/IC-Info.sidb`, bound to the player's serial | STATIC |
| Crypto | AES `0x38C00000`, CBC both ways, software key; silicon-key request refused | HOST |
| Game window | virtual `0x18000000` -> physical `0x0BF00000` via the guest's first-level table (descriptor `0x0BF00C1E` at TTB+`0x600`); eapp header checked at `0x080E91F8` | STATIC + HOST |
| Encrypted/signed | **Asphalt 4 and Tetris run**; six original bundles in `Games_RO` | LIVE |
| Decrypted payloads | refused by the OS's own signature check; no loader bypass | LIVE |
| Spore Origins | crashes / "This version of the game is no longer supported"; last screenshot not taken | OWNER + LIVE |
| Games menu | 9 of the owner's games with play counts | LIVE |

Classic games are software GL ES 1.1 (the image contains `OpenGL ES-CM 1.1`),
not a GPU. Native execution of the game's ARM code is the correct path, not a
GLES emulator (`GAMES.md` §4).

---

## 9. Input

### 9.1 Hardware and decoder

- Controller `0x3C200000`: init clears bits `[22,19,18:16,15:0]` of `+0x00`,
  writes `7` to `+0x14`, `1` to `+0x10`, `240000`/`0x20000` to `+0x08`, sets
  bits 20..21; a poll writes `0x80000000` and `+0x04 |= 1`, tests `+0x0C` bit 3,
  packet at `+0x1C`, IRQ 23.
- Packet: bit 30 = finger down; low bits = position on a 96-count ring.
- The real wheel is an 8051-class controller (SPT5115S in the external research;
  no map row yet) whose stock firmware emits step keys. The Y2 pad gives 30
  half-pads per turn (12 degrees); a 1.8-degree angle needs the patched wheel
  firmware and `y2_wheelangle`, which vPod does not run.
- Decoder `0x08093718`, state `0x089D2B8C`: `+0x00` "UI told", `+0x04` dead-zone
  threshold, `+0x08` held counts, `+0x0C` running total, `+0x10` taken mark,
  `+0x14` touch-down count, `+0x1C`/`+0x24` previous/current packet.
- Touch-down or lift re-bases `taken` and wakes the UI (`0x0807C9F4`); movement
  wraps into -72..72; below the threshold counts are held; past ±3 held counts
  the threshold drops to 0 and the held counts are discarded; a delta within ±35
  is added and posts one event (`0x0807C964`); a larger jump is dropped. The
  event carries no magnitude, only a timestamp ring at `0x08A7DC54`.
- `0x080DAE38` returns `total - taken`, touch state and touch count, then sets
  `taken = total`. The UI read `0x080D1A78` adds acceleration from `0x08279468`
  when `[0x089D3528+0x10]` is set.

### 9.2 What each screen does with counts

| Consumer | Conversion | Grade |
| --- | --- | --- |
| Volume | `0x081ED7A4: lsl r4, r1, #1` = **2 levels per count** | STATIC |
| Lists | detent hook carries a remainder, one row per `WHEEL_UNITS` (default 8) | STATIC + HOST |
| Cover Flow | 12 counts per cover reported from the list classes | STATIC, conflicts with 8 |
| Touch start | 6-count dead zone; the model sends a 4-count settle packet the OS discards | STATIC + HOST |

**Open conflict:** 24 counts per row (older `CLASSIC-WHEEL.md`), 6 counts per row
(2026-12-13 list reading), and the hook default 8. Only 8 has run on the device.

### 9.3 Pad as a touch surface

`firmware/poc/iridium-wheel-pad.h` reads the controller's 15-pad mask over I2C
(`0x51`, test mode register 5 = 2, mask in registers 7/8), decodes eight compass
sectors with `iwp_compass()`, and the front end sends `@` + position (0..119) and
`&` for the lift. The runner turns `@` into the stock touch packet (bit 30 +
scaled position, held until lift or 5 s). Measured zones: Next 28, Previous 92,
Menu 0, Play 60; guest values 22/73/0/48. A clockwise sweep sends `3,4,5..15`
and moves the Music row; the Mac camera saw the change 0.06 s after the event
at 30.21 fps (`docs/evidence/wheel-compass-20261213/`).

**Not verified:** the physical pad orientation against the synthetic shim masks,
a diagonal touch on camera, and the volume step.

---

## 10. USB

**Bridge.** `dev_dwc2.c` models the DWC2 core; `usb_bridge_dwc2.c` connects it
to the Y2 raw-gadget bridge. The setup packet must land at the armed DMA address
and `XFERSIZE` must decrement, not be assigned 8; that fix is host-tested
(`test-dwc2`, `test-usb-bridge-dwc2`).

**Retail guest, measured and static:**

| Item | Detail | Grade |
| --- | --- | --- |
| Enumerate | `05ac:1261`, serial `000A2709203608FA`, INQUIRY answered | LIVE |
| TUR | CSW status 1; sense `02/04/01` about 4x/s until macOS drops the device | LIVE |
| SCSI dispatch | `0x080EDA30` on CDB byte 0 | STATIC |
| TUR path | `0x080F12F0` -> readiness `0x080F1C78` -> `0x0815DBC8` (does USB own the disk) | STATIC |
| Arbiter | owner `[arb+0x20]`, pending `[arb+0x24]`; request `0x0815DCEC`, grant `0x0815DC00`, pending `0x0815DC3C`, release `0x0815DC58` | STATIC |
| Owner | OS disk singleton `0x08A7E920`; yield `0x081D8258` posts event 8 and answers yes | STATIC |
| Release | `0x081DC004` (`0x0802CF38(13)`, then `0x0815E020`), reached only through the table at `0x08996CFC`; no direct caller | STATIC |
| Event poster | `0x0807C5B4(8)` | STATIC |

So the USB client asked, the OS disk user agreed to yield, the client was
queued, and the owner never released. The model is not asked on this path. The
earlier claim that `0x08168BF0`/`0x08168C84` were release/request was withdrawn;
they are change notifications.

**Linux disk mode (fallback).** `podium-usb` + `podium-msc` export the partition
with the real identity, serial, SysInfo and Checkpoint EVPD. A Mac mounts it
read-write and Finder shows the device; a `touch` write and removal succeeded
(**LIVE**, 2026-12-12 16:12Z). This is not the guest's own stack and no
iTunes/Finder library sync has been observed. The repo rule forbids answering
SCSI for the guest.

---

## 11. Power, PMU, thermal

| Item | Detail | Grade |
| --- | --- | --- |
| PMU | PCF50635 at I2C `0x73`; MBCS1 `0x4B`, OOCSTAT `0x12`, INT3 `0x03` | STATIC + LIVE |
| Backlight | `0x28` duty, `0x29` bit 0 enable; model maps 0..63 to 0..32 | LIVE (`bl=3`) |
| Power off | `0x0C` bit 0 -> `mach_request_poweroff` | STATIC |
| Battery | `0x54` refresh; Li-ion curve crosses the OS's 3600 mV gate at 3 % (`0x082B2EE0`) | HOST |
| Dock ID | ADC channel 7 = 1023 (nothing); charger ID channel 2 = 0 (`0x082DC208`, `0x08363C94`) | HOST |
| Cable | one source `usb_bridge_cable()`, cached 250 ms; `0x4B` then `0x12`, latch `0x03` | LIVE |
| Idle | WFI at `0x22008948`; no host sleep; 25 % of 4 cores, 53–62 C | LIVE |
| Wedge | 100 % core at `pc=0x0F000880`, `cpsr=0x60000093`; watchdog restarts after 10 s | LIVE, fixed |

The backlight is the guest's own setting and the front end mirrors it. A "lit"
capture therefore needs the guest's Backlight = Always On or ordinary input,
never a debug keep-awake hack.

---

## 12. RepriseOS: patches, RVX, eApps

RepriseOS is the same 2.0.5 OS plus a CFW payload and load-time patches. It adds
extensions, themes, a crash reporter, larger-library support (block-cache and
read-ahead sizing, artwork sharing, a 16-bit track count) and the boot menu.

**Hook sites** are ids in `repriseos-main/rvx-sdk/rv_sites.h`; kinds are `CALL`,
`VTABLE`, `ENTRY`, `INSERT`, `WORD`, with filters that may call
`rv_hook_next`. Sites that matter for vPod:

| Site | ID | Use |
| --- | --- | --- |
| `Settings_Property_slot` | `0x7986A911` | add a Settings row |
| `Main_Action_slot` / `Music_Action_slot` | `0x76BD65FC` / `0xDE5A9F88` | top-level menus |
| `NowPlaying_Action_slot` | `0x91F302DF` | Now Playing |
| `InputWheel_ConsumeMotionAndExtra_entry` | `0x0E1133A7` | wheel filtering |
| `Sleep_Idle_call` / `System_PrepareDiskMode_*` | `0xF2E66B34` / `0x77E6E334` | power, disk handover |
| `EAppBlocks_Acquire/Release` | `0x6F66438B` / `0x222C6A08` | homebrew memory |
| `GamesService_ScanBuiltInRoot`/`ScanDiskRoot` | `0x047BF59D` / `0x5B40B3E9` | game discovery |

**RVX:** one `.rvx` in `/Reprise/Extensions/`, one ELF module per extension,
linked at 0 and relocated into the Apple heap; the descriptor names hooks,
screens, settings and rows. Data lives in `/Reprise/Data/Extensions/<id>/`.

**eApp:** flat image of at most 1 MiB, RGB565 320x240 `frame` callback,
read-only package files, data folder `/Reprise/Data/Apps/appdata_RW/<id>/`, four
save slots of 100 KiB. No network API, so it needs a hypercall or a file request.

**Guest set:** 14 files in `firmware/guest/classic-2.0.5/extensions/`
(`album-artists`, `appearance`, `bluetooth`, `clicker-modes`, `dsp`,
`equalizer`, `eu-volume-limit`, `file-info`, `homebrew`, `iap-auth-bypass`,
`playback-queue`, `reprise-update`, `wifi`, `youtube-music`; tag v0.5.3).

`youtube-music.rvx` adds **Music -> YouTube Music**. The owner wants it in the
**Apps** menu, with a not-signed-in screen that offers "go to Wi-Fi" and a
Refreshing Library / Connected style panel. That is a placement and state change,
not a new feature.

**Failure modes:**

| Symptom | Evidence | Status |
| --- | --- | --- |
| Extension crash on boot | vendor: names and skips it until `.rvx` changes | STATIC |
| "Radio control isn't available" | owner, 2026-12-14; `bluetooth.rvx`/`wifi.rvx` use hypercall `0x101` ops 2..11 | OWNER |
| YouTube Music crashes on sign-in | owner; calls `YTM_AUTH_BEGIN` then poll | OWNER |
| Crash before a menu | stale runner `7f94437b` with the old reset path; fixed by `1d14bc03` | LIVE |
| Held-Menu exit wedges input | front end/hibernation handoff; reboot clears | LIVE, pre-existing |

---

## 13. What vPod models today

| Area | File / function | Line |
| --- | --- | --- |
| Machine and devices | `firmware/runner/s5l8702.c` (5,937 lines) | `disp_compose` 2139, `frame_poll` 2637, `wheel_input_msg` 3102, `pmu_write` 3441, `codec_write` 3722, `dsp_job` 5248 |
| DSP trace | `s5l8702.c` | `dsp_job_trace` 5019 |
| Hooks | `firmware/runner/hle.c` | `classic-output` 340 |
| Clicker/PCM | `firmware/runner/dev_i2s.c` | `guest now playing` 309 |
| USB | `dev_dwc2.c`, `usb_bridge.c`, `usb_bridge_dwc2.c` | — |
| Front end/input | `firmware/poc/podium-emulator.c` | wheel config 4203 |
| Pad | `firmware/poc/iridium-wheel-pad.h` | `iwp_compass` |
| Disk/identity | `podium-drive`, `podium-usb`, `podium-msc.c` | — |
| Guest set | `tools/make-firmware-disk.py`, `tools/iridium-reprise-update` | — |

---

## 14. Feature-parity checklist (Classic 7G)

| Feature | Status | Evidence |
| --- | --- | --- |
| Boot to Language / main menu | LIVE | `boot-main-menu.png` |
| Menus and 8 compass zones | LIVE | Music row 1 -> 6 |
| Cover Flow | LIVE, 24 fps | two 24.4 fps intervals |
| Now Playing | LIVE earlier, not reached 2026-12-13 | `AGENTS.md` 05:40Z; `songs 0` |
| Audible music | PARTIAL | DSP + ALSA bytes, no mic pass |
| MP3 / AAC | PARTIAL | minimp3 / FAAD2; host tests, live bytes |
| ALAC, WAV, AIFF, Audible, gapless | UNKNOWN / none | no decoder, no measurement |
| EQ, volume limit, sound check | CODE-ONLY | `dsp.rvx`, `equalizer.rvx`, `eu-volume-limit.rvx` |
| Clicker, four modes | HOST | `test-clicker`, peak 8 |
| Volume bar, 1 px per step | NOT PROVEN | blocked by no track |
| Videos | NOT ON CLASSIC | helper not built; media roots invisible |
| Movie audio, OSD, seek | NONE | `VIDEO-PIPELINE.md` |
| Photos, slideshow | NONE | no `ss_*` service |
| Games, encrypted + signed | LIVE | Asphalt 4, Tetris |
| Spore Origins | FAIL | crash / unsupported |
| Decrypted game payloads | REFUSED | OS signature check |
| Library from real iTunesDB | LIVE | 148 tracks, main menu art |
| Artwork in Cover Flow | PARTIAL | side-cover grid |
| Playlists, shuffle, Genius, podcasts, audiobooks | UNKNOWN | not exercised |
| Clock / World Clock | LIVE | 30 s, no white pane |
| Alarms, sleep timer, stopwatch, notes, calendar, contacts | UNKNOWN | not exercised |
| Settings persistence | LIVE | Backlight changed and restored |
| Hold / screen lock | LIVE | `test-overlay-gate` |
| Disk mode (Linux, real id) | LIVE | Mac mounted read-write |
| Guest USB mass storage | FAIL | CSW 1, `02/04/01` |
| Finder / iTunes sync | NEVER | no run |
| Bluetooth audio | BROKEN (owner) | extension error |
| Wi-Fi settings | BROKEN / unverified | `wifi.rvx` installed |
| YouTube Music | CRASHES (owner) | sign-in crash |
| FM radio / remote | HOST only | dock tests |
| Battery / charging | PARTIAL | curve + cable; charge icon unverified |
| Sleep / wake | PARTIAL | guest sleeps, host does not |
| Thermal | 54.9 C measured | journal 00:45Z |

---

## 15. Parity gap list

Ordered by user impact. Each names the smallest experiment that turns the claim
into a measurement.

1. **Guest USB sync (blocks iTunes/Finder).** LIVE CSW 1/`02/04/01`; STATIC arbiter. Run with the Mac attached and `VPOD_PC_HIT` at `0x081D8258`, then `0x081DC004`: did the yield run, did the release start? If not, walk the event-8 table at `0x08996CFC`. No model change before that trace.
2. **Audible music.** Boot the 148-track view, open one MP3, confirm Now Playing advances, record 10 s with `tools/audio-mic-check` at low volume, compare spectral peaks with the source. Fail on 0:00 or silence.
3. **Library reliability (`songs 0`).** Boot the same view twice, read the `iTunesDB` hash before and after, list Music rows, capture the panel. A repeatable pass makes the 2026-12-13 failure a mount-state bug.
4. **Volume bar, 1 px per step, correct direction.** Now Playing with a track, a slow 8-detent sweep, panel frames at each detent; count pixels. Repeat fast. Pass = monotonic, no jump over 4 px per detent.
5. **Counts per row (6 vs 8 vs 24).** Run `WHEEL_UNITS=6` and `8` from row 1, count rows per 10 detents. Pick the value that matches 10, then fix the doc and the hook once.
6. **Cover Flow side-cover grid.** One album with known art, three positions, decode the layer descriptors. If the side layers point at the placeholder texture, fix the guest's thumb cache, not the compositor.
7. **Main-menu pacing (13–15 fps).** `HOOK_STATS=1` plus `HLE=ata-read,ata-write` on one animation; compare traps and fps against the unpatched run. No compose-cap change without this number.
8. **Photos.** One-photo database with `make-photos.py`, open Center, capture the panel. Expected fail; the trace shows whether black comes before or after `load_application(9)`.
9. **Video on the Classic.** Build `podium-video`, expose the view read-only, put one H.264 `.m4v` in Music, select it, capture the panel and `mp_*` trace.
10. **Clicker by ear.** Owner taps at low and high volume on speaker, 3.5 mm and Bluetooth; record with the Mac mic and compare with the music floor. Then decide whether to model the PWM.
11. **Bluetooth / Wi-Fi / YouTube Music.** Boot RepriseOS, open Settings > Bluetooth, Wi-Fi, then YouTube Music > Sign in; capture the panel and the crash report. Fix the hypercall op that fails before changing UI.
12. **Spore and teardown.** Install the original bundle, launch, capture the panel and the `eapp`/signature trace; compare its `Manifest.plist` and `.sinf` with a working title.
13. **Idle heat.** 10 min on the main menu with `TICK_PROF=1`, then a run that turns WFI into a host `clock_nanosleep`; repeat. Pass = same frames, CPU below 5 %.
14. **YouTube Music placement.** Move the row to the Apps site, boot without Wi-Fi, capture the "not connected / go to Wi-Fi" screen.

---

## 16. Limits

No claim here covers a real sync, audible music, a Classic video, a photo, a
diagonal touch on camera, or a Bluetooth route. Another IPSW build can move an
address, so confirm its prologue guard. Rockbox, PodBox, RockPod and the sync
protocol are separate plan files.
