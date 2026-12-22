# Chikuma × Y2 mental model: current vPod state, Chikuma map, and implementation hooks

Date: 2026-12-17
Author: Freebuff
Status: research, static evidence and proposal. No code was changed, no guest was run, and no Y2, player or host was touched. Claims marked STATIC are from source/data inspection; claims marked OPEN are not proven.

---

## What I read

- Repo rules and current truth: `AGENTS.md`, `docs/plan/README.md`, `docs/plan/00-mental-model.md`, `docs/plan/01-implementation-plan.md`, `docs/plan/02-firmware-matrix.md`, `docs/plan/04-retail-and-reprise-internals.md`, `docs/plan/09-device-map.md`, `docs/plan/16-owner-missions-2026-12-16.md`, `docs/plan/contrib/README.md`, `docs/plan/contrib/freebuff/TASK.md`.
- Product/RE notes: `docs/MICROPHONE-RE.md`, `docs/FM-RADIO.md`, `docs/CAR-STEREOS.md`, `docs/USB-ACCESS.md`, `docs/MODES.md`, `docs/GEMINI-VOICE.md`, `docs/evidence/2026-12-15-y2-audio/README.md`, `docs/evidence/2026-12-17-readback-flash-package/README.md`.
- Runner and front end: `firmware/runner/s5l8702.c` (7,452 lines), `firmware/runner/dock.c` (1,190 lines), `firmware/runner/acc.c/.h` (471 lines), `firmware/runner/dev_i2s.c`, `firmware/runner/dev_dwc2.c/.h`, `firmware/runner/usb_bridge.c/.h` (2,338 lines), `firmware/runner/usb_bridge_dwc2.c`, `firmware/runner/pmu_cable.h`, `firmware/runner/cable.c/.h`, `firmware/poc/podium-usbd` (1,247 lines), `podium-port`, `podium-usb`, `podium-msc.c`, `podium-radio-ctl`, `podium-emulator.c` input paths, `firmware/poc/tests/test-dock.sh`, `test-cable.c`, `test-present.sh`.
- Stock Y2 Android firmware inputs: `wifi-enabled-system-rom-for-y2/original_system.img` (820 MiB) and extracted `/tmp/y2-stock/{audio_policy.conf,build.prop,libaudio.primary.default.so}`, plus stock kernel image `/tmp/y2-vmlinux.bin`. Sibling Y2Linux DTS: `/Users/ryan/Documents/GitHub/y2linux/kernel/dts/innioasis-y2.dts`.
- Classic guest inputs: `firmware/guest/classic-2.0.5/{osos.bin,reprise.bin}` and flat bodies `firmware/.cache/classic/qemu/{osos-2.0.5.body,reprise.body}`; guest extension set under `firmware/guest/classic-2.0.5/extensions/`.
- RepriseOS inputs: sibling `/Users/ryan/Documents/GitHub/repriseos`: `docs/iap-auth.md`, `rvx-sdk/osos-2.0.5.{ld,h}`, `payload/rvx/{menus.c,native_panes.c,native_templates.c}`, `payload/ui_visibility.c`, `payload/patches/sites.h`, and the iAP auth bypass extension material. The local copy `repriseOS-extensions/` and `/Users/ryan/Documents/GitHub/y2linux-vpod/repriseOS-extensions/` were checked for existing extension hooks.
- Chikuma material: all 48 pages from `https://chikuma.ringum.net/` (text extracted to `/tmp/chikuma-docs/txt/`), especially `architecture`, `architecture_devices`, `architecture_accessories`, `architecture_usb`, `architecture_media`, `architecture_sm1`, `architecture_input`, `architecture_power`, `architecture_storage`, `architecture_kernel`, `architecture_memory`, `architecture_bootchain`, `architecture_settings`, `architecture_ui`, `architecture_archive`, `re_restore`, `running_device`, `running_bringup`, `status`, `features`, `progress_2026-12`.
- Public Chikuma subprojects: `https://github.com/manz/sosumi` at commit `9e0c8d3` and `https://github.com/manz/x17` at commit `11919a7`, shallow clones in `/tmp/chikuma-ref/{sosumi,x17}`; READMEs, specs and source layout read.

Source-availability finding: the main Chikuma firmware tree is **not publicly available**. The docs link no repository, `https://github.com/manz/chikuma` returns HTTP 404, and the `manz` public repositories checked are only `sosumi` and `x17`. The docs name internal paths (`chikuma/drivers/hw/mikey.zig`, `chikuma/kernel/...`, `chikuma/ui/silver/prefs.zig`, `qemu-ipod/...`), but those files are not in a public tree. Therefore this map distinguishes **doc-verified** Chikuma behavior from **source-read** `sosumi`/`x17` material. The 48 site pages are the complete doc set; the local `*Chikuma.html` files in `/Users/ryan/Documents/GitHub/` are identical copies of one page (two sampled files have the same SHA-256 `857f2497…`), not the full documentation.

---

## What I ran

All commands were host-side, read-only static analysis. No live-device or flashing command was run.

1. **Hashes of the stock Y2 Android inputs and guest images**

```text
483a3e7790abf695a45d3d5fd76942d467d1eca2358ae4a8061e985e07e33dbc  wifi-enabled-system-rom-for-y2/original_system.img
988911a4aa2cb6a5dabd1802135cd3a3f51be7327319d020d0d93c24b0b132d7  /tmp/y2-stock/audio_policy.conf
4be3a9ab64d8d97a12a4b4ca492d83cf5e95b0c1083e1299d5d33d40b1867154  /tmp/y2-stock/build.prop
5c5162f6a68f7db57febd050ee88cc886779dcce5948937149d6cd211eb0e6de  /tmp/y2-stock/libaudio.primary.default.so
df9f6945121e63ab38c568973a2b706ec544717d58bed8d49c17c531ee672125  /tmp/y2-vmlinux.bin
660eb6ff5f498bb1a75e85f1f9921bf0c753525a8bca9b4fa47ed260e5ad0f1e  firmware/guest/classic-2.0.5/osos.bin
fd1c157dac402dd052dfee801e234411795979df911edf923e78b2fbb61a8b27  firmware/guest/classic-2.0.5/reprise.bin
d7669f9266e7cae15867248eeb9c34a2711f1f9a1f3cf40132ef86d9fdbf8224  firmware/.cache/classic/qemu/osos-2.0.5.body
fd1c157dac402dd052dfee801e234411795979df911edf923e78b2fbb61a8b27  firmware/.cache/classic/qemu/reprise.body
```

`reprise.bin` and `reprise.body` are identical; `osos.bin` has an `0x800`-byte header in front of the flat body. Guest VA mapping for disassembly: `flat_file_offset = guest_va - 0x08000000 + 0xAF98` (same as `file_offset + 0x07FF5068`). `osos.bin` file offset = `flat_file_offset + 0x800`.

2. **Stock Android audio policy and HAL**

- `audio_policy.conf`: parsed all input/output profiles.
- `strings -a /tmp/y2-stock/libaudio.primary.default.so`: confirmed the input-device logging list (communication, ambient, builtin mic, Bluetooth SCO headset, wired headset, aux digital, voice call, back mic, FM, MATV) and the `DEVICE_*`/`MUX_IN_*` name tables.
- Python/Capstone decode of `AudioAnalogControl::AnalogSetMux` at shared-library file offset `0x5cf2c`:
  - PC-relative device table pointer pool at `0x5cfc8` = `0x39400`; `0x5cf38 + 8 + 0x39400 = 0x96340`.
  - PC-relative mux table pointer pool at `0x5cfcc` = `0x3964c`; `0x5cf4c + 8 + 0x3964c = 0x965a0`.
  - Entries are fixed 32-byte name records. Index order gives the numeric enums in the table below. `AnalogSetMux` branches test `DEVICE_IN_PREAMP_L/R` (`0x10`/`0x11`) and muxes `MUX_IN_MIC1/2/3` (`0x8`/`0x9`/`0xa`) and `MUX_OPEN` (`0x10`); PMIC analog writes target registers `0x700`, `0x702`, `0x706`.
- `strings -a /tmp/y2-vmlinux.bin`: confirmed `Accdet_Driver`, `/dev/eac`, MT6323 PMIC, ACCDET headset-detect/mic-bias/key messages (play/pause, next, prev, volume up/down), and MTK AFE audio strings.

3. **Y2Linux DTS audit** (read-only, sibling tree)

`/Users/ryan/Documents/GitHub/y2linux/kernel/dts/innioasis-y2.dts`:

- `afe: audio-controller@11220000`: `interrupts = <GIC_SPI 104 IRQ_TYPE_LEVEL_LOW>`.
- `pwrap@1000d000` / `pmic` (MT6323): PMIC interrupt parent `<&pio>`, `interrupts = <25 IRQ_TYPE_LEVEL_HIGH>`; pio controller uses `GIC_SPI 113 IRQ_TYPE_LEVEL_HIGH`.
- `keypad@10011000`: `interrupts = <GIC_SPI 116 IRQ_TYPE_EDGE_FALLING>`, keycodes `KEY_VOLUMEDOWN KEY_VOLUMEUP`.
- `i2c1` CS43131 at `0x30`: ready-status polling, no IRQ; comment says the codec polls the jack.
- No `mediatek,mt6323` audio-codec child node, no ACCDET child, no VUL capture DAI/link in the sound node. `sound` has only `mediatek,platform = <&afe>; audio-codec = <&dac>; audio-amp = <&amp>`.

4. **Classic guest disassembly and data scans** (Capstone, flat body)

