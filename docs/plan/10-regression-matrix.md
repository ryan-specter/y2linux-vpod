# The regression matrix

One row = one scripted user path + the observable that must be true. Run the row
for the firmware you touched and for every firmware that shares the path. A row
is not "pass" because the screen appeared; it passes when the observable is in a
frame, a recording or a host transfer, and the raw numbers are kept.

Status legend: **PASS** (dated), **FAIL**, **BLOCKED** (no access), **TODO**.
Every pass carries a date and an evidence folder. Rows without a date are TODOs,
however green the last session felt.

---

## R0 — The shared path (all firmwares)

| # | Path | Observable | Status |
|---|---|---|---|
| R0.1 | Cold boot to main menu | menu frame; no panic; no preparation panel | PASS 2026-12-13 (retail) |
| R0.2 | 20 start/exit cycles | no wedge, no manual kill | TODO |
| R0.3 | Wheel: 8 zones + 4 diagonals | selection moves in the compass direction | PASS host; camera partial |
| R0.4 | Wheel: one detent = one row | row N -> row N+1, no skip | PASS earlier |
| R0.5 | Wheel: slow reverse sweep | no overshoot, no stuck selection | TODO |
| R0.6 | Volume: slow sweep | one pixel per step, monotonic | BLOCKED (no track) |
| R0.7 | Hold switch | keys and wheel ignored; lock icon | PASS host |
| R0.8 | Held Menu 2 s | returns to selector, input alive | FAIL (wedge) |
| R0.9 | Backlight idle + wake | dims, wakes on key, frame visible | PASS (Always On test) |
| R0.10 | Sleep / wake | state preserved; no crash | TODO |
| R0.11 | Charging + battery | bolt icon on cable; gauge tracks | PARTIAL |
| R0.12 | Panel transitions | no white/half-composed frame | FAIL (reported) |
| R0.13 | Frame pacing (menu, list, Cover Flow) | measured fps + p95 frame time | PASS 24 fps Cover Flow |
| R0.14 | Thermal at idle and playback | temperature and CPU recorded | FAIL idle (1 core) |

---

## R1 — Retail OS 2.0.5 / RepriseOS

| # | Path | Observable | Status |
|---|---|---|---|
| R1.1 | Music -> Songs -> play | Now Playing advances; audio audible | TODO (not reached 2026-12-13) |
| R1.2 | Album/artist/genre/composer lists | correct rows and art | TODO |
| R1.3 | Playlist, shuffle, repeat, gapless | behaviour matches | TODO |
| R1.4 | Cover Flow | covers move one per detent, art correct | PARTIAL (grid artifact) |
| R1.5 | EQ / volume limit / Sound Check | audible difference | TODO |
| R1.6 | Clicker Off/Speaker/Headphones/Both | only the right route makes the tick | HOST |
| R1.7 | Videos -> play | video + sound + seek | TODO (not built) |
| R1.8 | Photos -> view + slideshow | full-screen photo, next/prev | TODO |
| R1.9 | Games -> Asphalt 4, Tetris | play, input, exit | PASS 2026-12-12 |
| R1.10 | Games -> Spore Origins | play | FAIL |
| R1.11 | Extras -> Clock 30 s | world map, no white pane | PASS 2026-12-13 |
| R1.12 | Extras -> alarms/stopwatch/notes | open, persist | TODO |
| R1.13 | Settings -> every row | persists after reboot | PARTIAL |
| R1.14 | Disk mode -> Mac mount | read/write, eject | PASS earlier |
| R1.15 | Guest USB -> host mount | READY + mount, no impersonation | FAIL (arbiter) |
| R1.16 | Finder/Music sync one track | guest plays it | NEVER |
| R1.17 | RepriseOS RVX -> every extension | opens, no crash | FAIL (BT/Wi-Fi/YTM) |
| R1.18 | RepriseOS eApp -> Apps | opens, frame callback | TODO |
| R1.19 | YouTube Music sign-in | OAuth completes, library shows | FAIL |

---

## R2 — Rockbox `ipod6g`

