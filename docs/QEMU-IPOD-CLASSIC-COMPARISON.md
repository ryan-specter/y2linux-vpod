# qemu-ipod-classic vs vPod: feature comparison

Date: 2026-12-31. Author: Freebuff (Buffy), for Ryan.

This compares two different things:

- **qemu-ipod-classic** here is the **RepriseOS Emulator** tree
  (`https://github.com/RepriseOS/emulator`), the active continuation of
  `davidmonterocrespo24/qemu-ipod-classic` (credits in its README: David
  Montero Crespo, Micaela Angeli, Joel Heaps, Martijn de Vos). It was built and
  run today in `/Users/ryan/Downloads/qemu-ipod-classic`.
- **vPod** is the Innioasis Y2 runtime in `vpod-port` / `vpod-linux` (Iridium +
  vPod). It runs the same iPod Classic software natively on the Y2's MT6582.

Reading key:

- **Verified today** = I ran the built emulator and saw the screen or measured
  the captured audio on 2026-12-31.
- **Docs/source** = stated in that project's source comments or docs, not
  re-tested today.
- **Y2 evidence** = reported on a real Innioasis Y2 in
  `vpod-port/tools/site/progress.tsv`, `docs/evidence/2026-12-26-owner-reports/`
  or the Capy Captain VPOD-1 plan (2026-12-30).

## Feature table