- Verified `VoiceMemos_AddRecording` at `0x08030fc8` loads `[browser+0xf50]` (`MediaBrowser_voice_memos`) and returns `-0x31` when absent. `MainMenu_Activate` at `0x08226fb0` disassembles with the corrected mapping.
- Disassembled `SettingsModel_ResetMainMenu 0x081e1024` (loops `0x21` = 33 entries of 20 bytes at BSS table `0x08a815f0`), `SettingsModel_ToggleMainMenuItem 0x081e3460`, `SettingsModel_ApplyMainMenuPreferences 0x081e2a50`, `MenuItem_SetVisible 0x08194ff0`, `MenuList_QueryProperty 0x08194c2c`, `MenuItems_RegisterAll 0x081951cc`.
- Searched the flat body for direct PC-relative `add` references and literal pointers to the `VoiceMemosSupported` string at VA `0x08146c98` (flat offset `0x151c30`) and to the `0x0dad07a4`/`0x0dad0792` resource IDs. Resource IDs appear in resource/literal data at VAs `0x081e29a4`, `0x083fd720`, `0x083fda98`, `0x08407bf0`, `0x08409324`, `0x087deb24`, `0x087deae8`, `0x087debb0`, etc. No direct code xref to `VoiceMemosSupported` was found. The surrounding block is a contiguous key blob (`PowerInformation`, `WillFlash`, `USB`, `FireWire`, `VoiceMemosSupported`, `VoiceMemoFormats`, `UpdateMethod`, `MaxFWBlocks`, `FWPartSize`, `AutoRebootAfterFirmwareUpdate`, `ReservedMB`, `VolumeFormat`, `HFSPLUS`, `FAT32`, `ForcedDiskMode`, and more), which looks like a SysCfg/SysInfo-style descriptor or data blob, not a plain string literal table.
- RepriseOS `payload/rvx/menus.c` read: `MenuItem_SetVisible` hook site `0x9c27e8b1`, `MenuRow_visible = 0x64`, `MenuRow_id = 0x30`; stock Settings row claims and extension Main/Music action hooks are present. `payload/ui_visibility.c` patches main/music-menu settings property handling (`0x8909`/`0x890a`).

5. **Chikuma source/docs checks**

- `curl -s -o /dev/null -w '%{http_code}' https://github.com/manz/chikuma` -> `404`.
- `git -C /tmp/chikuma-ref/sosumi rev-parse --short HEAD` -> `9e0c8d3`; `x17` -> `11919a7`.
- Read `sosumi/README.md`, `docs/{cleanroom,reading,x17-import}.md`, `specs/{aac,mp3,alac,opus,dsp,formats}.md`, `x17/README.md`, `docs/sm1/{handbook,reference}.md`, and the 48 doc pages.

6. **Checks not run**

- No runner build, host test, `tools/hwmap check`, camera, microphone, USB host or Y2 SSH run: no source file changed in this task. The readback package files from the earlier task are untouched.
- No proof email was sent.

---

## What I observed

### 1. vPod in its current state

The system is two nested machines, as `docs/plan/00-mental-model.md` says:

```text
Iridium selector / front end (podium-emulator, podium-conduit)
  -> guest firmware (retail 2.0.5, RepriseOS, Rockbox 6G/Video, PodBox, RockPod)
  -> vPod compatibility runner (cpu, s5l8702.c or pp5022, hle, frameout, vdisk)
  -> Linux services (podium-usbd/usb/msc, ALSA, DRM, input, sysfs, raw-gadget)
  -> Y2 hardware (MT6582, MT6323 PMU/audio, CS43131 DAC, MT6627 FM, USB OTG, Wi-Fi/BT)
```

Current truth (from `docs/plan/README.md`, 2026-12-16 update, and code). Status labels: **LIVE** = measured on the player; **PARTIAL** = some path works; **STATIC** = code/doc fact; **OPEN** = unproven.

| Area | Current state in this tree | Grade |
| --- | --- | --- |
| Classic boot/UI | Retail/Reprise boot to main menu; menus, Cover Flow, compass input and the 148-track view work on the player | LIVE (prior evidence) |
| Classic DSP audio | Host `dsp_job()` decodes MP3 with minimp3 and AAC-LC with FAAD2 into the guest ring; guest I2S TX reaches ALSA. No clean microphone pass and no long run | PARTIAL |
| Classic capture | `s5l8702.c` has **no I2S RX/DMA path and no `acc_capture_frame()` call**. `acc.c` capture is wired only through PP502x `dev_i2s.c` (PC FIFO read). `acc_detect_counts()` still sees the dock remote through `dock_presented()` in `s5l8702.c`. | STATIC gap |
| Classic Mikey | Only reg 0 (`0x05`), reg 6 (`0x00`) and reg 5 volume edge bits (`0x01/0x02/0x04/0x08`) with 100 ms clear. A one-shot 6 s wake hack toggles one cached byte in the guest headphone object at `0x089d3524` (+5) to make `HPhoneDetTask` signal event `0x40`, then sets it to 1 and stops. No centre button, identify/link, jack GPIO model, mic bias or periodic replug handling. | STATIC gap |
| Classic USB | Guest DWC2 bridge and Linux fallback exist; guest mass-storage TEST UNIT READY still returns `02/04/01`; guest USB disk arbiter release remains open. Linux disk mode with real identity mounts on a Mac and round-trips a file. | PARTIAL / LIVE fallback |
| FM Radio menu | `dock.c` answers the 30-pin-style iAP remote on Classic UART0; it declares General + Simple Remote + Display Remote + RF Tuner (`0x8D`), options `0x0E`, device ID 3; car profile is General + Advanced Remote (4) with unauthenticated ID 0. Dock UART model is wired in `s5l8702.c` (`uart0_tx_sink` -> `dock_guest_byte`, `uart0_pump` -> `uartc_push` + IRQ 24), and `dock_presented()` controls the detect contact. The menu has not been verified on the panel, and the auth gate is unresolved for retailOS without a bypass. | PARTIAL / HOST + STATIC |
| Boot/disk/system update | Chikuma reproduced mask ROM, EFI bootloader, WTF recovery, standalone disk-mode window and vendor SCSI `0xC6`; the OS boots from ATA/CE-ATA with a 4K-sector RMW rule. vPod seeds boot state directly, exposes Linux disk mode when no guest runs, and does not implement bootloader disk mode. | STATIC / contract |
| Radio audio on Classic | `dock.c` controls the tuner and state files, but `acc_capture_frame()` is not called by `s5l8702.c`, so the Classic's capture path cannot carry FM/mic audio yet. | STATIC gap |
| Voice Memos | Guest has `VoiceMemos_AddRecording`/`MediaBrowser_voice_memos`; no Y2 capture path into Classic. Main-menu row gate is not yet proven. | OPEN |
| USB data-host vs charge-only | `dock_presented()` withdraws the remote when `usb_bridge_vbus()` is true, and that function is simply `g_fd >= 0`. See §5 below for why this is not yet a host-vs-charger detector. | STATIC gap / needs live test |
| Display/games/photos/video | Display and Cover Flow work; signed games run (Asphalt 4, Tetris); Spore fails; Classic video/photos/movie audio/OSD/seek are not implemented on Classic. | LIVE / gap |
| Power/time/thermal | Battery curve and charger signals improved; guest clock still shows Nov 2053 in prior runs; idle guest burns ~1 core and runs warm. | PARTIAL / gap |
| Mode selection/disk mode | Iridium selector starts guest modes; idle USB role `/data/podium/usb-when-idle` has `ipod / disk / mtp / none`; Linux disk export works when no guest runs. Apple bootloader standalone disk mode is not implemented as a vPod mode. | PARTIAL |
| Memory / processes | Guest runs 64 MiB DRAM; vPod's MMU/DRAM model is enough for retail and Reprise and has no guest process-isolation layer like Chikuma's Unix side. | OPEN / low priority |

Not needed for retail parity; the memory/process row matters only if vPod adds a guest-side daemon or stricter fault containment.

Key code facts behind the capture/Mikey/FM gaps:

- `s5l8702.c` includes `dock.h` and calls `dock_reset()`, `dock_guest_byte()`, `dock_poll()`, `dock_guest_available()`, `dock_guest_read()`, `dock_guest_configured()`, and `dock_presented()` (in `acc_detect_counts()`). It does **not** include or call `acc.c` capture functions or `acc_refresh()`.
- `s5l8702.c` DMAC0 handles I2S TX only: `dmac_audio_dest()` tests `c->dst` in the I2S window, copies source bytes from guest RAM, and calls `i2s_out()` at the guest's sample cadence. There is no channel direction check for I2S RX and no `acc_capture_frame()`.
- `acc.c` is already source-agnostic: `/data/podium/accessory/mic` and `/data/podium/accessory/fm` state files select `wanted_kind()`; `PODIUM_MIC_CAPTURE`/`PODIUM_FM_CAPTURE` can be `alsa:NAME` (spawns `arecord ... -r 44100 -c 2 -f S16_LE`) or file paths; `acc_capture_frame()` returns one stereo 44.1 kHz frame. This is reusable for Classic if the guest's capture FIFO/DMA path calls it.
- `acc_detect_counts()` returns `860` when `dock_presented()` is true (and PMU `0x52` bit 0), else `1023` (open). `dock_presented()` is true when no external UART accessory owns the link, no USB bridge is open, and either the FM state file is on or the 3.5 mm jack bit is set.
- `s5l8702.c`'s Mikey model resets reg 6 to `0x00` (bits 0-1 clear = accessory present) independently of jack state. This is a placeholder identity, not a full identify state machine.
- `s5l8702.c` physically maps Y2 volume keys to Mikey volume bits: `V/v` = volume-up press/release, `N/n` = volume-down press/release (`s5l8702_wheel_key` -> `mikey_volume_event`). The front end maps Linux `KEY_VOLUMEUP/KEY_VOLUMEDOWN` to those frames (`podium-emulator.c` around the hardware volume handler). Center/Select from the player wheel is still the wheel's own button path, not Mikey's remote center button.

