# Owner missions — 2026-12-16

This is the mission list set from the owner's 2026-12-16 prompt, read against
the project record in chronological order: earlier owner messages, prior agent
conversations, `journal/2026-12-16.md`, the newest-first handoff log in
`AGENTS.md`, `comms/`, `docs/plan/README.md`, `docs/plan/WORKBOARD.md`,
`docs/plan/14-storage-model.md` and the current code.

The intent is a preservation-and-modernisation release: run unmodified iPod
Classic firmwares on the Innioasis Y2 through a firmware-neutral HAL, make the
interface feel like an iPod Classic (or better), and add modern capabilities
through Iridium and guest extensions without sacrificing realtime behaviour on
a small battery-powered device.

## 2026-12-21 update

Read `17-progress-review-2026-12-21.md` for the full evidence table and ranked
owners. The state of the 12-16 missions on 2026-12-21:

| ID | Mission | State on 2026-12-21 |
|---|---|---|
| **M1** | Upscaling toggle | Implemented in repo; toggle/chord tests pass. Not deployed or tested on Y2 in this pass. The 12-21 addendum requires every Iridium 240p screen to use the same presenter/scaler path, so M1 and M6 now share one gate. |
| **M2** | Sharp 240p look and A/B performance | Open. CPU/NEON Catmull scaler live 02:08Z measured 14.5 ms latency / 12.2 ms CPU over 360 frames; Y2 A/B upscaling on/off (contrast/sharpness, temperature) still unmeasured. |
| **M3** | Dev/Debug and default-off debug profile | Partial. upscale toggle and Dev/Debug tab in repo; SSH login page `90db9df`; fresh-image SSH still needs rebuild/verification; Y2 SSH currently off (port 22 refused). |
| **M4** | Realtime guest/runner and power | Open. Idle burn/heat and scheduler proof still missing. |
| **M5** | Larger guest memory pool | Open investigation; target 1M tracks unchanged. |
| **M6** | Iridium GUI craft pass | In progress: `963e888` adds 240p OSOS boot screen, widgets, YouTube/radio/conduit pieces; most conduit menus are still 480x360. Task 4 unifies all screens into a 320x240 buffer through the guest presenter, including the upscale toggle, and needs Y2 frame-time measurement. YouTube Music sign-in crash placement still open. |
| **M7** | Guest extensions and maintainer docs | Open. USB Debug extension menu still missing on Y2; radio-control and YTM ingest need on-device proof. |
| **M8** | Rockbox parity matrix | Open. `ba8a8f3` rockbox-view fixes the 4 KiB MBR unit mismatch on the rig; front-end boot on that view and the post-replug `USBCMD.RUN` fault remain; player untested. |
| **M9** | Self-direction and chronology protocol | Active. This dated update comes from the 12-21 review of Claude, Freebuff, Antigravity and Grok histories. |

New missions from the 12-20/21 owner briefs:

| ID | Mission | Gate |
|---|---|---|
| **M10** | One first-install package per firmware, Classic-only Iridium full build, no desktop/Firefox options in per-firmware spins, RepriseOS 0.5.5 tracked body/extensions, SSH username/password auth shown in Iridium menus. | Four CI-rehearsed zips from committed HEAD with SHA-256s; fresh-image SSH and spin-menu check; `tools/classic-inputs` ok. |
| **M11** | Novice on-device reset and onboarding at any time, with and without microSD, never losing live runner/podium-usbd builds or breaking Iridium. | Owner-reset readback diagnosis; reset/onboard on camera; current runner `6986dd36`/usbd `9cd91f48` preserved or re-seeded. |
| **M12** | USB Debug extension disk-use control for testing and guest-exclusive USB while running (except charge-only). | Menu visible in RepriseOS guest; disk-use switch verified; passthrough/eject/replug on Mac host. |
| **M13** | Working dogfood loop from the device: arm32 VM, SSH, USB Debug, camera/mic verification, no regressions to live syncing or wheel. | Morning gap list from 12-21 rerun after deploy; camera/mic recordings; fresh handoff evidence. |

## Chronology sanity check

- Proven on the player (from the truth snapshot): Retail/Reprise Classic boots
  to the main menu; menus, Cover Flow and compass-zone input work; shelf
  library view and signed games run; Linux disk mode presents an iPod volume;
  DSP audio reaches ALSA. Details and evidence live in `docs/plan/README.md`.
