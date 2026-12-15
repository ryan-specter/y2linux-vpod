# The implementation plan

Status: 2026-12-14, revision 6. This is the plan of record. It consolidates every
earlier plan in this folder and in the wider tree into one sequence with one set
of gates. `README.md` holds the truth snapshot; this page holds the work.

Revision 6 adds four things: the measured wedge, hold and battery findings from
the 16:39Z freeze; the **real-Classic USB-debug oracle**, which turns the desk
unit into a differential reference; the **Classic-only storage model** in
`14-storage-model.md` (one ATA bridge over simulated volumes, no NAND path); and
the live `WORKBOARD.md` that every tool works from.

Companion pages, normative for their area:

| Page | Decides |
|---|---|
| `00-mental-model.md` | how the system works end to end |
| `09-device-map.md` | every window, line, channel and contract the HAL owes |
| `11-hal-contract.md` | what each layer may know; the invariants |
| `12-coverage.md` | the six ledgers and what "accounted for" means |
| `13-delivery.md` | what ships, how it installs, what each claim rests on |
| `14-storage-model.md` | one ATA bridge, the volume and partition layout, no NAND |
| `02`, `03`, `04`, `05`, `06`, `07`, `08`, `10` | firmware, Rockbox, retail, sync, prior art, lab, agent rules, regression rows |
| `../RE-MAP.md` | the reverse-engineering index behind every address |

## 0. Acceptance

The product is a **downloadable replacement for an iPod Classic** that runs on an
Innioasis Y2 and is better where we choose to be. It is accepted when an owner
who knows an iPod cannot tell the difference in normal use, except where we say
we improved it.

Operationally, all of these are true on the player, dated, with evidence:

1. Retail 2.0.5 boots to its own menu and plays the owner's library audibly.
2. The wheel moves the volume **1 px per step**, slowly and quickly, with no jump
   and no bounce; touch scrolls without clicking; taps work in the games.
3. The clock shows the right local time after cold boot, resume and network loss.
4. The battery gauge, the bolt and the charger screen agree with the pack.
5. A Mac and a PC each complete a real library sync; the guest plays a new track.
6. Video, photos, games, radio and the dock remote work from the guest's own UI.
7. USB passthrough is a switch, on by default, and the guest is usable after eject.
8. A firmware nobody has tested boots to its own UI with no patch and no name check.
9. The coverage gate passes for the reference firmware set.
10. The reference boot passes: no hooks, no patches, no PV page.

"Better where we choose to be" is a short, named list: host time including NTP,
Bluetooth and Wi-Fi inside the guest's own settings, media ingest into the shared
library, and the Quick Menu. Each is a HAL feature (`11-hal-contract.md` §7).

## 1. Principles

1. **Truth before velocity.** A row moves only on a dated observation.
2. **One owner per contract.** One place decides wheel mapping, one volume, one
   USB identity, one time source. Fix there, not at call sites.
3. **The guest is the product.** If the guest's own code can do it, model what it
   needs. Do not reimplement its UI or its decoder.
4. **Firmware neutrality.** Branch on hardware or protocol state, never on a
   firmware name, except where the front end selects an image.
5. **Account for every access.** An unlisted window, an undecoded fault or an
   unattributed hot page is a hole, and a hole fails the run.
6. **Lowest seam first.** T0 model, then T1 service, then T2 patch, T3 hook, T4
   stub. Each higher tier names why the one below is insufficient and what the
   reference boot proves.
7. **Dogfood or say "not verified".** No device-facing claim without a frame, a
   recording or a host transfer.
8. **Every fix is a regression row.** Add it to `10-regression-matrix.md`.
9. **No new surface while the core is open.** Bluetooth and YouTube do not
   justify leaving music or sync broken.

## 2. Tracks and the critical path

```
P0 truth + lab + coverage harness
   |
   +--> I input & time (wheel, click, RTC) ---+
   |                                          |
   +--> A audio & core UX --------------------+--> F full Classic feature set
   |                                          |        |
   +--> S USB ownership, toggle & sync -------+        +--> E connectivity
   |                                                   |
   +--> B firmware breadth, unseen-firmware drill -----+--> P performance/power
                                                              |
                                                              +--> H coverage gate
                                                                    |
                                                                    +--> R release
```

I, A and S run in parallel: input and time are models, audio is the guest's DSP,
sync is disk and USB. F depends on A, because a device that cannot play music
cannot be feature-tested. B depends on a stable retail baseline. H is continuous
from day one and is the gate for R.

