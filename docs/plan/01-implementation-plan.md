# The implementation plan

Sequenced by **what unblocks the product**, not by what is easy to code. Every
phase ends with a gate: a measured result on the player that must be true before
the next phase is worth starting.

The plan assumes the truth snapshot in `README.md` is optimistic. Phase 0 exists
to replace claims with measurements before anything is built on them.

---

## 0. Principles

1. **Truth before velocity.** A row moves only when a dated observation moves it.
2. **One owner per contract.** One place decides wheel mapping, one place decides
   volume, one place decides USB identity. Fix there, not at call sites.
3. **The guest is the product.** If the guest's own code can do it, model what it
   needs; do not reimplement its UI or its decoder.
4. **Dogfood or say "not verified".** No device-facing claim without a camera
   frame, a microphone recording, a host transfer or a wire capture.
5. **Every fix is a regression test.** Add the row to
   `10-regression-matrix.md` and to the host suite where possible.
6. **Firmware neutrality.** Branch on hardware or protocol state, never on a
   firmware name, except at the edge that selects the image.
7. **No new surface while the core is open.** Bluetooth, Wi-Fi and YouTube do not
   justify leaving music playback or sync broken.

---

## 1. The critical path

```
P0 truth + lab
   |
   +--> A audio & core UX ----+
   |                          |
   +--> S USB & sync ---------+--> F full Classic feature set
   |                          |        |
   +--> B firmware breadth ---+        +--> E connectivity & extensions
                                     |
                                     +--> P performance/power (continuous)
                                              |
                                              +--> R release
```

A and S can run in parallel: audio is the guest's DSP; sync is the disk and USB.
F depends on A (a device that cannot play music cannot be feature-tested). B
depends on a stable retail baseline; a Rockbox bug is not diagnosable while the
shared HAL is moving. E depends on the guest hook surface and the host services,
which are independent of sync.

---

## Phase 0 — Truth, access and the lab

**Outcome:** every claim in the plan has a date and an evidence path; the Mac can
drive and observe the player without a human hand; the known "poison" bugs no
longer hide other results.

**Why first:** the repo contains claims that later sessions withdrew (the USB
arbiter address, the wheel units per row, the library state). Building on them
wastes weeks. The camera, mic and SSH harness turns every later phase from
argument into measurement.

### Work items

| ID | Item | Area | Gate |
|---|---|---|---|
| T0.1 | Restore player access (USB and/or Wi-Fi SSH), record the mode, flags and lock | lab | `tools/council doctor` names every machine |
| T0.2 | Build `tools/verify <feature>`: one command that runs the ladder for a named feature and writes evidence | lab | runs a smoke row on the player with no manual steps |
| T0.3 | Camera calibration: fixed frame, screen rectangle, glare baseline, still + video capture | lab | a committed calibration frame; a diff of two known screens is stable |
| T0.4 | Mac audio capture: `audio-mic-check` macOS branch (ffmpeg/avfoundation), low-volume rule | lab | a recording of a known track at a known level |
| T0.5 | Re-verify the top 15 truth-ledger rows in one clean sweep | truth | each row dated, with evidence, or downgraded |
| T0.6 | Write the per-firmware regression manifests | test | `10-regression-matrix.md` rows are runnable |
| T0.7 | Fix the boot/exit stability bugs that poison tests: held-Menu input wedge, guest crash before menu, conduit self-repair | stability | 10 normal reboots and 10 Menu exits with no wedge or crash |
| T0.8 | Fix the white backplane flash and the half-composed frame | display | 30 s of transitions with no white frame in camera + panel capture |
| T0.9 | Re-establish the evidence index and the "not verified" ledger | docs | no orphan claims |
| T0.10 | Reference depth: a file→subsystem→function index for each oracle project, starting with the six named in `06-reference-implementations.md` | reference | each oracle has a map and a reuse decision; no code copied |
| T0.11 | Side-by-side baseline with the real iPod Classic: boot, menu, wheel feel, volume, clicker, sync | lab | one recording of both devices doing the same path |

### Gate

- A clean sweep of the 15 rows in `README.md` with dates and paths.
- `tools/verify` exists and runs at least: boot, menu, Clock, wheel, volume.
- 20 guest start/exit cycles with no wedge, no panic, no manual kill.
- The camera and microphone are proven by a recorded capture, not a permission.

---

## Phase 1 — Audio and core UX parity

**Outcome:** the player is a music player. Real music, all supported formats,
correct volume, correct clicker, smooth wheel, smooth menus.