| Feature | qemu-ipod-classic (RepriseOS Emulator, macOS arm64 build 2026-12-31) | vPod (Iridium runner on Y2) | Basis |
| --- | --- | --- | --- |
| Host / machine | Full-system QEMU 8.2 fork. Machines: `iPod-Classic` (S5L8702) and `iPod-Video` (PP5022C). Runs on macOS, Ubuntu and Windows build instructions. | Native ARMv7 runner on the Innioasis Y2 (MT6582); also host and phone builds of vPod (Mac, iOS, Android, Linux, Windows, WASM). | Emulator README + build today; vPod README, `PRODUCT.md`. |
| CPU engine | QEMU TCG JIT (`arm-softmmu`). Optional iPod-speed pacing (`--cpu ipod`, 209 MIPS + ARM926 cache model). | Native ARMv7 plus template JIT on Y2; interpreter fallback where JIT is blocked. | Emulator docs; project platform rules. |
| Guest software | RepriseOS 0.5.5 and Apple 2.0.5 on `iPod-Classic`; on `iPod-Video`: Rockbox to menu, Apple firmware to menus, no sound. | RepriseOS 0.5.5, Rockbox 6G 4.0, PodBox, RockPod, iPod classic 2.0.5, plus Iridium Full desktop. | Emulator README; `progress.tsv`; vPod README. |
| Boot path | Direct boot (`-kernel` body + payload loader) or boot-flash boot (`--flash` with Rockbox/Apple bootloader and start-up screens). No boot ROM or NAND model; Apple keys are unknown. Boot to first screen took ~15 s. | Runner loads the decrypted body on the Y2; Y2 bootloader/OS flash flow; real boot flash and SysCfg identity are captured from the device. | Emulator `docs/ipod/firmware.md`, `classic-hardware.md`; verified boot today; vPod journal 2026-12-07/11. |
| Device identity (SysInfo) | Built-in default block: Hw ID `0x00130300`, FireWire ID 0. `--sysinfo` can replace it. Library hash must be zero or signed for the given FireWire ID (`SHA1_ZERO=1`). | Real captured SysCfg identity from the device (model MB565 etc.), kept in project guest set. | Emulator `options.md`; vPod `firmware/guest/classic-2.0.5/identity/`. |
| Display | Models the display pipe (layer compositing with alpha), LCD controller, 320x240. Verified: Language, main menu, Music, Songs, Now Playing with cover art. | Guest frames fill the Y2 480x360 panel (scaled, or 240p 1:1 toggle). Known issue: flicker/tearing after the shadow-frame fix was removed. | Verified today; `classic-hardware.md`; `progress.tsv` rows "The iPod's picture fills the screen", "The screen redraws without flicker". |
| Click wheel / buttons | Keyboard: `q`/`e` wheel, Enter Select, `w` Menu, `a`/`d` prev/next, `s` Play/Pause. Mouse wheel also works. `ipodvm key`/`select`/`menu` drive it over QMP. | Real Y2 click wheel, touch wheel, keyboard, trackpad mode. Hold switch works in part. | Emulator README; verified via `ipodvm`; `progress.tsv`; Capy plan 2026-12-30. |
| Library browsing | Verified: 24-track synthetic library (3 albums, 3 covers) from `synthlib.py`; `Music → Songs` lists tracks; `goto Music/Songs` worked. `ipodvm screen` reads text via GDB breakpoints. | Wheel scroll in menus and Cover Flow work on Y2; on-screen keyboard works. Covers can disappear after YouTube Music reloads the library (known problem). | Verified today; `progress.tsv`; owner reports 2026-12-26. |
| iTunesDB / artwork | iTunesDB + ArtworkDB written by iopenpod/libgpod tools; `hash58` zeroed for `SHA1_ZERO=1`. Verified 24 tracks + 3 covers. | Real iTunesDB synced by Finder and iTunes on Y2; playlists and play counts still need a check; covers issue noted. | Verified today; `tools/ipod-library/README.md`; `progress.tsv`. |
| Music playback | Verified: Now Playing screen, elapsed time 0:02 → 0:17, progress bar, track 1 of 24. Next-track key moved to track 2 of 24 and started it. Captured `audio.wav`: last 10 s = 60.4 % non-silent, peak 11444. | Verified on Y2: MP3s and iTunes purchases play; headphone output works; EQ changes sound. Known problems: speaker silent, static after some games. | Verified today; `progress.tsv`; owner reports. |
| Audio decode | Host-side `ffmpeg` decodes MP3/video; guest runs track selection, transport, render pump, DMA and I2S. Emulator does not test the iPod's own decoders. | Host-side HLE for the audio path on the runner (same approach); known timing/stutter issues open. | Emulator README + `options.md`; vPod docs; Capy plan 2026-12-30. |
| Pause / resume / seek | Next track verified today. Pause/resume and seek were not measured carefully today (playback kept advancing across tracks after the keys). | Play/pause, next/prev handled by the guest on Y2; no separate Y2 row; audio stutter after FM changes is an open Grok task. | Verified today (next only); Capy plan 2026-12-30; `progress.tsv`. |
| Video | MPEG-4 and H.264 decoder model with host `ffmpeg` frames; JPEG photos; TV out via scaler/mixer/encoder. Not tested today. | RepriseOS films stutter and jumping leaves green/blank (known problem). Rockbox films play smoothly on Y2. Linux decoder is default; VPU decode experimental. | Emulator `classic-hardware.md`; `progress.tsv`; `docs/FEATURES-AND-PROGRESS.md`. |
| Photos / slideshow | JPEG decode in the model (contact photos, album art); TV out for slideshows per docs. Not tested today. | Photo opens full screen (works in part). Slideshow stays black (known problem, to map). | Emulator docs; `progress.tsv`. |
| USB disk mode / sync | DWC2 OTG model plus `ipodvm usb plug/read/write/eject`. Models a computer on the other end. Not tested today. | Real USB passthrough to a Mac (Finder, iTunes) works on Y2; eject/reconnect works; write 7.65 MB/s; Alternative mode partial; Windows not checked. | Emulator `ipodvm/README.md`; `progress.tsv`; owner reports. |
| Dock accessories | iAP docks modelled: remote, display dock (browse/play), speaker dock, FM transmitter, TV cable, USB car (iAP1/iAP2). Not tested today. | No Y2 progress rows for dock accessories. Platform contract describes a simulated CarPlay / Android Auto dock head-unit broker. | Emulator `dock-accessories.md`; project platform rules. |
| FM radio | Apple Radio Remote model with fake stations, RDS, tagging. Not tested today. | Native OSOS Radio row/pane/screen (On mode, `y2-radio` 0.4.0) and Iridium Classic Radio player (Alt mode) built and live-checked with simulated jack changes. Physical jack unplug and quiet listening test still open. | Emulator `radio-and-microphones.md`; `progress.tsv`. |
| Microphones / Voice Memos | Dock mic and headset mic/remote modelled; Voice Memos recording per docs. Not tested today. | Voice Memos broken on Y2: kernel exposes only Y2 FM Capture, no mic capture PCM (known problem). | Emulator docs; `progress.tsv`. |
| Wi-Fi / Bluetooth / YouTube Music | Not applicable to the emulator: the iPod has no Wi-Fi/BT hardware in the model, and no host network apps. | Y2 Wi-Fi and SSH work; YouTube Music works (songs, playlists, Liked Music in part); Bluetooth has a known startup problem. | Emulator source; `progress.tsv`; owner reports. |
| RepriseOS extensions / homebrew games | 10 core RepriseOS `.rvx` extensions were seeded on the test disk. Not opened or verified today. | Extensions and Get More catalog work in part; click-wheel games (Peggle, Bejeweled, Vortex, Asphalt 4, Spore Origins) run on Y2; game sound turns to static (known problem). | Disk build today; `progress.tsv`; owner reports. |
| Power, battery, hold, standby | PCF50635 PMU model: battery raw value, `adapter`/`usb`/`battery` power, Hold switch, standby, alarms (recent commits). Boot today on `adapter` power. Not deep-tested. | Battery and charging pass through from Y2; Hold works in part; battery level/charging mark known problem; clock right, lost when battery empties. | Emulator `options.md`, `classic-hardware.md`; verified boot; `progress.tsv`. |
| Speed and timing | Runs at host speed by default; `--cpu ipod` paces the CPU and disk with the cache model (docs: within 5 % on CPU benchmarks). Audio/video host decode costs no guest time. | owner reports: slower than a real iPod classic with a hard disk; audio stutter and timing work open. | Emulator `ipodvm/README.md`; `progress.tsv`; Capy plan 2026-12-30. |
| Driving and debugging | `ipodvm` CLI + MCP server: launch, goto, screen text, key/select/menu, shots, USB/dock/radio/mic/TV/car commands, pause, speed, hold, battery, GDB stub, function and heap profiler. Verified used today for launch/navigation/shot/audio capture. | Host tests, Docker `uitest`, Colima rig, Y2 over SSH, panel captures; progress page built from `progress.tsv` with proof checks. | Verified today; `tools/ipodvm/README.md`; `progress.tsv`, `docs/FEATURES-AND-PROGRESS.md`. |
| Evidence location | `docs/ipod/*`, `evidence/` in the Downloads build folder, `/tmp/ipodvm/<name>/`. | `vpod-port/docs/evidence/`, `tools/site/progress.tsv`, `journal/`, `comms/`. | This run; repo docs. |
| Published binaries | None found on GitHub: `RepriseOS/emulator` and `davidmonterocrespo24/qemu-ipod-classic` both report zero releases. Built from source today. | Releases exist: `rom_y2.zip` per flavour, vPod desktop/phone builds, APK/DMG. | GitHub API checked 2026-12-31; Capy plan 2026-12-30. |

## Quick summary

- **qemu-ipod-classic (RepriseOS Emulator)** is the better **development and
  regression bench** for RepriseOS and Apple 2.0.5. It boots in seconds, its
  screen can be read as text, it can inject keys and capture audio, and it
  models hardware that the Y2 does not have (docks, FM remote, dock mic, TV out,
  car USB).
- **vPod** is the product that **runs on the real Y2** and is tested against
  real computers (Finder, iTunes), real Wi-Fi and YouTube Music, real games and
  real battery. It is slower and has the remaining Y2-specific issues listed in
  `progress.tsv` (flicker/tearing, speaker silent, static after games, Voice
  Memos, ALAC, slideshow).
- The two projects agree on the important hardware facts. Both use host-side
  audio decode with the guest's own transport and audio path. Both show the
  same RepriseOS UI and library model.

Sources checked for this table: emulator source, README, `docs/ipod/*` and the
run today; vPod `tools/site/progress.tsv`, `docs/FEATURES-AND-PROGRESS.md`,
`docs/evidence/2026-12-26-owner-reports/README.md`, `docs/plan/06-reference-implementations.md`,
and `~/.capy/drive/captain-vee-vpod-captain/plans/vpod-takeover.md`.
