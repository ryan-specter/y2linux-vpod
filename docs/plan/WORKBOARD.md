# The workboard

Status: 2026-12-14 17:20Z, revision 6. One row per outcome. The board is the
shared handoff between Freebuff, Claude, Antigravity and the owner. `01-implementation-plan.md`
holds the sequence; this page holds what is moving now.

## Rules

1. **Lead, not owner.** `AGENTS.md` §7 says no task is reserved. The lead column
   names who holds the row now; any agent may take a row after writing the
   handoff and announcing it. Two tools never edit one owner file in one pass.
2. **A row moves on an observation.** The gate column is one check. A row that
   says done without an evidence path is set back to open.
3. **The player has one lock.** Take `/data/podium/LOCK` before stopping or
   driving the guest. Release it in the same pass.
4. **Handoff is data, not chat.** A handoff writes the row, a note in
   `contrib/<tool>/`, and the next action. The receiving tool reads both.
5. **No row starts while its dependency is red.** The dependency is in the ID.
6. **The oracle is read-only.** No `WRITE32` on the desk Classic without a named
   scratch address and the owner's approval.

## Missions (2026-12-16)

The owner directive is broken into M1–M9 in
`16-owner-missions-2026-12-16.md`: upscaling toggle and native 240p look,
Dev/Debug settings with default-off SSH/debug, realtime guest priority and
power, expanded guest memory pool, Iridium/guest-extension interface craft,
RepriseOS maintainer documentation, and Rockbox full-feature testing.
This pass lands M1 and the Dev/Debug tab in the working tree only (host test
and headless render; not deployed or verified on the player); M9 rules are
updated in the working tree. M2–M8 remain open.

## Now

| ID | Outcome | Lead | State | Gate | Evidence |
|---|---|---|---|---|---|
| T0.16 | Guard restarts a guest whose `gt` stops | Freebuff | partial | real wedge: 2 restarts at 15.7 s, then the guest UI; 10 cycles still open | `docs/evidence/2026-12-14-wedge-guard/` |
| T0.17 | `PV_CL_RESTORE` wedge has a modelled cause | Antigravity | open | 100 exits, no wedge | boot wedges 2 of 3 starts; guard now recovers it |
| T0.23 | Boot wedge rate is measured, not guessed | Freebuff | open | 10 cold starts; count wedges and recoveries | 2 of 3 on 2026-12-14 17:29Z |
| T0.18 | Hold locks keys and wheel; sleep wake is not hold | Antigravity | open | padlock frame; 10 toggles | hold on sleep only woke the guest |
| T0.19 | A frozen guest keeps the last frame; `presents` does not advance | Freebuff | open | frozen frame stays frozen; count stops | one stale panel frame |
| T0.22 | Boot to first frame has a measured baseline | Freebuff | open | seconds for retail and Rockbox, cold and warm | — |
| T0.20 | Host driver for the Classic USB-debug extension | Freebuff | partial | INFO, touch and a framebuffer read | real unit: INFO, 31-extension walk, screen text, Center input; guest USB unobserved | `docs/evidence/2026-12-14-reprise-debug/` |
| T0.24 | RepriseOS extensions and games install from the device | Freebuff | partial | 37 RVX + 7 games on the guest; seed and manifest at 20 files, `tools/classic-inputs` green; manager app and Iridium rows built | crash was `appearance.rvx` (excluded from the seed too); lock-screen clock not drawn; guest USB Debug not yet seen | `docs/evidence/2026-12-14-reprise-debug/`, `docs/plan/PRODUCTION-READINESS-2026-12-14.md` |
| T0.21 | 0-2 % on cable shows the guest's Please Charge | Freebuff | partial | camera frame at 1 % | 3600 mV clamp removed; 1 % charging drove guest gauge to level 0 and the Charging screen; camera black, Classic not paired, no separate Please Charge title | `docs/evidence/2026-12-16-battery-signals/` |
| A1.1 | Music is audible from library to speaker, 10 min | Claude | open | mic + spectrum, no underrun | bytes reach ALSA only |
| A1.5 | Volume moves 1 px per step, slow and fast | Freebuff | open | slow sweep on camera | host tests only |
| A1.10 | Wheel counts match a real Classic sweep | Claude | open | differential counts via the oracle | — |
| S2.1 | One documented database hash algorithm | Claude | open | known-good and known-bad control | hash58 disagreement |
| S2.3 | Guest media arbiter releases TEST UNIT READY | Antigravity | open | TUR without host impersonation | CSW 1, `02/04/01` |
| U2.1 | USB passthrough switch, on by default | Freebuff | open | both states change the attach | switch absent in code |
| B4.1 | Rockbox 6G mounts over USB through the bridge | Antigravity | open | host mount, write, eject | setup-packet fix built, not deployed |
| R7.8 | Public repo is current, without commercial game files | Owner + Freebuff | blocked | `git ls-remote` matches; approval recorded | 101 commits ahead; 95 MB `games/` |
| F3.5 | Guest Radio UI plays a Norfolk station | Antigravity | open | camera frame + 20 s mic recording | host-only dock tests |
| E5.8 | Wi-Fi, Bluetooth and YTM do not crash | Antigravity | open | 20 open/close cycles | crash on sign-in |

## Recently closed

| ID | Outcome | Evidence | Date |
|---|---|---|---|
| — | Conduit no longer overwrites the deployed front end | `repair.log`, `reboot-main-menu.png` | 2026-12-13 |
| — | Clock holds the world map 30 s with the display lit | `clockon-0/30.png` | 2026-12-13 |
| — | Cover Flow 24 fps on runner `a44ed050` | 49 frames / 2.007 s | 2026-12-13 |

## The desk

- **vPod (Y2):** retail Classic main menu on screen (owner photo, this turn).
  The 16:39Z wedge was cleared by a power cycle, not by the guard; the cause is
  open (T0.16, T0.17).
- **Storage:** Classic-only. One ATA disk image, partitions at fixed offsets, no
  NAND path (`14-storage-model.md`).
- **Real Classic:** reference unit. Its role is the oracle, not the test bed.
  It was last seen in BootROM DFU `05ac:1223`; it must be out of DFU to run the
  extension.
- **Nano 3G:** parked by the owner's 17:25Z decision. Not a work item; no
  image will be decrypted for this plan.
- **Camera/mic:** aimed at the Y2. The camera view is rotated against the
  owner's view; label frames before you judge direction.
- **Headphones:** on the Y2, resting by the Mac. The mic is mono; a silent
  capture is a failure, not a pass.