**Why now:** sound is the product. It also unlocks the volume, clicker, EQ and
power measurements that everything else depends on.

### Work items

| ID | Item | Area | Gate |
|---|---|---|---|
| A1.1 | Close the Classic playback path: library -> Now Playing -> audible PCM, 10 min | audio | microphone records the track; no underrun; `presents` keeps moving |
| A1.2 | MP3, AAC-LC hardening (ID3, VBR, odd rates, mono, corrupt frames) | audio | 20-file corpus plays or is refused cleanly |
| A1.3 | ALAC, WAV, AIFF, Audible: decode or documented refusal | audio | each format plays or says why not |
| A1.4 | Gapless and crossfade parity | audio | album boundary has no click/silence gap |
| A1.5 | Volume: 1 px per step, no jumps, all routes; limit and Sound Check | audio | slow sweep from the guest screen; camera shows 1 px steps |
| A1.6 | Clicker: fixed level, route modes, guest setting, never scaled by music | audio | measured level at 3 volumes; Off/Speaker/Headphones/Both each mute the right route |
| A1.7 | EQ, compressor, crossfeed path correctness | audio | a known EQ curve measured at the jack |
| A1.8 | Wheel: settle per-screen divisors (list, volume, Cover Flow, games), then packetise | input | one detent = one row, one cover, one small volume step, on the device |
| A1.9 | Wheel: eight zones + diagonals + hold-accelerate, single mapping owner | input | 8 camera frames per firmware; slow and fast sweeps |
| A1.10 | Menu/list frame pacing: no white frame, consistent transition timing | display | measured fps and frame-time histogram on home, Settings, list |
| A1.11 | Sleep/wake with playback: pause, resume, correct position | power | 20 suspend/resume cycles |
| A1.12 | Bluetooth and speaker route switching without a pop or a stuck route | audio | route changes measured by mic |

### Gate

- 10 minutes of audible music on speaker, jack and Bluetooth, no underrun, one
  microphone pass per route.
- One detent moves exactly one row; a slow sweep moves the volume one pixel at a
  time; the eight zones are correct on camera.
- Menu transitions: at least 24 fps sustained over a real animation, p95 frame ≤ 42 ms, no white frame. 30 fps is the target when the runner's cap allows it.
- Every format in the owner's library either plays or is named as unsupported.

---

## Phase 2 — USB ownership and iTunes sync

**Outcome:** a Mac and a Windows PC sync the vPod as an iPod, while the guest
keeps running, and play counts come back.

**Why now:** sync is the second half of "a real iPod". It is also the hardest
contract, because it needs the disk, the guest and the host to agree.

### Work items

| ID | Item | Area | Gate |
|---|---|---|---|
| S2.1 | Settle the database hash: compare the guest's stored bytes, libgpod hash58 and the writer | sync | one documented algorithm with a known-good DB and a known-bad control |
| S2.2 | Settle DB version policy: v13 in place, v48 only if the guest reads it | sync | guest boots and lists after a host-written DB |
| S2.3 | Guest media arbiter: find the holder, the release call and the event | USB | guest answers TEST UNIT READY without host impersonation |
| S2.4 | Guest USB stack repeatable: enumerate, mount, write, read, eject (Classic + Rockbox) | USB | same run on two hosts |
| S2.5 | Guest-session broker: pause, snapshot, host write, verify, resume | disk | no two-writer corruption in 20 sync cycles |
| S2.6 | `iTunesPrefs` and mount gate; Checkpoint/SysInfo coherence | sync | macOS keeps the volume mounted |
| S2.7 | One real Finder/Music sync of one track, then of a playlist | sync | guest plays the synced track |
| S2.8 | Full library sync (148+ tracks, art, playlists), eject, reboot, re-read | sync | library intact after reboot; hashes match |
| S2.9 | Play-count/rating writeback on eject | sync | host reads the new count |
| S2.10 | Windows Apple Devices/iTunes path | sync | one real Windows sync; 32 GB formatter limit documented |
| S2.11 | Photos, video, podcast, audiobook sync | sync | each appears in the guest |
| S2.12 | Format/restore: Disk Utility volume erase, Windows initialise, refuse whole-disk | disk | guest cold-boots after each; firmware bytes identical |

### Gate

- L0–L5 of the sync ladder in `05-sync-and-library.md` in one session, with a
  before/after database hash and a camera frame of the guest playing the new
  track.
- A second full sync after eject leaves no duplicate or lost track.

---

## Phase 3 — The full Classic feature set

**Outcome:** everything an iPod Classic does, works. Not just music.

### Work items