#### Guest support today (Classic 6G/6.5G/7G target)

All entries below are from existing repo evidence (`docs/plan/02-firmware-matrix.md`, `docs/GUEST-MENUS.md`, `evidence/revision-20261210/`, `AGENTS.md`), not new runs.

| Guest | Proven state in this tree | Gaps and implications for this work |
| --- | --- | --- |
| Retail OS 2.0.5 | Boots to main menu; menus, Cover Flow, wheel and signed games work on the player. Host decodes MP3/AAC-LC; Linux disk fallback mounts on a Mac. | Guest USB TUR `02/04/01`; ALAC/AIFF/WAV absent; Classic capture, Mikey identify, video, photos and Radio menu unproven. iAP auth gate applies. |
| RepriseOS 0.5.3 | Boots to main menu; retail UI/wheel work; RVX + eApp; `wifi`, `bluetooth`, `youtube-music` installed on the player (2026-12-12). | Same retail hardware gaps; `iap-auth-bypass.rvx` exists in the tracked extension set, but player install/active state is unverified. Voice Memos always-on and Radio visibility need the gate trace plus an RVX/host hook. |
| RevisionOS | One player run (`evidence/revision-20261210/`) reached the guest UI and was navigable through the real evdev path, but boot is flaky: 3 of 10 runs stopped at `presents 1`, PC `0x22003b70`; another logged run (`docs/GUEST-MENUS.md`) wedged in IRQ mode at `0x3080` with 32,193 empty frames. | Fix boot stability first. It is a retail-family derivative; image/runtime addresses differ from 2.0.5 and must be fingerprinted/traced. Do not assume RepriseOS RVX hooks or 2.0.5 call sites apply unchanged. |
| RevaliOS (named RevolaOS in repo licence notes) | No local image, source, plan entry or vPod run found in this pass. | Unknown. Obtain the image/source, fingerprint it and trace its menu/auth code before reusing any retail or RepriseOS hook. |
| Rockbox 6G (`ipod6g`) | Boots, paints, takes wheel/keys and reads the vPod disk. Its own USB stack enumerated `05ac:1261` and served a read-only disk (2026-12-12); DWC2 setup-packet fix built but not deployed/tested. | Rockbox uses its own drivers and a one-count-per-detent wheel override; Classic recording/FM hardware paths are absent and accessory/iAP behavior is untested. |
| PodBox | Upstream supports Classic; only `ipodvideo` local builds are cached. The Video build cold-booted and drew its own UI on the PP5022 player path. | No Classic `ipod6g` build has run in vPod; needs the same acceptance suite as Rockbox 6G. |
| RockPod | Upstream supports Classic and claims MFi digital audio over the dock; only `ipodvideo` local builds are cached and Classic is untested. | Its MFi/iAP digital-audio path is a useful stress test for `dock.c`/auth after a Classic build is obtained. |

### 2. Chikuma source and documentation map

The docs say which components are in the clean-room firmware and which behaviors were measured on a real 6.5G. Internal source files are not public, so the exact implementation of each is not available to copy; the behavior and gate results in the docs are.

| Subsystem | Chikuma facts (docs/source read) | vPod today | Concrete lesson / hook |
| --- | --- | --- | --- |
| Boot chain / recovery | Reproduced mask ROM, Apple EFI NOR bootloader (40 modules), WTF recovery stage and OS boot chain. The bootloader starts standalone disk mode when the reboot reason asks for it; the disk-mode image lives in the firmware partition and can be replaced by Chikuma's own before Apple's. | vPod loads flat guest bodies and seeds boot state in the runner; no bootloader/WTF emulation and no standalone disk-mode path. | Use the documented boot chain as the contract for boot-state seeding and reboot reasons; add bootloader disk mode as a host/guest mode instead of trying to emulate the full bootloader. |
| Kernel / scheduling | RTXC task table with 34 tasks/names/priorities recovered; priority inheritance for every mutex; 4.4BSD timeshare on user tasks (four classes); CPU speed follows measured load; disk work loop blocks on queue/completion IRQ. | vPod models guest time and some guest task state, but idle guest still burns a full core; host sleep is not implemented. | Treat guest WFI/idle as a host sleep point; emulate blocking disk/USB tasks instead of spinning; use priority inheritance behavior to validate task model. |
| Devices / interrupt timing | QEMU models PMU, I2C, LCD panel (MIPI + diagnostic command sets), display pipe (six layers, 216 Hz tear IRQ), touchwheel, ATA 4K-sector refusal, CE-ATA, DWC2 device, VIC + external interrupt groups, timer blocks, DMA, AES, SHA-1, SPI NOR, sm1/video decoders, I2S, dock UART, Mikey, piezo. I2C completion publishes status and IRQ at the same instant; interrupt timing is exact. | vPod has models for all major blocks, but coverage holes remain; `09-device-map.md` lists UART/IRQ, Mikey/UPHY, RTC, video and idle gaps. | Use the device list as the coverage checklist. The I2C "one state machine, two completions" rule is directly applicable to `dev_i2c`/`s5l8702.c`: do not split polled and IRQ completion paths. |
| Input / wheel | One wheel packet carries buttons, touch bit and position 0..95 (IPv4-style 96-unit turn); acknowledge every packet because the line stays held. Deadband is 6 units; consumer dividers: plain list 5, media list 4 or 6 by row height, Cover Flow 4; acceleration doubles every 350 ms under 20 ms/packet to x16 (x32 media), resets on direction change or 400 ms idle. Held-key modes (`repeat`, `hold`, `hold swallow release`); 500 ms/1000 ms thresholds. Hold switch sits behind PMU on I2C and is read before delivering a button event. | vPod wheel model has 96-unit/packet handling and an 8-unit default hook; `04` notes conflicting 6/8/12/24 lists; only 8 has run on device. Hold switch model exists (`pmu` hold bits). | Adopt Chikuma's measured per-consumer divisors and acceleration curve in the wheel model/HLE hook instead of a global `WHEEL_UNITS` default; verify against retail 2.0.5 with the paired Classic camera test. |
| Clicker / piezo | Clicker is not in the wheel driver: a kernel task drives piezo using two timers (timer pair depends on board revision), gate and tone, 21 ms quiet gap; Chikuma uses 3 ms click set by ear. | vPod synthesizes a host tick after guest volume (2.5 ms decaying 3 kHz, peak 8/32767), gated by clicker mode. | Host tick is acceptable only if paired by ear with the real Classic; use Chikuma's timer/quiet-gap findings if modeling piezo timing becomes necessary. |
| Audio decode / sm1 | sm1 is ARM OptimoDE DESS (PrimeCell ID designer ARM, part 0x902); codec programs are in the firmware image. Chikuma/sosumi decoders: AAC-LC, MP3 (MPEG-1/2/2.5 Layer III), ALAC, mono Opus (CELT/SILK/hybrid) in x17 asm; bit-exact against reference twins; WAV/AIFF and Audible `.aa` not decoded/played yet. | Host decoder supports MP3 (minimp3) and AAC-LC (FAAD2) only; ALAC/WAV/AIFF/Opus have no runner decoder. | Keep the guest DSP job contract (`0x38500000`, IRQ 18, IRQ ring); add ALAC/WAV/AIFF/Opus in the host job decoder using the public codec specs and sosumi's modes/limits as a reference, not by replacing guest volume/EQ. |
| Audio output / codec | Volume is 256 internal levels; market volume cap is a SysInfo bit (cap 216); codec selected from SysCfg `Codc` record: Wolfson-style at I2C `0x1A` or CS42L55 at `0x4A`; CS42L55 uses one auto-incrementing two-byte write at reg `0x1A`; pause clears one flag while TX stays configured. | CS42L55 model maps volume regs and sample rate; output hook exists; no ADC capture model. | Capture the exact CS42L55 ADC/input register path from stock OSOS before implementing Classic capture; keep pause/resume behavior faithful rather than restarting DMA. |
| Mikey / headphone remote | Separate chip on I2C; headset plug powers/identifies it; center press interrupts firmware, firmware reads center reg and volume reg; bootloader holds jack-detect low/reset, firmware pin table makes it an input and Chikuma mirrors this; headset is identified on resume, Chikuma also watches pull/replug; works on real 6.5G for single/double/triple center click and volume; EarPods volume buttons need Chikuma's own handling because the original reads none from that headset ID. | Partial volume regs and one-shot wake hack; no center gestures, identify, jack pin model or replug. | Build the full 8-register model and jack GPIO contract described in §4 below. This is the direct path to retail Voice Memos. |
| iAP / accessories | iAP1 runs on dock UART and USB HID; iAP2 uses its own vendor interface; stock Classic refuses iAP2 lead `FF 5A`. Identify resistor bands on accessory-detect ADC; serial conversation after resistor detect. General, Simple Remote, Extended Interface, push-image, playback state/artwork implemented in Chikuma; iAP1 accessory auth not verified on real hardware; FM accessory best-effort; iAP2 not run in a car. | `dock.c` implements radio remote/car profile over UART plus RF tuner commands, `acc.c` exposes detect contact; iAP auth bypass not in stock runner; tests cover 62 packets on host. | Use Chikuma's iAP1 command/transport map as the oracle for the accessory side. Treat auth as a separate gate (see §5). Chikuma's iAP2 work cannot be assumed to be present in a retail guest. |
| USB / disk mode | DWC2 device with two configurations; mass storage disk hand-over; Apple vendor clock record via SCSI WRITE BUFFER (12 bytes); standalone disk mode shows disk after first firmware partition and refuses host writes in Chikuma (Apple's accepts certain writes); vendor SCSI `0xC6` subcommands: `0x90` load hash/reset cursor, `0x91` linear firmware-partition restore, `0x92` always good, `0x94` touch/rebuild partition table (dangerous, rewrote a real unit's partition table), `0x95` size in KiB. Disk mode ends on cable pull or host reboot; Chikuma also ends on host reboot. | Guest USB bridge and Linux disk fallback exist. Bootloader disk mode is not emulated. `podium-usbd` idle export supports `ipod / disk / mtp / none`. | For Iridium+vPod disk mode, reuse Linux `podium-usbd` identity/export path, not guest SCSI. Do not implement `0xC6` on guest SCSI; do not answer SCSI for guest. Standalone bootloader disk mode is a separate safe mode with read-only/owned window if added. |
| Power / charger / RTC | PMU reports three power sources; only the computer source wakes USB, the other two are power-only. Charger is a separate chip driven by GPIO (100 mA bootloader, 500 mA configured, 1 A/500 mA wall detection by ADC); speed governor four levels (1.2/1.1 V), full speed forced by backlight/drive/read-ahead/video/boost/USB/key; drive powers down after 1 s idle; light sleep at 2 min dark/not playing on battery; hibernate 30 min (not ported); codec powers down only on sleep/hibernate. RTC is 7 BCD registers on PMU. | vPod models PCF50635 PMU bits, battery curve, charger state; host clock bug remains; `usb_bridge_vbus()` is bridge-open not host detect; no hibernate. | Distinguish charger vs computer like Chikuma does (separate source bit). Add RTC BCD + SCSI WRITE BUFFER time set. Use idle/drive-power rules to address heat and battery life. |
| Settings / preferences | `Preferences` is `0xB8C` bytes, object image offset 4; loader writes defaults, then file, validates version, otherwise resets defaults. Default Home menu row set is Music, Videos, Photos, Podcasts, Extras, Shuffle Songs, Radio, with a separate gate hiding Radio. Hardware-dependent volume cap read from SysInfo. | `SettingsModel` in OSOS 2.0.5 has main-menu prefs and RepriseOS patches visibility; vPod does not yet expose native Voice Memos row. | Radio is in the stock default row set behind a gate; the right hook is the gate/visibility condition, not adding a new row. Check Preferences defaults in the guest disk. |
| Resource archive / UI / media | Screens are data records (`SCST`, `ITEM`, `SORC`, `CEVT`, `SEVT`); 8 navigator verbs dispatch from archive bindings; 20 Settings rows; text in 20 languages; compressed images. Display pipe moves transitions using hardware windows; video decoder is VPU-B; H.264/video/photo details in `architecture_media` and `status`. | vPod has resource volume mount and display compositor; video/photos on Classic are not working; `podium-video` not wired for Classic. | Chikuma confirms the guest's own UI resource records are the source of truth for remote bindings and menu rows. Use `MenuRow_visible`/resource row records for visibility hooks. |
| Performance work | Documented improvements on real hardware/Chikuma: Cover Flow raster 12–15 ms/frame (was 30–35), ~30 draws/s (was 22); idle Home 52% free CPU (was 22%); worst Songs scroll 18–26 ms (was 29–37); fast wheel spin shifts once instead of 32x; idle Settings 18 ms CPU/s (was 116); battery page worst frame 32–41 ms (was 110); local gate 43 s (was ~15 min); host uirun boot to Home 0.36 s with 11,122 tracks. | vPod Cover Flow is ~24 fps measured; idle heat 99% core; main menu 13–15 fps. | The wins come from **repainting less and doing fewer redraws**, not faster codecs alone. For vPod, prioritize guest-side hot hooks (menu/wheel event coalescing, damage/repaint avoidance, DSP/UI handoff) and WFI sleep. |

