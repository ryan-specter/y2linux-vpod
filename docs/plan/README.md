# The plan of record

This folder is the shared brain for the vPod/Iridium work: the mental model, the
gated implementation plan, the reference surveys, and the rules every agent
follows. It is written for the owner and for any AI tool (Freebuff, Claude,
Antigravity, Codex, Gemini, Cursor) that works on this repo.

Read this page first. Then read `00-mental-model.md`. Then find your workstream in
`01-implementation-plan.md` and follow `08-agent-protocol.md`.

## The goal, in one paragraph

Run **any iPod Classic-family firmware** — retail OS 2.0.5, RepriseOS, Rockbox
6G, Rockbox Video, PodBox, RockPod — on an Innioasis Y2, natively and fast, with
the same result an owner sees on a real iPod: the full UI, smooth menus, correct
wheel, music that plays, videos, photos, click-wheel games, radio and dock
accessories, sleep and charging. Sync it with iTunes/Finder/Music as an iPod.
Add what the iPod never had (Bluetooth, Wi-Fi, YouTube Music) inside the guest's
own UI. Prove every claim on the device, with the Mac's camera and microphone,
not just in a unit test.

"Replace a real iPod Classic" is a product claim, not an emulator feature list.
The acceptance test is: an owner who knows an iPod cannot tell the difference,
except where we are deliberately better.

## The truth, as of 2026-12-14

This is the honest snapshot. It is deliberately shorter than the handoff log and
it is expected to be corrected downward when evidence disagrees.

**Proven on the player (live, repeatable):**

- Retail/Reprise Classic boots to the main menu under the normal conduit.
- Menus, Cover Flow and the 8 compass zones move the selection; Cover Flow holds
  ~24 fps on the current runner (`a44ed050`), measured from the runner's
  presents/gt counters over a real carousel animation.
- Extras > Clock shows the full world map for 30 s with the display lit and no
  white pane.
- The real 103.5 GB library view boots and shows the owner's music and album art
  on the main menu (148 tracks in the original database). Separately, a re-signed
  v13 database with 29 songs is accepted by the guest; that is a different run.
- Encrypted, signed games run (Asphalt 4, Tetris). Decrypted payloads are refused
  by the OS's own signature check.
- Linux disk mode presents the real iPod identity; a Mac mounted the volume
  read-write and round-tripped a file.
- A re-signed `iTunesDB` (v13) is accepted by the guest and lists 29 songs.
- DSP audio jobs are decoded (MP3, AAC) and reach ALSA; the guest advances.
- Wi-Fi SSH and the USB gadget are independent; the lab can reach the player.

**Partial or unproven — do not claim these:**

- Audible music on the player, end to end, at a real volume. Bytes reach ALSA,
  but there is no microphone pass and no sustained playback run. ALAC, AIFF, WAV
  and gapless have no decoder and no measurement.
- Now Playing was not reached in the last full pass. The library opens; the
  track-open path needs re-proof.
- Volume bar in 1 px steps, hold-to-accelerate, and the eight-zone blend are
  proven in host tests and some camera frames, not across every firmware.
- No Finder/iTunes/Music **library sync** has ever completed. A file write is not
  a sync. The guest's disk arbiter still refuses TEST UNIT READY on its own USB
  stack, and the `hash58` writer is under suspicion (see `05-sync-and-library.md`).
- Video, photos and slideshow on Classic are not working. Movie audio, OSD and
  seek are absent. The Video guest's video path is a separate, older story.
- Spore Origins crashes. The hold-Menu exit can wedge input until a reboot. The
  white backplane still flashes on some transitions. Menu jank remains on the
  home and Settings screens.
- Bluetooth and Wi-Fi inside RepriseOS report "radio control isn't available";
  YouTube Music crashes on sign-in and sits in the Music menu, not Apps.
- Rockbox 6G USB storage is broken through the bridge (setup-packet fault).
  Rockbox 5G/5.5G, PodBox and RockPod are not regression-tested on the player.
- Idle guests burn about a full CPU core and the player runs warm.
- No claim from the last 30 days has been re-verified in one clean sweep.

The gap between "docs say done" and "owner sees it work" is the first thing the
plan fixes. Treat every old claim as a hypothesis until it appears in the truth
ledger with a date and an evidence path (`00-mental-model.md` §10).

## Read order

| File | What it answers |
|---|---|
| `README.md` (this page) | Where we are, what is true, how to use the plan |
| `00-mental-model.md` | How the whole system works, end to end |
| `01-implementation-plan.md` | The gated phases, workstreams, owners, acceptance |
| `02-firmware-matrix.md` | Every firmware family, its internals, its gaps |
| `03-rockbox-internals.md` | Rockbox 6G/Video subsystem by subsystem |
| `04-retail-and-reprise-internals.md` | Retail 2.0.5 and RepriseOS, with addresses |
| `05-sync-and-library.md` | iTunes/Finder sync, databases, hashing, the arbiter |
| `06-reference-implementations.md` | What the other iPod projects prove and what may be reused |
| `07-validation-lab.md` | The camera/mic/USB test ladder and evidence format |
| `08-agent-protocol.md` | Binding rules for every agent and tool |
| `10-regression-matrix.md` | The per-firmware smoke rows that must not regress |

## How the plan is used

1. **Pick a workstream.** Each work item has an ID (`W1.3`), an owning area, a
   gate and an evidence path. Do not start a new item while the current gate is
   unproven.
2. **Write the goal before the edit.** One line: what will be true, and how it
   will be observed.
3. **Follow the chain** in `08-agent-protocol.md`: mission -> goal -> ponytail ->
   deep research -> REA (for shipped binaries) -> impeccable -> dogfood.
4. **Record evidence** under `docs/evidence/<date>-<topic>/` with build hashes,
   commands, raw numbers and what was not checked.
5. **Update the tables.** When a gate passes, change the status in this file,
   `01-implementation-plan.md`, the parity table in `04-...`, and `AGENTS.md`'s
   handoff log. A status without a date and an evidence link is deleted.

## Contributing from another tool

Other agentic tools are expected to contribute. Use this shape so the owner can
integrate without merging prose:

- Write a proposal to `docs/plan/contrib/<tool>/<UTC date>-<topic>.md`.
- Start it with: what you read, what you ran, what you observed, what you
  propose, what would falsify it.
- Never edit files outside your own `contrib/` folder unless the owner assigns
  the area. The owner (or the integrating agent) moves accepted facts into the
  plan files.
- Reference-project names are allowed **only** inside `docs/plan/`; see the
  exception note below.

## The naming exception

`AGENTS.md` rule 1 forbids naming reference projects in product docs. These
planning files are an owner-authorised exception: they must name Rockbox,
qemu-ipod-classic, clicky and the rest, because the plan is a survey of prior
art. The exception stops at this folder's door: no reference-project name,
path, or commit id goes into `docs/` outside `docs/plan/`, into code, comments,
commit messages, UI strings or release notes. `06-reference-implementations.md`
records the licence position for each project so reuse stays lawful.

## Maintenance

- The plan is a living document: correct it when evidence disagrees.
- Keep it dense. Delete a row when it stops being true.
- The owner's time is the scarce resource. Every item must name the smallest
  experiment that proves it and the user-visible payoff.