| ID | Item | Area | Gate |
|---|---|---|---|
| F3.1 | Video: `mplayer.vll` handover, surface model, H.264 decode, audio, OSD, seek | video | three movies play with sound, seek and pause |
| F3.2 | Photos: Photo Database, JPEG decode, thumbnails, slideshow `ss_*` | photos | 100 photos, next/prev, no black frame |
| F3.3 | Games: keep encrypted/signed path; Spore crash root cause; save persistence | games | Spore plays; saves survive a reboot |
| F3.4 | Homebrew eApp host: run a signed homebrew app | games | a homebrew eApp runs from Extras |
| F3.5 | Radio: guest menu, tuner, RDS, seek; remote and car-stereo iAP | accessory | real head unit/remote, or documented limit |
| F3.6 | Extras: clock, alarms, stopwatch, notes, calendar, contacts | UI | each opens and persists |
| F3.7 | Settings: backlight, brightness, EQ, volume limit, language, reset | UI | each changes behaviour and survives reboot |
| F3.8 | Library: playlists, smart playlists, shuffle, Genius, podcasts, audiobooks | library | each screen works on the owner's DB |
| F3.9 | Cover Flow: real art, no side-cover grid, correct detent | UI | 50 albums, no artifact |
| F3.10 | Charging UI and battery gauge across the curve | power | bolt icon on cable; percentage tracks a real discharge |
| F3.11 | Screen lock/hold parity | input | hold blocks keys and wheel, shows the lock icon |

### Gate

- A 30-minute "iPod tour" script: every top-level menu, every built-in app, a
  game, a video, a photo, radio, sleep and charge — all on camera, no crash.

---

## Phase 4 — Firmware breadth

**Outcome:** the same Y2 runs the firmwares owners actually choose, each with a
passing regression row.

### Work items

| ID | Item | Area | Gate |
|---|---|---|---|
| B4.1 | Rockbox 6G: fix USB setup packet, wheel 4-count contract, codec, PMU | Rockbox | boots, plays, mounts on a host, survives reboot |
| B4.2 | Rockbox Video 5G/5.5G: same suite on the PP5022 model | Rockbox | same |
| B4.3 | PodBox: obtain/`ipod6g` build, run suite, document fork features | fork | same |
| B4.4 | RockPod: same; decide MFi digital audio support | fork | same or a named limit |
| B4.5 | RepriseOS: extension surface, update path, recovery | Reprise | boot, update, extension toggle, no crash |
| B4.6 | Boot/selector UX: choose firmware, remember last, exit cleanly | front end | 10 switches with no wedge |
| B4.7 | Shared library across firmwares: one volume, no duplication | disk | each firmware sees the same tracks |
| B4.8 | Save/settings isolation per firmware | disk | Rockbox settings do not touch retail prefs |

### Gate

- Each firmware's full regression row passes twice in a row, from a cold boot,
  with a camera recording.

---

## Phase 5 — Connectivity and extensions

**Outcome:** Wi-Fi, Bluetooth and YouTube Music work inside the guest UI, look
like the OS, and fail gracefully.

### Work items

| ID | Item | Area | Gate |
|---|---|---|---|
| E5.1 | Host radio service: Wi-Fi scan/join/forget/status, credentials, state | host | join a real AP from the guest screen |
| E5.2 | Host Bluetooth service: scan/pair/connect/forget, A2DP route | host | pair a real headset; audio routes |
| E5.3 | RVX Settings rows: Wi-Fi, Bluetooth, network status | guest | rows appear, open, and persist |
| E5.4 | Password entry via the wheel keyboard, no crash | guest | join a WPA2 AP with a 20-char password |
| E5.5 | Network-state awareness: "not connected" screens with a Go to Wi-Fi action | guest | airplane mode shows the right screen |
| E5.6 | YouTube Music in **Apps**, not Music; not-signed-in screen | guest | screenshot of Apps row |
| E5.7 | Host YTM daemon: device-code OAuth, library fetch, download, ingest | host | a real account signs in; one track lands in the library |
| E5.8 | Crash fixes: "radio control isn't available", YTM sign-in crash | guest | 20 open/close cycles, no crash |
| E5.9 | Bluetooth audio quality and latency; reconnect after sleep | audio | 10 reconnects; measured latency |
| E5.10 | Same features on Rockbox (where its UI allows) | breadth | named scope or documented no |

### Gate

- A camera-confirmed session for each: Wi-Fi join, Bluetooth pair + play, YTM
  sign-in + play, each with the network up and down.

---

## Phase 6 — Performance, power and thermal