`sosumi` and `x17` source-read observations:

- `x17` is an assembler, emulator and test rig for sm1 (ARM OptimoDE DESS). `src/isa.toml` is the single source of truth for instruction forms; the docs state the ISA was recovered from silicon probes, and an emulator is gated byte-exact against silicon probe runs.
- `sosumi` contains clean-room x17 sm1 programs for AAC-LC (mode 0), MP3 (mode 1), ALAC (mode 3), mono Opus (mode 7), with reference twins in Zig and ffmpeg/afconvert comparisons. The README gives real-time budgets (e.g., AAC ~621K bundles per 1024-sample frame at 48 kHz, MP3 ~642K per 1152, ALAC ~2.28M per 4096 packet, Opus ~535K per 960). `sosumi` does **not** include Chikuma's main firmware, Mikey driver or UI code; those remain doc-only.
- This source is an oracle for codec mode limits and sm1 timing, not something vPod can link directly into the ARM guest without a port; the host DSP job decoder is the practical place for codec coverage.

### 3. Y2 internal microphone, Bluetooth microphone and volume-button hardware map

#### 3.1 Android audio IDs and routing

Stock `audio_policy.conf`:

- `global_configuration.attached_input_devices = AUDIO_DEVICE_IN_BUILTIN_MIC|AUDIO_DEVICE_IN_REMOTE_SUBMIX`.
- Primary input profile supports 8, 16, 32, 44.1 and 48 kHz, mono or stereo `PCM_16_BIT`, devices including `AUDIO_DEVICE_IN_COMMUNICATION`, `AMBIENT`, `BUILTIN_MIC`, `WIRED_HEADSET`, `AUX_DIGITAL`, `MATV`, `VOICE_CALL`, `BACK_MIC`, `ALL_SCO`, `FM`, `DEFAULT`.
- Stock HAL log strings list the same inputs and explicitly name `AUDIO_DEVICE_IN_BUILTIN_MIC`, `AUDIO_DEVICE_IN_BLUETOOTH_SCO_HEADSET`, `AUDIO_DEVICE_IN_WIRED_HEADSET`, `AUDIO_DEVICE_IN_FM` and the `AudioResourceManager` input selection path.
- AOSP `audio.h` numeric IDs used by this policy (known constants): builtin mic `0x80000004`, Bluetooth SCO headset `0x80000008`, wired headset `0x80000010`, remote submix `0x80000100`, FM tuner `0x80002000`. The HAL binary contains literal `0x80000004` at file offsets `0x454d6` and `0x6030a`; the other inputs are reached by bit tests/strings rather than a literal in this scan. This is why the named `AUDIO_DEVICE_IN_*` constants are the reliable interface.

MediaTek HAL analog enum values decoded from the name tables (STATIC, verified by table index):

| MediaTek HAL device | Value | MediaTek mux | Value |
| --- | --- | --- | --- |
| `DEVICE_IN_LINEINR` | `0x0b` | `MUX_IN_MIC1` | `0x08` |
| `DEVICE_IN_LINEINL` | `0x0c` | `MUX_IN_MIC2` | `0x09` |
| `DEVICE_IN_ADC1` | `0x0d` | `MUX_IN_MIC3` | `0x0a` |
| `DEVICE_IN_ADC2` | `0x0e` | `MUX_IN_LINE_IN` | `0x0b` |
| `DEVICE_IN_ADC3` | `0x0f` | `MUX_IN_PREAMP_L` | `0x0c` |
| `DEVICE_IN_PREAMP_L` | `0x10` | `MUX_IN_PREAMP_R` | `0x0d` |
| `DEVICE_IN_PREAMP_R` | `0x11` | `MUX_IN_LEVEL_SHIFT_BUFFER` | `0x0e` |
| `DEVICE_IN_DIGITAL_MIC` | `0x12` | `MUX_MUTE` / `MUX_OPEN` | `0x0f` / `0x10` |

`AudioAnalogControl::AnalogSetMux` only branches on `DEVICE_IN_PREAMP_L/R` and muxes `MIC1/2/3`/`OPEN`, writing PMIC analog registers `0x700`, `0x702`, `0x706`. The built-in and wired-headset microphone paths are analog PMIC input paths, not CS43131 (which has no ADC).

#### 3.2 Y2Linux IRQs and device map

| Function | Device / IRQ | Evidence | Status in Y2Linux |
| --- | --- | --- | --- |
| AFE audio controller | `audio-controller@11220000`, `GIC_SPI 104` level-low | `innioasis-y2.dts` | Node exists; only DL1/I2S playback and FM AWB capture DAI currently exposed |
| PMIC (MT6323) | `pwrap@1000d000`, PMIC interrupt `pio 25` level-high; pio parent `GIC_SPI 113` level-high | DTS `pwrap`/`pmic` nodes | PMIC node exists; no audio-codec child, no ACCDET child |
| Physical volume keys | `keypad@10011000`, `GIC_SPI 116` edge-falling; `KEY_VOLUMEDOWN`, `KEY_VOLUMEUP` | DTS `keypad` node | Keypad driver exists; front end maps to Mikey volume frames |
| I2C / codec | I2C0 `11007000` IRQ 44 (wheel); I2C1 `11008000` IRQ 45; CS43131 at `0x30` on I2C1 | DTS | `cs43131` DAC only; codec polls jack, no IRQ |
| Headset detect / mic bias | MT6323 ACCDET block behind PMIC; stock kernel has `Accdet_Driver` and `/dev/eac` | stock kernel strings | No ACCDET/codec binding in Y2Linux DTS; exact dedicated ACCDET interrupt number is not exposed in this DTS (PMIC parent is `GIC_SPI 113` / `pio 25`). Verify against the stock kernel DTS before adding a driver. |