| # | Path | Observable | Status |
|---|---|---|---|
| R2.1 | Boot to menu | menu frame, no fault | PASS earlier |
| R2.2 | Play MP3/FLAC/AAC | audible, position advances | TODO |
| R2.3 | Wheel scroll + buttons | one row per detent, correct keys | TODO (4-count contract) |
| R2.4 | USB mass storage | host mounts, file round-trip | FAIL (setup packet) |
| R2.5 | USB HID | host sees keys | TODO |
| R2.6 | Settings persist | reboot keeps settings | TODO |
| R2.7 | Theme/WPS | correct draw, no artifact | TODO |
| R2.8 | Database/tagcache | scans the shared library | TODO |
| R2.9 | Plugin: pictureflow / mpegplayer | opens, plays | TODO |
| R2.10 | H.264 player | plays (upstream 2026-09) | TODO |
| R2.11 | Recording | line-in/FM capture | TODO |
| R2.12 | FM radio | tunes, RDS | TODO |
| R2.13 | Sleep/off | wakes/off correctly | TODO |
| R2.14 | ROLO | loads a new image | TODO |

---

## R3 — Rockbox `ipodvideo` (5G/5.5G)

Same rows as R2, on the PP5022 model, plus:

| # | Path | Observable | Status |
|---|---|---|---|
| R3.1 | Boot to menu | menu frame | PASS earlier |
| R3.2 | Video (mpegplayer) | plays with sound | PASS earlier (panel) |
| R3.3 | ARC USB storage | host mounts | PARTIAL |
| R3.4 | WM8758 audio routes | speaker/jack | TODO |

---

## R4 — Forks (PodBox, RockPod)

| # | Path | Observable | Status |
|---|---|---|---|
| R4.1 | PodBox `ipod6g` boot | menu | TODO (local builds Video-only) |
| R4.2 | RockPod `ipod6g` boot | menu | TODO |
| R4.3 | Fork features (its own UI, MFi) | named feature works | TODO |
| R4.4 | Shared library | same tracks, no duplication | TODO |
| R4.5 | Settings isolation | fork settings do not leak | TODO |

---

## R5 — Connectivity (RepriseOS first)

| # | Path | Observable | Status |
|---|---|---|---|
| R5.1 | Settings -> Wi-Fi -> scan | real APs listed | FAIL |
| R5.2 | Join WPA2 with wheel keyboard | connected; IP shown | TODO |
| R5.3 | Forget network | removed; state updates | TODO |
| R5.4 | Bluetooth -> scan/pair | headset pairs | FAIL |
| R5.5 | A2DP playback | audio in the headset | FAIL |
| R5.6 | Reconnect after sleep | audio returns | TODO |
| R5.7 | Network down -> YTM screen | "not connected" + Go to Wi-Fi | TODO |
| R5.8 | YTM sign-in -> library -> play | track plays | FAIL |
| R5.9 | YTM download -> local library | track appears in Music | TODO |

---

## R6 — Sync ladder (host-side)

| # | Path | Observable | Status |
|---|---|---|---|
| R6.1 | L0: device enumerated with real identity | descriptor + INQUIRY + EVPD | PASS (Linux mode) |
| R6.2 | L1: volume mounts read-write | mount + write + read | PASS (Mac, Linux mode) |
| R6.3 | L2: host writes a valid database | guest lists the track | PARTIAL (re-signed v13) |
| R6.4 | L3: guest accepts a host-written DB | boot + list + play | PARTIAL |
| R6.5 | L4: one real Finder sync | track appears and plays | NEVER |
| R6.6 | L5: full library sync + reboot | library intact | NEVER |
| R6.7 | L6: play-count writeback | host reads the count | NEVER |
| R6.8 | Windows Apple Devices sync | same | NEVER |
| R6.9 | Photo/video/podcast sync | appears in guest | NEVER |

---

## How to add a row

1. Write the smallest path a person would take, from a named screen.
2. Name the observable that cannot be faked: a frame, a sound, a host read.
3. Add it to the firmware it belongs to, and to R0 if shared.
4. Run it, date it, link the evidence folder, and say what you did not check.

A row that cannot run because the device is unreachable is **BLOCKED**, not
skipped and not passed.