**Outcome:** the player feels like an iPod and survives a day.

Continuous, but with hard gates.

| ID | Item | Gate |
|---|---|---|
| P6.1 | Idle guest sleeps; host suspends | < 5 % CPU at idle; case below 40 °C |
| P6.2 | List/Cover Flow/menu frame time | ≥ 24 fps sustained now; 30 fps target; p95 frame ≤ 42 ms |
| P6.3 | Boot time | to menu within 1.5x a real iPod |
| P6.4 | Battery life | 8 h audio, 4 h video, 30 days sleep (targets) |
| P6.5 | Thermal throttling never visible in normal use | no frame drop at 25 °C ambient |
| P6.6 | Memory | no leak over 24 h; guest + host within budget |

---

## Phase 7 — Release engineering

| ID | Item | Gate |
|---|---|---|
| R7.1 | One-command flash package with all firmwares | flashed on a spare Y2 |
| R7.2 | Signed update channel and rollback | update and roll back on device |
| R7.3 | Recovery without a computer | restore from SD |
| R7.4 | Evidence bundle per release | every claim has a path |
| R7.5 | Licence audit | every borrowed file credited; no GPL-3 code in a GPL-2 product |

---

## 2. Workstream ownership

No task is reserved for a named agent; any agent may pick up any row. But every
row has a **contract owner file** so fixes land once:

| Contract | Owner file |
|---|---|
| Wheel mapping and packetisation | `firmware/poc/iridium-wheel-pad.h`, front-end wheel config |
| Volume and routing | `firmware/runner/dev_i2s.c`, `s5l8702.c` output path |
| Clicker | `firmware/runner/dev_i2s.c` |
| Display compose | `s5l8702.c` `disp_compose` |
| USB device model | `dev_dwc2.c` / `dev_arc.c` |
| USB host presentation | `usb_bridge*.c`, `podium-usbd` |
| Disk and identity | `podium-drive`, `podium-usb`, `vdisk.c` |
| Database | `podium-library`, `sign-db.py`, `itunesdb-add-track.py` |
| Extensions | `repriseOS-extensions/`, `firmware/rvx/` |
| Lab | `tools/verify`, `tools/panel-shot`, `tools/audio-mic-check` |

---

## 3. What we will not build

- A decrypted-game loader. The OS signature check is the contract; bypassing it
  is not a feature.
- A second LUN, AFC/usbmuxd, or an iOS lockdown service. A Classic has none.
- SCSI answers on the guest's behalf while its own stack runs.
- Firmware-name branches in the HAL.
- A new UI for features the guest already draws.
- Claims without evidence, or a "done" row without a date.

---

## 4. Risk register

| # | Risk | Impact | Mitigation |
|---|---|---|---|
| 1 | The Classic DSP decode is not contract-complete for all codecs | no music for some libraries | measure per codec; keep the guest's own pipeline |
| 2 | The media arbiter cannot be released without patching retail | no guest-path sync | broker fallback: stop guest, host write, resume |
| 3 | Database hashing is wrong | host writes rejected | settle with the unit's own DB before writing |
| 4 | Idle power stays high | hot player, short battery | host sleep on guest idle; measure |
| 5 | Rockbox forks lag upstream | breadth claims false | test the actual builds; name limits |
| 6 | BT/Wi-Fi host ABI drifts between extensions | crashes | one documented hypercall ABI, versioned |
| 7 | RepriseOS updates break hooks | boot/crash | pin a known-good guest; regression row |
| 8 | Evidence debt | regressions hide | `tools/verify` in CI; dated ledger |
| 9 | Licence contamination | release blocked | reuse table in `06-...`; audit before release |
| 10 | Owner's time | slow loop | smallest experiment first; one gate at a time |
| 11 | Two writers on the disk | data loss | one owner; broker; signed-DB guard |
| 12 | Camera/mic unavailable | unverified claims | say "not verified"; never substitute a log |

---

## 5. First two weeks (concrete)

1. Restore access; run the truth sweep (T0.1, T0.5).
2. Build `tools/verify` and calibrate the camera (T0.2–T0.4).
3. Fix the held-Menu wedge and the white frame (T0.7–T0.8).
4. Close audible playback (A1.1) and capture it with the mic.
5. Run the wheel/volume sweep from the guest screen (A1.5, A1.8, A1.9).
6. Start the hash experiment and the arbiter trace in parallel (S2.1, S2.3).

That sequence produces the first honest "it plays music like an iPod" demo and
the first real sync experiment, and it removes the two bugs that make every
other test ambiguous.