Stock kernel/MIC evidence:

- `Accdet_Driver` strings include headset plug-in/plug-out, mic bias enable/disable after 5 s, hook-switch, key events (`PLAY_PAUSE`, `NEXT`, `PREVIOUS`, `VOLUMUP`, `VOLUMDOWN`, long/short press) and `accdet_call_state`.
- `/dev/eac` is the kernel audio-register interface used by the HAL; `AudioPlatformDevice::AnalogOpen` writes MT6323 power/clock/mic-bias/PGA registers through it.
- AFE capture path (from `docs/MICROPHONE-RE.md`): PMIC ADC uplink -> MT6582 internal ADDA (`0x0114` `AFE_ADDA_UL_SRC_CON0` bit 0 + rate bits `[20:17]`, `0x0120` ADDA UL input enable bit 0, `0x0138` `AFE_ADDA_NEWIF_CFG0` = `0x03f87201`, `0x013c` `AFE_ADDA_NEWIF_CFG1` bits 10/11) -> `I03`/`I04` -> VUL memory interface (index 2; `AFE_DAC_CON0` bit 3 enables VUL, `AFE_VUL_BASE/CUR/END` ring; period IRQ in `mt6582_irq`). FM uses AWB (memif index 5) instead.
- Current `Y2Audio` card 0 only has `Y2 Headphone Playback` (DL1 -> dummy -> I2S -> CS43131), `Y2 Second I2S` playback backend, and `Y2 FM Capture` (MT6627 32 kHz I2S -> ASRC 48 kHz -> AWB). There is no MT6323 codec sub-driver, no VUL DAI, and no fourth machine DAI link, so built-in/TRRS mic capture is not available to Linux today.
- Bluetooth microphone: stock Android policy exposes `AUDIO_DEVICE_IN_ALL_SCO` / `AUDIO_DEVICE_IN_BLUETOOTH_SCO_HEADSET`; Y2Linux has BlueZ but no guest-facing bridge for Bluetooth SCO capture yet. `docs/GEMINI-VOICE.md` notes local Gemini recording uses a USB-C OTG microphone or a Bluetooth HFP/SCO capture PCM and ignores the dummy FM DAI. The planned vPod route is BlueZ HFP/SCO capture -> `acc.c` `mic` source (`alsa:NAME`) -> Classic capture path.

### 4. Mikey model contract (Chikuma + current vPod code)

Chikuma docs confirm:

- Mikey is a small chip on I2C0 that reads Apple headset remote buttons; plugging a headset in powers the chip and the chip identifies the accessory. Each button press raises an interrupt, and the firmware reads the center register and the volume-pair register.
- The bootloader leaves the headphone-jack detect pin as an output driven low, so the chip sees an empty jack forever. The firmware's pin table makes that pin an input; Chikuma mirrors that at boot and also watches the jack-detect pin for pull/replug to identify again.
- A headset is identified when the firmware resumes from sleep (because a headset is already present at power-up); Chikuma's boot stands in for that resume. Center single/double/triple clicks and volume work on a real 6.5G. The center gesture bindings come from the firmware resource archive. A volume step on Now Playing shows the same volume bar as the wheel.
- Chikuma does not document Voice Memos specifically. It documents the Mikey driver, iAP, FM accessory and media; Voice Memos gating must be traced in the guest.

Current vPod model (STATIC, `s5l8702.c` around the Mikey block):

- I2C0 address: 7-bit `0x39` (8-bit `0x72`); `mikey[8]` register file.
- Reset: `mikey[0] = 0x05` (mode off), `mikey[6] = 0x00` (accessory present), event bits cleared.
- Write reg 1 with bit 7 calls reset.
- Read reg 5 returns the event byte; after 100 ms the set event bits are cleared on read.
- `mikey_volume_event(up, press)` sets reg 5 bits: volume-down press `0x01`, down release `0x02`, up press `0x04`, up release `0x08`.
- Guest wake hack (`s5l8702_wheel_poll`): after 6 s, toggle the cached byte at the object pointed to by `0x089d3524` +5 (0 then 1 after 300 ms) so the guest's cached headphone detect changes and `HPhoneDetTask` signals event `0x40` once. No jack edge source, no identify, no center/reg4, no mic-bias/mode handling.

The repo's existing register map (`docs/CLASSIC-6G.md` §4) fills in the hardware details that the Chikuma docs summarize:

- `0x00`: mode control (`0x07` enables mic bias only; `0x2F` enables remote button reporting).
- `0x04`: Center (Play/Pause) button state.
- `0x05`: Volume+/Volume- and accessory identification (`0x30` is emitted on entering `0x2F`; `0x04`/`0x08` are Volume Up press/release; `0x01`/`0x02` are Volume Down press/release).
- `0x06`: button-release edge transition register paired with `0x05`.
- The host maps Y2 headset jack events, physical Volume+/- buttons and Bluetooth AVRCP media keys directly to registers `0x04`-`0x06` plus the external GPIO IRQ, without emulating the physical IC's ~5 s idle-sleep release delay.

Note: `docs/CLASSIC-6G.md` calls the bus address 7-bit `0x72`, while `s5l8702.c` uses 7-bit `0x39` / 8-bit `0x72`. The I2C wire address in the code (7-bit `0x39`) is the one the guest model currently answers; fix the doc wording or confirm against a stock I2C trace. The register meanings are from the repo's reverse-engineering note and must be confirmed against a stock I2C trace before finalizing the model.

What the wrapper must add to match the chip and Chikuma:

1. **Jack/hardware state**: read `/sys/class/switch/h2w/state` bit 1 (`SW_HEADPHONE_INSERT`) or an injectable file (`PODIUM_MIKEY_JACK=0|1` for tests), mirror the GPIO jack-detect line into the S5L8702 GPIO model (pin configured as input, not stuck low), and trigger a fresh identify on every plug and unplug.
2. **Chip state machine**: proper reg0 mode transitions including `0x05` reset/off, `0x07` mic bias and `0x2F` remote reporting; on entering `0x2F`, report accessory ID `0x30` through the identify path in reg `0x05`; model reg `0x04` centre state, reg `0x05` volume/id and reg `0x06` release-edge/accessory-present bits, interrupt de-assertion on guest read, and interrupt timing like Chikuma's QEMU model.
3. **Buttons/gestures**: reg 4 center press/release edges for single/double/triple clicks; reg 5 volume press/release edges; no artificial 5 s sleep/release delay. Gesture policy belongs to guest firmware/archive; host only reports edges.
4. **Sources**: Y2 physical `KEY_VOLUMEUP/DOWN` via keypad already map to Mikey volume bits; headset TRRS remote buttons (via ACCDET/Linux input events) and Bluetooth AVRCP play/pause/± (via BlueZ) should map to the same Mikey center/volume register edges rather than to the player-wheel buttons. Physical player wheel Center remains the wheel's own button path.
5. **Audio capture is separate from Mikey**: the internal/TRRS/BT microphone is not a button register. Guest recording audio must arrive through the guest's CS42L55 ADC / I2S RX path (or a documented HLE input path). Add an I2S RX/DMA capture model to `s5l8702.c`:
   - Guest programs CS42L55 ADC/input registers (need stock OSOS trace to get exact register values).
   - Guest enables I2S RX and DMAC capture; the model returns stereo 16-bit samples from `acc_capture_frame()` into guest RX FIFO/DMA buffers, paced at the configured rate.
   - `acc.c` already arbitrates `fm` over `mic` and supports file/ALSA sources; the built-in mic path depends on the Y2Linux kernel work in §3, while Bluetooth SCO or the current FM capture can be tested with `PODIUM_MIC_CAPTURE=alsa:...` / `PODIUM_FM_CAPTURE=alsa:...` even before the kernel MT6323 driver exists.
   - The existing `acc_detect_counts()` contact must remain for the radio remote; Classic capture must call `acc_capture_frame()` only when the guest capture path is active, avoiding the PP502x path's assumptions.

### 5. Radio, Voice Memos, iAP authentication and USB host vs charger

#### 5.1 Current Radio path

- `dock.c` identifies as Apple Radio Remote: lingo mask `0x8D` = General (0) + Simple Remote (2) + Display Remote (3) + RF Tuner (7); options `0x0E`, device ID 3. (An earlier doc paragraph in `docs/FM-RADIO.md` saying device ID 0 is stale; the code and its comment in `dock.c` use ID 3/options `0x0E`.)
- RF Tuner commands 0x01–0x21 (caps, power, band, frequency, mode, seek RSSI, seek, status, notification masks, RDS) are implemented; `dock_write_fm()` state-file writes and sysfs writes to `/sys/devices/platform/18070000.connectivity/fm/{power,frequency}` are present. Car profile changes to General + Advanced Remote (4), ID 0/no auth.
- UART wiring is now present in `s5l8702.c` (`uartc_set_sink(0, uart0_tx_sink)`, `uart0_pump` pushes dock bytes to UART RX and raises IRQ 24). The earlier `09-device-map.md` hole row saying `URXH` is never read is at least partly stale for this branch; still needs live panel proof.
- **Authentication gate**: Chikuma says RF Tuner lingo commands require authentication; stock Classic verifies the accessory signature. `dock.c` has dummy auth replies (`RetDevAuthenticationInfo` `{1,0}`, `RetDevAuthenticationSignature` 20 zero bytes). RepriseOS's `iap-auth-bypass` extension patches the two call sites of the signature verifier:
  - `IAP_HandleDeviceAuthenticationSignature 0x081892b8`
  - `IAP_VerifyDeviceSignatureRSA 0x0812dca8` call site `0x081893a8`
  - `IAP_VerifyDeviceSignatureAlternate 0x081592fc` call site `0x081893fc`
  - on success `IAP_SetAccessoryAuthState 0x08185e18(ctx, acc, 6)` promotes the accessory; accessory record base via `DAT_08188a48` -> `0x08a2dc3c`, stride `0x24`, auth state byte at `+4`.
  - The patched call sites return 0, so dummy signatures from `dock.c` pass. `firmware/guest/classic-2.0.5/extensions/iap-auth-bypass.rvx` exists in the guest extension folder, but whether the running RepriseOS volume has it installed/enabled must be checked.