## 2.1 The real-Classic oracle

A real Classic sits on the same desk. The RepriseOS **USB Debug** extension
(0.1.7) exposes vendor control requests `0xD0`-`0xD6` while the guest runs:
INFO, READ (DRAM, IRAM and the display pipe's registers), SET_ADDRESS, WRITE32,
INPUT (wheel button, touch position 0-95, lift), PROFILE and SAMPLES. It is
off by default in its own Settings menu.

That changes what "faithful" can mean. We do not have to infer the reference
behaviour from a video: we can send the **same** input sequence to the real
Classic and to the vPod, read each framebuffer, and diff the frames, the timing
and the wheel counts. The oracle also gives PC samples for the real device, so
"the guest spends its time here" becomes a comparison, not a guess.

**Frame budget, stated honestly.** A 320x240 RGB565 frame is 153,600 bytes, and
one READ returns at most 4096 bytes: about 38 requests for one frame. The oracle
samples frames (a few per second), it does not stream them at 24 fps. Per-frame
diffing is a camera or a recorded panel capture, not this request. Use the oracle
for counts, order, single steady frames and PC samples; use the camera for
motion.

Rules for the oracle:

1. **Read-only by default.** No `WRITE32` without a named scratch address and an
owner's approval; the desk unit is the reference, not a test bed.
2. **One writer.** The extension and any other host tool never drive the unit at
the same time.
3. **Input is the same path a finger uses.** `0xD4` feeds the guest's own wheel
handler, so a match is evidence and a mismatch names the model.
4. **Frames are raw.** Compare the display pipe's output, not a camera photo, when
the question is pixels; use the camera when the question is what a human sees.
5. **The oracle does not run on the vPod's behalf.** It answers "what does the
original do", never "what should the guest show".

This is T0.20. It is the highest-value lab item in revision 6, because it
shortens every later comparison: wheel, volume, clicker, menu pacing, boot.

## 3. Phase 0 — Truth, lab and the coverage harness

**Outcome:** every claim has a date and a path; the Mac can drive and observe the
player with no human hand; the coverage ledgers exist and run.

| ID | Item | Area | Gate |
|---|---|---|---|
| T0.1 | Restore access (USB and/or Wi-Fi SSH); record mode, flags, lock | lab | `tools/council doctor` names every machine |
| T0.2 | `tools/verify <feature>`: one command runs a feature's ladder and writes evidence | lab | a smoke row runs on the player with no manual step |
| T0.3 | Camera calibration: fixed frame, screen rectangle, glare baseline | lab | a committed calibration; two known screens diff stably |
| T0.4 | Microphone capture (`audio-mic-check` macOS branch) | lab | a recording of a known track at a known level |
| T0.5 | Re-verify the 15 truth rows in one clean sweep | truth | each row dated with evidence, or downgraded |
| T0.6 | Per-firmware regression manifests | test | `10-regression-matrix.md` rows are runnable |
| T0.7 | Fix the bugs that poison tests: crash before menu, conduit self-repair | stability | 10 reboots, no crash |
| T0.8 | White backplane flash and half-composed frame | display | 30 s of transitions, no white frame |
| T0.9 | Evidence index and the "not verified" ledger | docs | no orphan claims |
| T0.10 | Reference depth: file -> subsystem -> function index per oracle project | reference | each oracle has a map and a reuse decision |
| T0.11 | Side-by-side baseline with a real Classic: boot, menu, wheel, volume, clicker, sync | lab | one recording of both devices on the same path |
| T0.12 | Guest exit and power-off return to a live selector | stability/input | 10 cycles; selector frame; a physical notch moves it |
| T0.13 | **Time**: seed the guest clock; fix Iridium network time | time | Clock and AOD show host local time after boot, resume and NTP loss |
| T0.14 | **Coverage harness**: the six ledgers of `12-coverage.md` write a `run.json` with a verdict | coverage | a boot run produces all six files and a pass/fail |
| T0.15 | Hole table live: `09-device-map.md` §14 has an owner per row | coverage | no unowned hole |
| T0.16 | **Wedge guard on `gt`**: restart when `gt` is frozen for 3 samples, CPU high, no frame for 10 s | stability | an injected freeze recovers within 15 s; 10 clean cycles |
| T0.17 | **PV restore wedge**: find why `PV_CL_RESTORE` masks IRQs and never returns | stability | 100 exits with no wedge, or a modelled cause |
| T0.18 | **Hold parity**: lock, block keys and wheel, unlock; sleep wake is not a hold | input | padlock frame, 10 toggles, no stuck key |
| T0.19 | **Stale-frame honesty**: no frame is presented twice as new | display | a frozen guest keeps the last frame; `presents` does not advance |
| T0.22 | **Boot baseline**: cold and warm boot to the first frame, both counts | performance | a number in seconds for retail and Rockbox; P6.3 uses it |
| T0.23 | **Boot wedge rate**: how often a cold start stops at the PV stub | stability | 10 cold starts; count wedges, recoveries and the boot that follows |
| T0.20 | **Real-Classic oracle**: host driver for the USB-debug extension (`0xD0`-`0xD6`) | lab | INFO, touch input and a framebuffer read from the desk unit |
| T0.21 | **Please Charge**: remove the 3600 mV clamp so a 0-2 % pack shows the guest's own screen | power | camera frame at 1 % on cable, guest's screen, bolt state correct |

**Gate:** a clean sweep of the 15 truth rows; `tools/verify` runs boot, menu,
Clock, wheel and volume; 20 start/exit cycles with no wedge; camera and mic proven
by a recording; one coverage report with a verdict.

**Time is in Phase 0 on purpose.** It is the most visible daily defect, it is a
pure hardware model (no guest patch), and its fix proves the adaptive-window
approach that the rest of the HAL uses.

## 4. Phase 1 — Audio and input parity

**Outcome:** the player is a music player, and the wheel is faithful.

| ID | Item | Area | Gate |
|---|---|---|---|
| A1.1 | Close Classic playback: library -> Now Playing -> audible PCM, 10 min | audio | mic records the track; no underrun; `presents` moves |
| A1.2 | MP3, AAC-LC hardening (ID3, VBR, odd rates, mono, corrupt frames) | audio | 20-file corpus plays or is refused cleanly |
| A1.3 | ALAC, WAV, AIFF, Audible: decode or documented refusal | audio | each format plays or says why not |
| A1.4 | Gapless and crossfade parity | audio | album boundary has no click or gap |
| A1.5 | **Volume: 1 px per step**, no jump, all routes, limit, Sound Check | audio/input | slow sweep on camera shows 1 px steps |
| A1.6 | Clicker: fixed level, four routes, never scaled by music | audio | level at 3 volumes; each route mutes the right output |
| A1.7 | EQ, compressor, crossfeed correctness | audio | a known curve measured at the jack |
| A1.8 | **Fine-angle wheel**: 600 positions, 3-step quanta, 8/4 ms polling, hold/slop/lift rules | input | one detent = one row, one cover, one small volume step on the device |
| A1.9 | Wheel zones: 8 zones + diagonals + hold-accelerate, one mapping owner | input | 8 camera frames per firmware; slow and fast sweeps |
| A1.10 | **Wheel fidelity**: same counts as a real Classic for the same motion | input | recorded sweep comparison, unit by unit |
| A1.11 | **Touch without click**: touch flag, panel wake, scroll indicator | input | a finger scrolls and wakes; no click event |
| A1.12 | **Game taps**: four sectors and four taps in the fliwheel ABI | input/games | taps register in Asphalt 4 and Tetris |
| A1.13 | Stability: no bounce at lift, no creep at rest, no seam double-step | input | three regression rows pass 20 times each |
| A1.14 | Menu/list frame pacing | display | measured fps and p95 frame time on home, Settings, list |
| A1.15 | Sleep/wake with playback: pause, resume, position | power | 20 suspend/resume cycles |
| A1.16 | Route switching (speaker, jack, Bluetooth) without a pop | audio | measured by mic |

**Gate:** 10 minutes of audible music on speaker, jack and Bluetooth; one detent
moves one row; the volume moves 1 px per step; the eight zones and the fine-angle
counts match the reference sweep; taps work in two games.

The wheel rows are the reason this phase exists. The current behaviour "jumps up
and down" because the guest doubles a coarse count: the fix is resolution and
quantisation at the model, not a divisor at the call site.

## 5. Phase 2 — USB ownership, the toggle and sync

**Outcome:** a Mac and a PC sync the vPod as an iPod while the guest keeps
running, and the owner can turn the guest's USB off.

| ID | Item | Area | Gate |
|---|---|---|---|
| U2.1 | **Passthrough switch**: `/data/podium/usb-passthrough`, absence = on | USB | toggle changes behaviour on the next attach, no reboot |
| U2.2 | **Charger-only mode**: VBUS present, no reset, no SOF, no setup | USB | guest never shows "USB Connected" and stays usable |
| U2.3 | Quick Menu row and Settings mirror with live state | front end | the row reflects the file in both places |
| U2.4 | Toggle never changes disk, library or firmware bytes | disk | hash before and after, both states |
| S2.1 | Settle the database hash: guest bytes vs hash58 vs writer | sync | one documented algorithm, known-good and known-bad control |
| S2.2 | Settle DB version policy (v13 in place, v48 only if read) | sync | guest boots and lists after a host-written DB |
| S2.3 | Guest media arbiter: find holder, release call and event `0x3c` | USB | TEST UNIT READY without host impersonation |
| S2.4 | Guest USB stack repeatable: enumerate, mount, write, read, eject | USB | same run on two hosts |
| S2.5 | Guest-session broker: pause, snapshot, write, verify, resume | disk | no two-writer corruption in 20 cycles |
| S2.6 | `iTunesPrefs`, mount gate, SysInfo coherence | sync | macOS keeps the volume mounted |
| S2.7 | One real Finder/Music sync of a track, then a playlist | sync | guest plays the synced track |
| S2.8 | Full library sync (148+ tracks, art, playlists), eject, reboot | sync | library intact; hashes match |
| S2.9 | Play-count and rating writeback on eject | sync | host reads the new count |
| S2.10 | Windows Apple Devices/iTunes path | sync | one real sync; the 32 GB format limit documented |
| S2.11 | Photo, video, podcast, audiobook sync | sync | each appears in the guest |
| S2.12 | Format/restore: erase volume, Windows initialise, refuse whole-disk | disk | guest cold-boots after each; firmware identical |
| S2.13 | **Safe eject ends usable**: guest answers input within 2 s | USB | 10 attach/eject cycles, no reset needed |

**Gate:** L0-L5 of the sync ladder in one session with a before/after database
hash and a frame of the guest playing the new track; a second sync leaves no
duplicate or lost track; the toggles behave in both states.

## 6. Phase 3 — The full Classic feature set

| ID | Item | Area | Gate |
|---|---|---|---|
| F3.1 | Video: handover, surface/plane model, H.264, audio, OSD, seek | video | three movies with sound, seek and pause |
| F3.2 | Photos: database, JPEG, thumbnails, slideshow | photos | 100 photos, next/prev, no black frame |
| F3.3 | Games: encrypted path, Spore crash, save persistence | games | Spore plays; saves survive a reboot |
| F3.4 | Homebrew eApp host | games | a signed eApp runs from Extras |
| F3.5 | Radio: the guest's own Radio screen, tuner, RDS, seek, dock remote | accessory | camera frame of the guest Radio UI plus a 20 s mic recording of a named Norfolk station |
| F3.5b | Rockbox FM fallback plugin for the 6G build, which has no tuner | accessory | the plugin opens from the Rockbox menu and plays the same station |
| F3.6 | Extras: clock, alarms, stopwatch, notes, calendar, contacts | UI | each opens and persists |
| F3.7 | Settings: backlight, brightness, EQ, volume limit, language, reset | UI | each changes behaviour and survives reboot |
| F3.8 | Library: playlists, smart lists, shuffle, Genius, podcasts, audiobooks | library | each screen works on the owner's DB |
| F3.9 | Cover Flow: real art, no grid artifact, correct detent | UI | 50 albums, no artifact |
| F3.10 | Charging UI and battery gauge across the curve | power | bolt on cable; percentage tracks a real discharge |
| F3.12 | Sleep screen and AOD: time, battery, "connect to power" correctness | power/time | AOD and status bar agree in every state |

Hold parity is T0.18. The tour repeats it across firmwares; it is not a second
work item.

**Gate:** the 30-minute "iPod tour" on camera: every top-level menu, every app, a
game, a video, a photo, radio, sleep and charge, with no crash.

## 7. Phase 4 — Firmware breadth and the unseen-firmware drill

| ID | Item | Area | Gate |
|---|---|---|---|
| B4.1 | Rockbox 6G: USB setup packet, 4-count wheel, codec, PMU | Rockbox | boots, plays, mounts, survives reboot |
| B4.2 | Rockbox Video 5G/5.5G: same suite on the PP5022 model | Rockbox | same |
| B4.3 | PodBox: build, suite, fork features | fork | same |
| B4.4 | RockPod: same; decide MFi digital audio | fork | same or a named limit |
| B4.5 | RepriseOS: extension surface, update path, recovery | Reprise | boot, update, toggle, no crash |
| B4.6 | Selector UX: choose firmware, remember last, clean exit | front end | 10 switches, no wedge |
| B4.7 | One library across firmwares | disk | each firmware sees the same tracks |
| B4.8 | Save/settings isolation per firmware | disk | Rockbox settings do not touch retail prefs |
| B4.9 | **Unseen-firmware drill**: boot an image never run here, from a captured contract set | HAL | it reaches its own UI; a key moves it; coverage passes |
| B4.10 | Union contract: any window either Classic guest uses is modelled | HAL | differential report shows no unmodelled window |


**Parked by owner decision (17:25Z):** the Nano 3G guest, the NAND FMI model and
the Classic-as-AES-oracle test. The product is a Classic guest on the ATA bridge
(`14-storage-model.md` §5). Do not reopen these before the Classic acceptance
list is green.

**Gate:** each family's regression row passes twice from a cold boot on camera;
the drill passes with no patch and no name check.

## 8. Phase 5 — Connectivity and extensions

| ID | Item | Area | Gate |
|---|---|---|---|
| E5.1 | Host Wi-Fi service: scan, join, forget, status | host | join a real AP from the guest screen |
| E5.2 | Host Bluetooth service: pair, connect, forget, A2DP route | host | pair a headset; audio routes |
| E5.3 | Settings rows for Wi-Fi, Bluetooth, network state | guest | rows appear, open, persist |
| E5.4 | Wheel keyboard password entry | guest | join WPA2 with a 20-char password |
| E5.5 | Network-state screens with a Go to Wi-Fi action | guest | airplane mode shows the right screen |
| E5.6 | YouTube Music under Apps, not Music; not-signed-in screen | guest | screenshot of the Apps row |
| E5.7 | Host YTM daemon: device-code OAuth, library, download, ingest | host | a real account signs in; one track lands in the library |
| E5.8 | Crash fixes: "radio control isn't available", sign-in crash | guest | 20 open/close cycles, no crash |
| E5.9 | Bluetooth quality and latency; reconnect after sleep | audio | 10 reconnects; measured latency |
| E5.10 | Same on Rockbox where its UI allows | breadth | named scope or a documented no |

**Gate:** a camera-confirmed session for each, with the network up and down.

## 9. Phase 6 — Performance, power and thermal

| ID | Item | Gate |
|---|---|---|
| P6.1 | Idle guest sleeps; host suspends | < 5 % CPU at idle; case below 40 °C |
| P6.2 | Frame time on list, Cover Flow, menu | ≥ 24 fps sustained now; 30 fps target; p95 ≤ 42 ms |
| P6.3 | Boot time to menu | within 1.5x a real iPod |
| P6.4 | Battery life | 8 h audio, 4 h video, 30 days sleep |
| P6.5 | No visible throttling at 25 °C | no frame drop in normal use |
| P6.6 | Memory | no leak over 24 h |

## 10. Phase 7 — The coverage gate and release

| ID | Item | Gate |
|---|---|---|
| H7.1 | Six ledgers pass for retail, RepriseOS and Rockbox 6G | `tools/coverage gate` exits zero on each |
| H7.2 | Function attribution: unknown hot pages trend to zero | top-200 pages attributed or explained |
| H7.3 | Differential reports recorded for each pair | a window one guest uses is never missing |
| H7.4 | Reference boot on every family | no `HLE`, no `IMAGE_PATCHES`, `PODIUM_NO_PV=1` |
| R7.1 | One-command flash package with all firmwares | flashed on a spare Y2 |
| R7.2 | Signed update channel and rollback | update and roll back on device |
| R7.3 | Recovery without a computer | restore from SD |
| R7.4 | Evidence bundle per release | every claim has a path and a proof email |
| R7.8 | **Public repo current**: filtered history without `games/` or guest binaries, force-push | `git ls-remote` matches the local plan, fixes and proofs; owner approval recorded |
| R7.5 | Licence audit | every borrowed file credited; no GPL-3 code in a GPL-2 product |
| R7.6 | The acceptance list in §0 re-run end to end | one clean sweep with dates |

## 11. Iteration velocity

Velocity comes from a short, instrumented loop, not from parallel heroics.

1. **One command per question.** `tools/verify` for behaviour, `tools/coverage`
   for accounting, `tools/hwmap check` for drift. No ad-hoc shell sequences.
2. **Fail at the model.** Every bug lands in an owner file with a regression row,
   so a fixed bug stays fixed. The plan exists because fixed things were lost.
3. **Small gates.** A work item's gate is one observation, not a milestone.
4. **Parallel workstreams, one contract owner.** Agents may run in parallel across
   I, A, S and B. Two agents never change one owner file in one pass.
5. **Evidence is the cache.** A dated report replaces re-deriving a fact. A run
   that cannot be repeated is not evidence.
6. **The union rule.** Any fact either Classic guest uses goes into the map, so
   each new firmware costs less than the last.

## 12. Contract ownership

| Contract | Owner file |
|---|---|
| Wheel mapping, quantisation, packetisation | wheel module, front-end wheel config |
| Volume and routing | `dev_i2s.c`, `s5l8702.c` output |
| Clicker | `dev_i2s.c` |
| Display compose | `s5l8702.c` `disp_compose` |
| USB device model | `dev_dwc2.c` / `dev_arc.c` |
| USB presentation and toggle | `usb_bridge*.c`, `podium-usbd` |
| Disk and identity | `podium-drive`, `podium-usb`, `vdisk.c` |
| Database | `podium-library`, `sign-db.py` |
| Time | PMU/RTC model, host time service |
| Power and battery | PMU model |
| Accessory and FM | `dock.c`, `podium-radio.c` |
| Coverage | `firmware/runner/classic.c` hooks, `tools/coverage` |

## 13. What we will not build

- A decrypted-game loader. The signature check is the contract.
- A second LUN, AFC/usbmuxd or an iOS lockdown service.
- SCSI answers on the guest's behalf while its own stack runs.
- Firmware-name branches in the HAL.
- A new UI for content the guest already draws.
- A "done" row without a date and an evidence path.

## 14. Risks

| # | Risk | Impact | Mitigation |
|---|---|---|---|
| 1 | The retail DSP decode is not complete for every codec | some libraries silent | measure per codec; keep the guest pipeline |
| 2 | The media arbiter cannot be released without a patch | no guest-path sync | broker fallback: stop, write, resume |
| 3 | Database hashing is wrong | host writes rejected | settle with the unit's own DB first |
| 4 | Fine-angle wheel drifts from the original | "not an iPod" | unit-by-unit comparison against a real sweep |
| 5 | Idle power stays high | hot, short battery | host sleep on guest idle; measure |
| 6 | Forks lag upstream | breadth claims false | test the actual builds; name limits |
| 7 | Extension ABI drifts | crashes | one versioned hypercall ABI |
| 8 | RepriseOS update breaks the seam | boot failure | pin a known-good guest; regression row |
| 9 | Evidence debt returns | regressions hide | coverage gate in CI; dated ledger |
| 10 | Licence contamination | release blocked | reuse table; audit before release |
| 11 | Two writers on the disk | data loss | one owner; broker; signed-DB guard |
| 12 | Camera or mic unavailable | unverified claims | say "not verified"; never substitute a log |
| 13 | Storage scope creep (NAND, Nano, second disk) | wasted release time | `14-storage-model.md`; the owner's Classic-only decision; no NAND row |
| 14 | The USB-debug oracle writes to the desk unit | the reference is damaged | read-only default; named scratch address; owner approval |

## 15. First two weeks

1. Restore access; run the truth sweep (T0.1, T0.5).
2. Build `tools/verify` and calibrate camera and mic (T0.2-T0.4).
3. Fix the wedge and the white frame (T0.16-T0.18, T0.8).
4. Stand up the coverage harness and the hole table (T0.14, T0.15).
5. Land the time model and prove it on the Clock screen (T0.13).
6. Land the fine-angle wheel and compare it with a real sweep (A1.8, A1.10).
7. Close audible playback and capture it (A1.1, A1.5).
8. Start the hash experiment and the arbiter trace in parallel (S2.1, S2.3).
9. Ship the USB passthrough toggle and charger-only mode (U2.1, U2.2).
10. Fix the wedge guard and recover the frozen guest (T0.16, T0.17).
11. Stand up the real-Classic oracle and record one differential wheel sweep
    (T0.20, A1.10).
12. Remove the battery clamp and capture the guest's own Please Charge screen
    (T0.21).

That sequence gives the first honest "it plays music and the wheel feels right"
demo, the first real sync experiment, and it removes the two bugs that make every
other test ambiguous.