- Still not done or not proven: sustained audible playback with a microphone
  recording, Now Playing re-proof, video/photos/slideshow, a completed
  iTunes/Finder/Music library sync, Bluetooth/Wi-Fi inside RepriseOS ("radio
  control isn't available"), YouTube Music sign-in crash and placement, Rockbox
  USB storage through the bridge, Rockbox feature coverage on the player,
  idle-guest CPU/temperature, and a paired real-Classic camera observation
  (the desk Classic was last seen in DFU and the Mac camera returned black).
- The library-size ceiling on unmodified firmware is DRAM, not storage
  (`14-storage-model.md` §5). A larger guest memory pool is therefore a real
  additive enhancement worth investigating.
- The default flash profile already installs `/data/podium/flags/manual/ssh_no`
  (SSH is opt-in with `--ssh-on`). That default must stay and be verified on
  every fresh image; this owner device has development flags enabled, which is
  not the default.
- This pass (working tree only, nothing deployed): installed the UX/GUI/copy
  skills; made self-direction, chronology review, interface craft and
  performance rules binding in `AGENTS.md`, `SKILL.md`, the protocol, the six
  rule mirrors and the prompt preambles; implemented the upscaling toggle
  chord, the persisted setting and a Dev/Debug tab in the Y2 Control Center.
  None of this is yet observed on the player.
- A stale `/data/podium/LOCK` from an earlier `buffy audio-trace` run was found
  on the Y2 (older than six hours, no matching process); it was released in
  this pass without touching the running guest.

## Design reference survey

Reference projects may be named here only (Rule 1). Cloned trees are in
`/Users/ryan/Documents/GitHub/`.

- **Classy** (`classyplayer/classy`) is the closest click-wheel reference for
  the Y2. Its `tools/y2_wheel/README.md` documents the capacitive wheel: the
  kernel's `/proc/tpd_testAdcCh` exposes 15 pads (30 positions, 12°) while the
  Classy wheel firmware exposes the controller's 200-step angle (1.8°); it
  keeps touch threshold registers (3000/5000/7000), a no-touch value (`0xff`)
  and a measured even grid (50/100/150/200 for Menu, Next, Play/Pause,
  Previous). This is the concrete basis for finger-placement and non-press
  capacitive-touch fidelity: a thumb resting on the wheel must produce wheel
  input with the right origin, and a click is a separate decision from touch.
  Its iPod-classic UI (light/dark themes, sliding menus, Cover Flow, letter
  jump, Now Playing with lyrics, voice search) is a UX benchmark for our guest
  extensions.
- **Rondo** (`jarvissax/rondo`) is a wheel-first music firmware whose screens
  are drawn at 60 fps with wheel navigation, including YouTube and YouTube
  Music alongside local music. Its design notes (`docs/design/motion.md`,
  `docs/using.md`) are useful for motion, focus and list behaviour; it targets
  the Y1, so only interaction patterns transfer.
- **Y2Reborn** (SchulzCode's Reborn, in the Y2Linux family; local clone
  `Y2Reborn-main`) is a Rust/FFmpeg/OpenGL ES/SQLite player on the Y2 GPU. Its
  fast-scroll acceleration, letter jumping, skins and GPU rendering are the
  performance reference for large libraries and 60 fps rendering on this exact
  hardware.
- **RepriseOS extensions** (`repriseos/extensions`) are RVX packages
  (appearance, DSP/audio, codecs, clicker modes, cover grid, library sorting,
  etc.) that extend the iPod Classic firmware. Any extension we add for Y2
  (radio control, YouTube Music, memory) must ship with maintainer-facing
  documentation: how the classic firmware runs on Y2, the HAL calls/contracts
  it uses, how it controls Wi-Fi/Bluetooth settings and how network services
  are provided.
- **Rockbox** is a first-class guest, not a side path. Its plugin and game
  ecosystem, audio/video stack, rendering and memory expectations must be
  tested on the player with the same evidence rigour as the Apple firmwares.

## Missions

| ID | Mission | State after this pass | Gate / evidence |
|---|---|---|---|
| **M1** | **Upscaling toggle.** Prev + Next + Play/Pause toggles live between upscaled 480x360 and native 320x240 (centred 1:1 with black borders); setting persists in `/data/iridium/upscale`; CPU and GPU presenters both honour it; Quick Menu opens on Menu+Select. | Implemented in the working tree. Host chord test passes; Control Center Dev/Debug tab renders headlessly. Not deployed, not tested on the player. | On-player test with the chord, camera frame of both modes, `/run/podium/panel-state` shows `upscale=0/1`, paired real-Classic frame. |
| **M2** | **Sharp 240p look and A/B performance.** Replace or complement bilinear smoothing with a presentation that resembles the Classic's sharp, non-antialiased 240p dot grid on the 360p panel (nearest/integer-style scaling or dot-grid shader); measure CPU, latency, present rate and temperature with upscaling on and off on the Y2. | Open. Current upscaled default is bilinear 1.5x; off mode is native 1:1. | Paired panel+camera captures at both settings, `present: avg_latency_us/avg_cpu_us` and temperature samples, Classic comparison. |
| **M3** | **Advanced Settings > Dev/Debug and default-off debug profile.** Dev/Debug tab exposes performance enhancements (starting with upscaling) live via `iridium-ctld`; add SSH/debug-access and other verified switches; confirm a fresh flash has SSH/debug off until enabled. | Dev/Debug tab and `upscale on|off` verb implemented in repo. SSH toggle not yet added; `ssh_no` default already exists in the flash package. | Headless render, on-device click-through, fresh-image `podium-flags status` shows `ssh_no`, camera proof. |
| **M4** | **Realtime guest/runner and power.** Treat the guest/runner as an RTOS-like realtime workload: verify scheduling priority and affinity, cut idle burn (~one core, warm player), remove avoidable timers/wakeups, and make debug tools opt-in. | Open. | `ps`/`chrt`/scheduler trace, idle CPU and temperature before/after, no audio underruns, regression rows. |
| **M5** | **Larger guest memory pool.** Investigate the guest's exclusive DRAM pool and firmware library/artwork limits (cap is DRAM per `14-storage-model.md`); expand the pool additively so unmodified firmware can address far more songs and artwork (target up to 1,000,000 tracks from the ~25,000 range) without boot or performance regressions and without breaking HAL neutrality for other firmwares. | Open (investigation). | Memory-map/REA evidence for the firmware limit, boot + synthetic large-library test on player, measured library/artwork behaviour, other firmware boot regression. |
| **M6** | **Iridium GUI craft pass.** Apply the installed UX/GUI/copy skills to the selector, Control Center, Quick Menu, YouTube Music and desktop apps; apply the design survey; make wheel gestures (finger placement, non-press capacitive touch, click feel) match the real Classic; fix the YouTube Music sign-in crash and its menu placement. | Open; Dev/Debug tab is the first skill-guided screen. | Rendered frames per screen, camera comparison with Classic, interaction checks on the player. |
| **M7** | **Guest extensions and RepriseOS maintainer documentation.** Make Wi-Fi, Bluetooth and YouTube Music work inside the guest through well-documented RepriseOS extensions; document architecture, HAL contracts, radio-control flow and network services for RepriseOS maintainers. | Open. | Extensions visible and working in the guest, crash-free repeated open/close, maintainer doc reviewed against implementation, camera/panel evidence. |
| **M8** | **Rockbox parity matrix.** Test Rockbox audio, video, plugins, games, demos, rendering, acceleration and use of the extra memory on the player; debug and capture with logs, panel frames and Mac camera/microphone recordings; fix feature gaps and record regression rows. | Open. | Per-feature evidence under `docs/evidence/`, mic recording for audio, camera/panel for video/plugins/games, memory measurements. |
| **M9** | **Self-direction and chronology protocol.** All agents use applicable skills unprompted, install missing skills/tools, review prior conversations/chronology, sanity-check feature readiness and set missions; the rules live in `AGENTS.md`, `SKILL.md`, `08-agent-protocol.md`, the six mirrors and prompt preambles. | Updated in the working tree; checks pending in this pass. | Dangling-reference scan, mirror/preamble consistency, `sh -n tools/council tools/antigravity-prompt`, journal entry. |
| **M12** | **USB passthrough on Y1/Y2.** Support USB passthrough for Iridium front-end targets and Y2Linux + Reborn app targets on Y1 and Y2. Must have versions for Iridium SDK and RepriseOS SDK. | Open. Required for Y1/Y2 devices to act as iPod Classic (USB mass storage + iTunes sync). | On-player test on Y1 and Y2: device enumerates as Apple iPod, host mounts volume, iTunesDB sync works, eject and play. |
| **M13** | **Track ingestion helper for non-Y1/Y2 platforms.** On desktop, smartphone and tablet platforms, provide a helper utility for ingesting tracks into the vPod's iPod/iTunes DB. | Open. Complements M10: other platforms do not use USB passthrough but still need track ingestion. | Helper ingests tracks into iPod/iTunes DB, verified on desktop/smartphone/tablet. |
| **M14** | **Firmware staging across all host apps.** Stage reprise.bin, osos.bin, extensions, rockbox.bin, rockpod.bin (and podbox.bin where built) into Android APK, macOS .app, iOS, tvOS, iPadOS and visionOS bundles, with first-run extraction and missing-file reporting. | In progress (Android done). macOS/iOS/tvOS/iPadOS/visionOS pending. | `firmware/stage-manifest.json`, `docs/PLATFORMS.md` firmware staging section, per-platform build. |
| **M15** | **visionOS spatial vPod with hand occlusion.** Spatial vPod you can hold with hand occlusion on visionOS. | Open (roadmap). | visionOS platform target, spatial rendering, hand occlusion, firmware staging. |
| **M16** | **iPhone Duo app and touch wheel (2026-12-30).** Run vPod in the iPhone Duo simulator. Give the touch screen the features of the macOS exclusive trackpad wheel, with Taptic Engine feedback, and make it feel delightful on every iPhone form factor and Duo pose. | In progress on `platform/ios` (uncommitted). | Guest boots and answers touch in the Duo simulator; screenshots of each pose and of a small and a large iPhone; haptics felt on a real iPhone. |

## 2027-01-01 owner update

New owner directions since the 2026-12-21 table; they extend the missions
above and do not change their history.

| ID | Mission | State / gate |
|---|---|---|
| **N1** | **Folder Sync default in every RepriseOS guest.** Restore Folder Sync as a standard RepriseOS extension so MP3s in the selected vPod folder can be synced. | Restored in the guest set (`firmware/guest/classic-2.0.5/extensions/folder-sync.rvx`, manifest/version, extension catalog test); every guest/package and platform whitelist must include it. |
| **N2** | **Selected folder/drive is the drive.** Keep vPod metadata in `<location>/.vpod-store` inside the selected location; keep legacy `.vpod-store/drive` installs usable. Advise users not to select their Music library folder; additions use Imports or Wi-Fi sync. | Shared store contract, vdisk, library and host adapters; emulator iTunes Wi-Fi sync is a plan (`22-itunes-wifi-sync.md`), not shipped. |
| **N3** | **Native iTunes libraries and artwork on every ingest path.** Adopt the drive's own iTunesDB, ArtworkDB and SysInfo, merge later imports into the native database, and generate/preserve covers for folder sync, Import and native merge. | Landed on master in `4ebf789c` with `test-native-library.sh`; device verification still open. |
| **N4** | **Real iPod Classic in disk mode as the drive.** vPod changes (games, songs, videos, podcasts) land directly on the iPod's disk. | Never write to a real iPod during tests; use synthetic drives. |
| **N5** | **Y2 single-firmware apps and Y2Reborn parity.** vPod as a Y2Reborn/Y2Linux app equal to the flagship Iridium/Y2 experience; RepriseOS and Rockbox single-firmware packaged apps; shared microSD/folder drive and drive setup in onboarding; raw USB gadget over regular Y2Linux/Reborn alongside MTP where possible. Only Y1/Y2 get flashable firmware-specific Iridium builds and single-firmware packaged Reborn apps. | `24-y2reborn-vpod-integration.md`; `platform/y2reborn-sdk` lane; on-hardware verification gate remains. |
| **N6** | **Guest experience workstreams on all firmwares and hosts.** Microphone passthrough/Voice Memos, video playback, game playback, Get More menus and music playback must work well on old/slow and new/fast hosts. | Active lanes; do not claim a fix verified without device/host evidence, and never regress working sync, scroll-wheel, GUI or audio. |
| **N7** | **Standing parity rule (owner, 2026-12-31 21:14Z).** Every non-platform-specific feature reaches all platform targets where it fits — iOS and Android parity always included — skipping only where it makes no sense (no mouse functionality on the scroll-wheel Y1/Y2 targets). | `docs/PLATFORMS.md`, `.agents/rules/platform-parity.md`; do not boot iOS simulators on this Mac. |

## Order of attack

1. Verify M1 on the player with the chord and camera/panel evidence; fix any
   interaction between the chords and existing input.
2. Start M2 measurement on the same run (upscaling on vs off) so M1 doubles as
   the performance A/B baseline.
3. Land M3's remaining toggles and audit the default profile/M4 realtime
   behaviour together, because both determine idle power and responsiveness.
4. Prototype M5 in the runner/HAL with REA evidence for the firmware limit
   before touching the flash profile.
5. Run M6/M7 experience work alongside M8 Rockbox coverage using the
   evidence rig; send proof mail for every milestone that is visible/heard.

## Not verified in this pass

- Nothing was deployed to or executed on the Y2 for the new code; only host
  tests and a headless UI render ran.
- The real iPod Classic was not available for a paired observation.
- No camera or microphone capture was taken.