- **What this means for RetailOS/RevisionOS/RevaliOS**: if those guests use the same 2.0.5 auth gate without the RepriseOS extension, the dummy signature is rejected and the RF Tuner lingo/Radio menu is refused. To make Radio appear on all of them, add an HLE/patch for the same verifier call sites (or equivalent auth-state bypass) in the host runner for stock 2.0.5, guarded by image fingerprint; do not assume the RepriseOS extension patches another image. This is a concrete high-value hook, and the iap-auth-bypass doc gives the exact contract.
- **Menu visibility**: Chikuma's settings page says the stock Home default row set includes Radio, with a separate gate hiding it. The gate is not traced by name. Current code relies on the accessory presence detect contact plus iAP lingo identification to pass the firmware gate. Verification must be on the panel for retail 2.0.5 and RepriseOS; host test `test-dock.sh` is not enough.

#### 5.2 Voice Memos gate

What is known:

- `VoiceMemos_AddRecording 0x08030fc8` uses `MediaBrowser_voice_memos` at `[browser+0xf50]` and returns `-0x31` when missing.
- Resource IDs `RES_MainMenus_Main_Screen_VoiceMemos 0x0dad07a4`, `RES_VoiceMemoIcon_Template 0x0dad01f6` exist; resource strings `MainMenus_Main_Screen_VoiceMemos` and `MainMenus_Main_Screen_Radio` are in the resource volume (`firmware/guest/classic-2.0.5/osos.bin` around file offsets 7,624,918 and 7,625,410).
- `MenuItem_SetVisible(item, visible)` at `0x08194ff0` writes `row[0x64]` and notifies `Property_ItemChanged`/model; RepriseOS already hooks site `0x9c27e8b1`. `SettingsModel_ResetMainMenu` / `ApplyMainMenuPreferences` / `ToggleMainMenuItem` maintain the stock main-menu toggles in a 33-entry table at BSS `0x08a815f0` (initialized at runtime, so it is zero in the flat body).
- `VoiceMemosSupported` at VA `0x08146c98` (flat offset `0x151c30`) sits in a packed key/value or descriptor blob with `VoiceMemoFormats`, `UpdateMethod`, `MaxFWBlocks`, `FWPartSize`, `HFSPLUS`, `FAT32`, `ForcedDiskMode`, etc. No direct PC-relative or literal code reference was found in the flat body. It is likely a SysCfg/SysInfo-like feature table or an indirectly addressed descriptor; the exact reader was not located.
- Chikuma docs do not describe Voice Memos or a mic-presence menu gate. The only related behavior is Mikey headset/remote support and the `Recordings/` folder convention in `docs/plan/05-sync-and-library.md`.

Unresolved: whether stock 2.0.5 shows Voice Memos based on a `SysCfg`/`VoiceMemosSupported` flag, a Mikey headset-remote/mic accessory event, a main-menu preference, or a combination. Current runner cannot satisfy any jack/remote-based path for Classic because it has no jack input model, no full Mikey identify, and no capture path. The planned trace is:

1. Boot retail 2.0.5 and RepriseOS separately with the real/simulated jack low and high.
2. Set hardware watch points or `VPOD_WORD_WATCH` on main-menu row visibility bytes and on `MenuItem_SetVisible` (`0x08194ff0`), `MenuList_QueryProperty` (`0x08194c2c`), `SettingsModel_GetProperty` (`0x081e11f4`), `SettingsModel_ResetMainMenu` (`0x081e1024`) and `VoiceMemos_AddRecording` (`0x08030fc8`); log item IDs 0x0dad07a4 / 0x0dad0792.
3. Trace `HPhoneDetTask 0x08389e8c` and `MikeyTask 0x08389f50` (per `04-retail-and-reprise-internals.md`) reads of Mikey regs and `SysCfg`/resource lookups for the `0x08146c98` blob.
4. Check the guest disk's `Preferences` and `SysInfo`/SysCfg files for `VoiceMemosSupported` and main-menu preference bits.
5. Capture the actual retail and RepriseOS main menu before/after jack insertion with the paired Classic camera rule.

Proposed menu solution once the gate is known:

- For retailOS/RepriseOS host patches (and later RevisionOS/RevaliOS only after their menu code is traced): add a menu visibility override keyed to row/item ID, or drive the real gate input. Use `MenuItem_SetVisible`/`MenuRow_visible` at the row record level (RepriseOS already uses this contract) rather than painting an icon. For RepriseOS "Voice Memos at all times", an RVX extension or host hook can force the row visible for item `0x0dad07a4` (or the native Voice Memos item id resolved from the resource row) independent of jack/USB; confirm the extension API and item id before coding.
- For retailOS "Voice Memos when 3.5 mm jack is connected and no computer host": model the Mikey/jack accessory state and the capture path, and keep the accessory present under charge-only/no-host. If the stock gate is purely `VoiceMemosSupported`/settings, force only when the requested jack/no-host condition holds. Do not show it while a data host owns USB.

#### 5.3 USB host vs charge-only: static code finding

Requested rule:

- Data host (PC/Mac) on Y2 USB: withdraw the simulated Radio Remote to free the port for guest USB passthrough.
- Charge-only cable/charger: keep the simulated Radio Remote presented; guest firmware (RepriseOS) can show Radio while charging.
- Guest running owns Y2 USB exclusively; Linux disk mode is used when no guest runs.

What the code currently does:

- `dock_presented()` returns 0 if `dock_link_published()` (external UART accessory) or `usb_bridge_vbus()`; else it returns true if FM state file is on or jack bit is set.
- `usb_bridge_vbus()` is **only** `return g_fd >= 0`, where `g_fd` is the raw-gadget descriptor opened by `bridge_start()`.
- `usb_bridge_poll()` starts the bridge when `/run/podium-usb-bridge` exists and `usb_bridge_cable()` is true. `usb_bridge_cable()` reads kernel power-supply online files (`y2-usb-presence` and others) and explicitly treats the supply as "a computer or a charger" (see comment above `usb_bridge_cable()` and `usb_bridge.h`). `PODIUM_USB_PRESENT` is a separate host-detect pin (A4), not this cable test.
- `podium-usbd` creates `/run/podium-usb-bridge` in `guest_session()` when `guest_running && want_guest_bridge && vbus && present not in (charge, audio)`. In the default `computer` presentation, a charger that raises `$VBUS` therefore follows the same guest-bridge path as a computer unless `usb_bridge_cable()` is false or the owner selected the `charge` presentation (`/data/podium/usb-present=charge`). For `charge`, `podium-usbd` runs `podium-usb charge on`, leaves the Linux gadget unbound, and never creates the bridge; that path keeps the remote presented and the guest sees power without a host.
- `dock.c`'s comment says "A charger does not raise the guest's USB session, so the remote still works while charging", but `usb_bridge_vbus()` itself cannot distinguish the two, and `bridge_start()` opens `g_fd` on power + request before any host enumeration. `usb_bridge.c` also raises guest cable/session lines on `bridge_start()` (`cable(1)`, `g_ctl->connect(1)`).

Conclusion: the requested rule is **structurally met for the explicit `charge` role** (no bridge, remote stays) and **for a running guest while the bridge is open for a data host** (remote withdraws), but it is **not proven for a physical charge-only cable/charger in the default `computer` role** and the current code has no host-vs-charger detector in `dock_presented()`. This needs a live test with the Y2 and a real charge-only source, then a fix: introduce one shared `usb_host_attached()` (from the Y2 USB PHY/UDC host detection if available, or kernel charger-type/USB-input state) and use it for both the bridge request and `dock_presented()`, while keeping `charge` role as an override. `usb_bridge_vbus()` should not be treated as "data host present" in new logic.

Other USB facts:

- `podium-usbd` has `/data/podium/usb-present` values `computer|charge|dock|serial|audio`; `dock` and `serial` use the guest's own USB/accessory UART; `charge` is power only; `audio` is Linux's UAC1 sound card and gives the guest no host.
- Idle presentation `/data/podium/usb-when-idle` supports `ipod / disk / mtp / none`; with no guest running, Linux disk mode exports the vPod volume with the iPod identity and a Mac has mounted it read/write.
- Guest USB remains partial: Classic TEST UNIT READY fails with CSW 1/sense `02/04/01`; the disk arbiter release `0x081DC004` is still open. The repo rule stands: the host must not answer SCSI for the guest. The smallest next experiment is the existing word-watch/trace at `0x081D8258` and `0x081DC004` with a real host attached; fix the guest-side yield/release or model the missing event, not Linux fallback while a guest is alive.
- `cable.c` implements a role-ordering law used only by host tests; no production caller was found. If the role/host logic is fixed, wire that law or update it rather than duplicating ordering.

#### 5.4 Bootloader disk mode and Iridium modes

Current state:

- Iridium selector and `podium-usbd` already provide Linux disk mode when no guest runs (`/data/podium/usb-when-idle=ipod` exports as an iPod; `disk` exports a plain disk; `mtp`/`none` keep Linux local). Agent must not confuse that with the guest's own USB stack.
- Apple bootloader standalone disk mode is **not** a vPod mode. Chikuma's doc gives its contract: small image in the firmware partition, starts on reboot reason, exposes the disk after the first firmware-class partition as one window, reports total minus base, refuses Apple's write paths in Chikuma (host writes not implemented), ends on cable pull or host reboot. Apple's vendor SCSI family `0xC6` includes firmware restore subcommands, `0x94` rewrites the partition table (dangerous).
- Proposal: add a "Disk mode" entry to Iridium's boot-mode selector that does not run a guest firmware; use the existing Linux `podium-usbd` export with the proper iPod identity, and if true bootloader disk-mode parity is required later, implement the standalone window/vendor command set in a dedicated controlled path (read-only by default; do not expose `0xC6 0x94` without explicit owner confirmation). Keep guest USB exclusive while a guest runs.

#### 5.5 iAP1/iAP2 car stereos over the Y2 USB port

Assessment (based on Chikuma + Y2 hardware and current vPod roles):

- **iAP2 over USB**: stock Classic firmware does not speak iAP2 (Chikuma measured that the original refuses `FF 5A`). Therefore a retail/RepriseOS guest cannot serve an iAP2-only car over Y2 USB. Chikuma has its own iAP2 vendor interface, but that is Chikuma firmware, not a retail guest feature, and it is not in vPod. An iAP2 car would need either a guest that implements iAP2 or an external bridge/adapter that speaks iAP2 to the car and presents something the Y2 guest supports.
- **iAP1 over USB HID**: stock Classic supports iAP1 over USB HID as well as UART (Chikuma docs). With Y2 USB passthrough, a host that speaks iAP1 over USB HID could in principle talk to the guest's HID interface, provided the guest USB stack enumerates correctly and the car's USB host supplies the correct interface/descriptors. This is plausible but unverified; the Y2 has no physical 30-pin connector, though USB-only iAP1 HID does not need one.
- **iAP1 over 30-pin UART**: impossible directly via the Y2 USB port; it needs an adapted cable/board that acts as a USB host to the Y2 and speaks the dock protocol, as `docs/CAR-STEREOS.md` describes for the `dock`/`serial` roles and PodEmu-style adapter. PodEmu is an external adapter, not a feature the Y2 USB port can synthesize without hardware.
- **Car profile in vPod**: `dock.c` car profile speaks iAP1 over guest UART0 with the virtual remote; `podium-iap`/`serial`/`dock` presentation roles tunnel an adapted cable to guest UART. An actual car head unit over Y2 USB needs the guest's own USB HID stack or an external adapter; do not promise iAP2.

### 6. Chikuma-informed performance and HLE opportunities

The largest wins Chikuma demonstrates are reductions in work and accurate hardware behavior, not magic speedups. Recorded baselines and reference targets (no new measurement was taken in this task):

| Area | vPod recorded baseline | Reference / target | Measurement note |
| --- | --- | --- | --- |
| UI frame pacing | Cover Flow 24.0–24.4 fps with 33 ms compositor cap; guest handlers take ~1.95–2.01 s per 2 s, so the guest is the limit | Chikuma Cover Flow raster 12–15 ms/frame (was 30–35 ms), ~30 draws/s (was 22); worst Songs scroll 18–26 ms (was 29–37) | "As good as or better" means at least current fps with lower guest handler time; use paired camera/profiling, not Chikuma numbers as vPod results |
| Idle CPU and heat | Idle guest uses ~1 core and runs warm | Chikuma idle Home 52% free CPU (was 22%); idle Settings 18 ms CPU/s (was 116) | Target host sleep/WFI so idle CPU is far below 1 core and the device stays cool; measure CPU and temperature before/after |
| Boot/first frame | First frame after ~837–843 M guest instructions | Chikuma host `uirun` boot to Home 0.36 s with 11,122 tracks (host figure, not real hardware) | Record Y2 cold-boot time and first-frame cost; do not quote Chikuma's host boot time as parity |

No vPod temperature or wall-clock boot-parity baseline was found for this pass; add those before claiming parity. For vPod:

1. **Classic audio decode coverage and host job acceleration**
   - Retain the guest DSP job contract and volume/EQ path; extend host `dsp_job()` with ALAC, WAV, AIFF, uncompressed and Opus, using sosumi's reference-mode limits for validation. Chikuma/sosumi give exact sm1 mode numbers (AAC 0, MP3 1, ALAC 3, Opus 7) and real-time bundle budgets.
   - If a guest codec path is too slow or missing (e.g., uncompressed audio never loads sm1 in Chikuma's observation), handle it at the host decoder boundary and keep the guest's UI/playback state machine intact.
   - The CS42L55 pause behavior (one flag while TX stays configured) is a target for host I2S pause handling; avoid restarting the ALSA sink on pause.

2. **Video, photos and games**
   - Chikuma docs confirm the ARM does not decode video: the guest sends `mp_*` commands to the resource-volume VideoCore programs (`mplayer.vll`, `h264dec.vll`, etc.), and photos use `slideshow.vll` with `ss_*`. The fastest vPod path is to HLE the VideoCore command mailbox to the host decoder/presenter (`podium-video`/FFmpeg) rather than emulate VideoCore or the ARM codecs.
   - `04-retail-and-reprise-internals.md` lists the exact `mp_*` addresses (`0x1FA394`, `0x1F8E84`, `0x1FA5B4`, `0x1F91BC`, `0x1FA470`, `0x1FA4C4`, `0x1F9404`, `0x1F9754`, `0x1F92F4`, `0x1F9354`, `0x163B98`, `0x1F90F4`) and `load_application`/`mp_selectplay`; use those for the Classic video gap.
   - Games are native ARM eApp code; signed/encrypted games already run. Chikuma's eApp/games API docs are the reference for Spore's failure; do not build a GLES emulator.

3. **Menu/UI pacing and input hooks**
   - Chikuma's measured input divisors (5/4/6/4), 6-unit deadband and x16/x32 acceleration should replace the single 8-unit hook assumption after verification; use the guest's own decoder where possible.
   - `MenuItem_SetVisible`/`MenuRow_visible` hooks and RepriseOS's visibility patch are the right menu hooks; coalesce repeated wheel/repaint events as Chikuma did (fast spin shifts once) and avoid re-running full redraws for a volume step.
   - The `SettingsModel_ResetMainMenu` table is 33 entries of 20 bytes at BSS `0x08a815f0`; `MainMenuSettingsRows` is initialized at runtime, not present in the flat body. Any HLE patch must be placed after that initialization or hook `MenuItem_SetVisible`, not patch zeroed BSS before boot.

4. **USB/disk ownership**
   - Fix the retail 2.0.5 disk arbiter release (`0x081DC004`) or the event-8 path instead of expanding Linux fallback; Chikuma's disk hand-over and queue behavior (`ATAWorkLoopTask`/`ATAWorkLoopIRQTask`, blocking on completion, 4K-aligned read-modify-write) form the contract the guest expects.
   - For Linux disk mode, reuse `podium-usbd`/`podium-msc` and the captured identity; add clock setting via the documented USB SCSI WRITE BUFFER 12-byte record if not already handled.
   - Add a TRUE host-vs-charger signal for `dock_presented()` and bridge start so the radio remote and USB passthrough do not fight.

5. **Time, power and thermal**
   - Implement PMU RTC BCD reads (`0x0a..0x10`/`0x59..0x5f`, per `docs/plan/04` and Chikuma's power doc) and the USB clock record; the current guest date is Nov 2053. Chikuma's power page gives the power-source ordering (only the computer source wakes USB), the CPU speed governor tables (1.2 V/1.1 V, four levels), the drive idle/power-down rule (1 s after last use), light sleep (2 min dark/not playing on battery) and charge-current steps. Use these to replace idle spin with host sleep and to validate battery/charger bit semantics.

6. **Voice Memos / Radio / iAP hooks (summary of exact addresses)**
   - Mikey/jack: see §4; guest tasks `MikeyTask 0x08389f50`, `HPhoneDetTask 0x08389e8c`; guest cached headphone object pointer at `0x089d3524` (+5 byte) used by the current hack.
   - Menu row visibility: `MenuItem_SetVisible 0x08194ff0` (row visible byte `+0x64`), `MenuList_QueryProperty 0x08194c2c`, `MainMenu_Activate 0x08226fb0`, `SettingsModel_GetProperty 0x081e11f4`, `SettingsModel_GetIndexedProperty 0x081e30ac`, `SettingsModel_ResetMainMenu 0x081e1024`, `SettingsModel_ApplyMainMenuPreferences 0x081e2a50`, `SettingsModel_ToggleMainMenuItem 0x081e3460`; `MenuItems_RegisterAll 0x081951cc`.
   - Resources: `RES_MainMenu_Radio_Item 0x0dad0792`, `RES_MainMenus_Main_Radio_Layout 0x0dad0799`, `RES_MainMenus_Main_Screen_VoiceMemos 0x0dad07a4`, `RES_VoiceMemoIcon_Template 0x0dad01f6`.
   - Voice Memos: `VoiceMemos_AddRecording 0x08030fc8`, `MediaBrowser_voice_memos` `+0xf50`; string `VoiceMemosSupported` VA `0x08146c98` (reader still OPEN).
   - iAP auth bypass call sites: `0x081893a8` (`IAP_VerifyDeviceSignatureRSA 0x0812dca8`) and `0x081893fc` (`IAP_VerifyDeviceSignatureAlternate 0x081592fc`) inside `IAP_HandleDeviceAuthenticationSignature 0x081892b8`; auth-state setter `IAP_SetAccessoryAuthState 0x08185e18`; record base `0x08a2dc3c`, stride `0x24`, state byte `+4`.
   - USB arbiter: request `0x0815DCEC`, grant `0x0815DC00`, pending `0x0815DC3C`, release `0x0815DC58`; owner singleton `0x08A7E920`; yield `0x081D8258`; release `0x081DC004`; event poster `0x0807C5B4(8)`.

### 7. Immediate implementation plan (ordered by payoff and risk)

| Order | Work item | Files / scope | Pass condition | Risk / limits |
| --- | --- | --- | --- | --- |
| 1 | Add a real data-host vs charger signal and gate `dock_presented()`/bridge start on it; keep explicit `charge` role | `firmware/runner/usb_bridge.c/.h`, `firmware/poc/podium-usbd`, `firmware/runner/dock.c`, `dev_dwc2`/PHY as needed | With a running guest: PC/Mac attaches -> Radio Remote withdrawn and guest enumerates; physical charge-only source attaches -> remote stays, guest shows charging/Radio; `charge` role still power-only | Needs live Y2 test and knowledge of Y2 USB PHY/UDC host detect; do not treat `g_fd>=0` as host detect |
| 2 | Wire Classic capture path (`s5l8702.c` I2S RX/DMA -> `acc_capture_frame()`), with CS42L55 ADC register model and source arbitration | `firmware/runner/s5l8702.c`, `acc.c/.h`, tests | Host file/ALSA mic source appears as guest capture PCM; guest can record a Voice Memo file; FM source plays through guest radio path; underrun repeats last frame like PP502x | Need stock OSOS trace of CS42L55 input/ADC register writes; built-in mic still needs Y2Linux kernel work |
| 3 | Complete Mikey model: jack GPIO, identify handshake (`0x2F`/`0x30`), reg4 center, reg5 volume, reg6 edges, interrupt timing, replay on replug; map headset/BT keys | `firmware/runner/s5l8702.c`, `dev_gpio`/`podium-emulator.c` input | Host tests cover reg reads/writes and edge clears; paired trace confirms HPhoneDetTask sees a real jack/accessory event on plug/replug; headset/BT keys show volume bar/gestures. Menu visibility remains gated by the Voice Memos trace in row 5 | Exact register bit split and identify timing must be verified from stock I2C trace or Chikuma's gated behavior; no invented sleep delays |
| 4 | Add host HLE auth bypass for stock 2.0.5 (and any derivative with same gate), and verify RepriseOS extension active; add Radio menu visibility hook as needed | `firmware/runner/hle.c` or patch set, guest extension install path, `dock.c` | Retail 2.0.5 with Radio Remote and verified auth bypass shows Radio row and tunes; RepriseOS with active extension shows Radio; no crash on accessory attach/detach. Voice Memos visibility is not a pass condition for this row until row 5 is traced | Must fingerprint guest image; do not break real iAP auth semantics or non-2.0.5 guests; test paired Classic; RevisionOS/RevaliOS not yet examined |
| 5 | Trace the Voice Memos gate (steps in §5.2), then implement RepriseOS always-on extension or host row hook and the retail jack/no-host gate | `firmware/runner`, `repriseOS-extensions`/RVX | First trace identifies the gate reader/writer. After implementation: RepriseOS shows Voice Memos at all times; retail shows it with 3.5 mm jack and no host and hides it with a data host; recording writes to `Recordings/` | Gate source is currently OPEN; do not hardcode row visibility before trace or treat current pass conditions as proven |
| 6 | Y2Linux kernel: MT6323 audio codec sub-node/driver, AFE VUL DAI + 4th machine link, ACCDET routing; BlueZ SCO capture -> `acc.c` | sibling `y2linux` tree (not vpod-linux) | `arecord` captures built-in mic and headset mic on Y2; BT HFP/SCO produces capture PCM selectable by `acc.c` | Kernel change belongs outside vpod-linux; needs DTS/stock ISR verification; do not flash without owner go-ahead |
| 7 | Fix Classic guest USB ownership (arbiter release `0x081DC004`/event 8) and add bootloader disk-mode entry | `firmware/runner/s5l8702.c`, `podium-usbd`, selector; not SCSI fallback | Mac/iTunes sync through guest USB; Iridium "Disk mode" works with no guest running; guest SCSI remains guest-owned | Requires real host + paired camera; never answer SCSI for a running guest; vendor `0xC6` write path is dangerous |
| 8 | HLE VideoCore mailbox for video/photos; extend host decoder formats/WFI sleep; add exact input divisors/clicker checks | `media.c`/`podium-video`, `dsp_job`, `s5l8702.c`, `frameout` | Classic movie/photo visible on panel with audio; ALAC/WAV/AIFF/Opus play; idle CPU low; paired Classic passes | Chikuma's performance numbers are a reference, not a vPod measurement; measure each change |

What is already verified vs not:

- Verified by source/static data: Y2 Android audio policy and HAL device/mux IDs, AFE/VUL register path from existing RE, DTS IRQs, Chikuma doc facts, guest symbol addresses, current runner gaps, USB role code structure, RepriseOS iAP bypass call sites.
- Not verified: live Radio/Voice Memos menu on any guest, actual iAP auth behavior on retail 2.0.5 with `dock.c`, physical charger vs host detection, built-in mic capture on Y2Linux, Mikey register behavior on a stock I2C trace, bootloader disk-mode behavior in vPod, car stereo iAP1/iAP2 over Y2 USB.

---

## What I propose

1. **Treat this document as the implementation map and evidence index** for the Y2 audio/Mikey/Radio/USB work. The owner/integrator should copy accepted facts into `docs/plan/09-device-map.md` and `hardware/ipod-map.tsv` (with literal code/doc evidence) when code lands; this contribution does not edit files outside `docs/plan/contrib/freebuff/`.
2. **Fix USB role distinction first** because it is small, user-visible, and blocks correct Radio vs USB behavior. Add one authoritative `usb_host_attached()` signal; use it for `dock_presented()` and bridge start; test data host, charger and explicit `charge` role with a running guest.
3. **Implement Classic capture + Mikey as a pair**: `s5l8702.c` I2S RX/DMA -> `acc_capture_frame()` and full Mikey/jack model. This unlocks Voice Memos recording and the native retails/Reprise accessory path. Keep `acc.c` source arbitration (`FM > mic`) and repeat-last-frame behavior.
4. **Use HLE for firmware gates and host-owned functions**: auth verifier bypass for stock 2.0.5 iAP RF Tuner (mirror the RepriseOS `iap-auth-bypass` call sites only after fingerprinting that image; RevaliOS and RevisionOS are unexamined and must be fingerprinted/traced before reusing any address), menu visibility hook once the gate is traced, VideoCore mailbox for video/photos, host decoder for missing audio formats, and guest-side disk arbiter fix instead of Linux SCSI fallback. Preserve the rule that guest USB is exclusive while running and no host answers SCSI for the guest.
5. **Drive Voice Memos/Radio visibility from the real gate**, not a painted icon: trace with `MenuItem_SetVisible`/row bytes and `HPhoneDetTask`/`MikeyTask`; use a small host test fixture for the row bytes and verify on the panel with paired Classic camera frames.
6. **Add Chikuma's measured hardware behavior to the regression matrix** where it affects vPod: wheel 96 units/deadband/dividers/acceleration, Mikey identify on resume/replug, I2C dual completion, PMU RTC/power sources, CS42L55 pause, disk 4K alignment, USB clock record and standalone disk-mode window. Do not copy reference code without checking the licence table in `docs/plan/06-reference-implementations.md`.

---

## What would falsify it

- If a live trace on retail 2.0.5 shows Voice Memos appears with the jack low or disappears while a charger is attached, the assumed gate/condition is wrong; update §5.2 and the HLE hook.
- If `dock.c` with dummy auth is accepted by stock 2.0.5 without `iap-auth-bypass` (or if the RF Tuner lingo is not auth-gated on this image), the auth-bypass requirement in §5.1 is wrong; verify by reading the guest auth state byte and the accessory ACK sequence before removing the hook.
- If `y2-usb-presence/online` is already 0 for a charge-only source (i.e., it is a data-host signal, not a power signal), then the charge-only bug in §5.3 is smaller than stated; test with a real wall charger and inspect `y2-usb-presence`, `y2-usb-input`, UDC state and `runner.log`.
- If `usb_bridge_vbus()` is changed and a real data host no longer withdraws the remote quickly enough, the host detection is too late; the requirement is to free the port before guest USB enumeration stalls.
- If a stock I2C trace shows the Mikey register layout/identify sequence differs from the doc-derived model (e.g., different reg 4/5/6 bits or no `0x30` ID), correct §4 before coding; do not ship invented timing.
- If Y2Linux cannot expose the MT6323 built-in mic with the existing mainline drivers without a stock-derived ACCDET/PMIC IRQ binding, the "no user-space blobs" claim in `MICROPHONE-RE.md` needs a kernel-driver caveat; verify the actual DTS interrupt routing.
- If Chikuma's main firmware source is published elsewhere (not the 404 URL checked), the doc-only findings can be upgraded to source-verified findings; until then, treat internal path names in the docs as provenance notes, not code that vPod can examine.
- If any Chikuma performance number is read as a vPod speedup: reject it. Those are Chikuma measurements on another implementation/hardware; vPod must measure its own CPU, frame time and temperature.
