# Progress review — 2026-12-21

Owner request: review the agent conversations on this Mac from 2026-12-14 onward,
check whether progress matches the owner's goals, write down each request with
what was promised, what is in git and on the Y2, and rank what is still open.
This page extends `17-owner-ledger-2026-12-20.md` (A1–A29, B1–B11, C1–C11,
D1–D10) and `16-owner-missions-2026-12-16.md` (M1–M9). It replaces no history.

No credentials are copied into this page. The public-origin credential file,
the Y2 SSH login and generated passwords are not reproduced here.

## Sources read

- **Claude Code**: `~/.claude/projects/-Users-ryan-Documents-GitHub/*.jsonl`
  (current `635f0822…` and older `c2f5e16b…`), including owner messages and
  compaction summaries from 12-14 to 12-21 21:39Z.
- **Freebuff Desktop**: `~/.config/freebuff-desktop/projects/
  GitHub-eed401c5…/desktop-v2.db`. Read the 11 thread titles and
  `threads.auto_run_prompt` (owner briefs); the `messages` table has 10 rows, so
  older chat replies are not in this store.
- **Antigravity**: `~/.gemini/antigravity/conversations/*.db` (30 databases).
  Read the type-14 conversation payloads of the 12-14 → 12-16 sessions. The
  502 MB `ab8a99df…db` could not be opened read-only and was not read.
- **Grok Build**: `~/.grok/agent-host-daemon/projects/
  Users-ryan-Documents-GitHub/agent-transcripts/79e44040…/79e44040….jsonl`
  (owner queries of 12-16).
- **Repo record**: `git log`, `journal/2026-12-14.md` … `journal/2026-12-21.md`,
  the `AGENTS.md` handoff log, `comms/` notes, `17-owner-ledger-2026-12-20.md`,
  and `firmware/guest/classic-2.0.5/REPRISE-VERSION`.

Not read: the unopenable Antigravity database, Freebuff's older message bodies,
full tool logs of any session. A missing row below may come from those gaps.

## State at 2026-12-21 ~22:20Z

**Git**: HEAD `8df93f4` (Claude committed `test-card-announced.sh`). Recent
work relevant to this review: `7eeb76c` wheel button/dead-zone settle,
`963e888` OSOS 2.0.5 boot/widget screens and Classic assets, `ba8a8f3`
`podium-drive rockbox-view`, `ca6213a` Classic-only Iridium presets and
one-firmware spins, `cc868c4` journal tasks 1–2, `8df93f4` card-notice test,
`1aa9d01` onboarding, `5f8e664` Classic MBR disk view, `90db9df` SSH login page,
`72e5a8b` one first-install image per firmware.

**Player (last observed; not rechecked today after 21:30Z)**:

- Last live installs recorded in the handoff log: `/data/podium/guest/runner-y2`
  `6986dd3687e802354d564cf8383606fd` and `/usr/bin/podium-usbd`
  `9cd91f48053aefe397bf46df541ff263`, installed 10:10Z with `.prev-claude`
  copies. The journal records a successful Mac mount after that install.
- Earlier 12-21 `/usr/bin` state recorded in the journal: `iridium-vpod`
  `f8730dfd1399bc538eb5d125a029e142` (02:22Z HFS+ write rollback),
  `iridium-split` `d9f900c8242b2859a009a164926212e2`, `iridium-format-vpod`
  `a737c871…`, `podium-conduit` `900b381c…` (01:49Z; predates `1aa9d01` and
  `963e888`), `podium-emulator` `3182e012…` (02:08Z). `/data/iridium/gpu-presenter`
  is `0`.
- Nothing from `7eeb76c`, `963e888`, `5f8e664`, `ca6213a` or later has been
  deployed. `5f8e664` is rig-only; `7eeb76c` host-test-only; `963e888` has
  rendered headless frames only.
- At 21:25–21:30Z the Y2's port 22 was refused (SSH off or held). Claude's note
  says port 22 stays refused until the owner turns SSH on. No Y2 deploy,
  panel capture, camera or microphone run was possible in this review.
- Tracked guest set `firmware/guest/classic-2.0.5/REPRISE-VERSION` is `v0.5.3`
  (11 hashes), while Claude's 17:08Z note says the player runs RepriseOS 0.5.5
  body and the v0.5.5 release has 43 extensions.
- `firmware/out/` has only `Iridium-Full-…-r16-first-flash.zip` and
  `RepriseOS-…-r16-first-flash.zip` as the newest zips. r16 was built before
  commits `7eeb76c`, `963e888`, `ca6213a`, `8df93f4` and is not current; the
  vpod-reprise/vpod-rockbox/vpod-classic rehearsals were still being reported
  by Claude at 21:37Z.

**Checks that passed today (host, not Y2)**: `test-classic-patch.py` (10 words
on all three bodies), `test-s5l8702.sh` in `vpod-build:latest` (wheel Select +
detent: OS counts 8 in 4 events), `test-present.sh`, `test-youtube-ui.sh`,
`test-card-announced.sh`, `test-drive-path.sh`, `test-package-metadata.py`,
`test-experience-presets.py`. Syntax compile of conduit/radio/youtube/emulator
under `vpod-build` had only the pre-existing `tolower` warning. Full
`iridium-splash.c` compile is not possible in `vpod-build` (no `drm/drm.h`).

## Owner requests — ledger rows A–D, status now

Each row is one owner request; full wording and closing check are in
`17-owner-ledger-2026-12-20.md`. Requests first raised before 12-14 are kept
because the owner restated them in the 12-14 → 12-21 briefs.

### A. USB passthrough, sync, eject, hot-plug

| ID | Request | State on 2026-12-21 |
|---|---|---|
| A1 | Guest presents as iPod or drive while it runs | Last live pass 10:10Z: runner `6986dd36` + usbd `9cd91f48` restored the Mac mount. Y2 offline now; re-verify on Mac host. |
| A2 | Not "needs Restore"; Finder/iTunes offer sync | Open. `5f8e664` makes the presented layout match a real Classic (MBR at block 0); rig-proven only, not deployed. |
| A3 | Mac eject shows "Ejecting"/"OK to disconnect" | Rig PASS in tree. Not checked on the player; not deployed. |
| A4 | Replug and cable-in after eject reconnect without guest restart | Cause of restart found: bare FAT volume at presented block 0; fixed in `5f8e664` (rig: 5 write/replug cycles, no restart). Not deployed, not on Y2, not Mac host. |
| A5 | Charge detect starts USB; only on data host | Part in tree; `usb_role.c` gate, no new proof. Open. |
| A6 | iTunesDB header error after Folder Sync post-USB-drop | Open. |
| A7 | Scripted Mac sync of all media, name "Ryan's Y2" | Partial: one 12-18 Finder sync wrote a 45 KB iTunesDB (4 tracks); full library automation open. |
| A8 | Renames (device and Finder) do not break iTunesDB header | 12-17 rename patch; live rename still unverified. |
| A9 | Rockbox 6G mass storage and HID through bridge | Two rig faults recorded 21:50Z: block-size mismatch in Rockbox's MBR (fix `ba8a8f3` committed) and no `USBCMD.RUN` after replug (open). Front end still must boot Rockbox on that view. Not on player. |
| A10 | Disk Use; initialise/format from Mac or PC | Open. |
| A11 | iTunes Restore stops guest, wipes, opens Iridium installer | Markers in tree, uncommitted/not verified. |
| A12 | iTunes Update stops guest, keeps media, updates RepriseOS | Same; open. |
| A13 | Works with Apple Music, Finder, Apple Devices, iTunes, Rhythmbox, libgpod | Partial (Finder/Music only); open. |
| A14 | Brand-new card syncs like new iPod, only 3 stock games | Open. |
| A15 | Card swap → onboarding; SD removal never crashes | Open. |
| A16 | Linux broker presents same iPod when guest stopped | `podium-msc` exists; verify open. |
| A17 | Rockbox Utility / RepriseOS installer detect vPod | Open. |
| A18 | Disk mode, DFU/WTF, restore screen, Menu+Select restart | Partial (Menu+Select setup path); open. |
| A19 | Ledger protects downloaded YTM/games from sync deletion | Open. |
| A20 | Quick Menu > USB: Mode Default/Alternative + Connect now | Host `test-present.sh` PASS; `podium-usbd` Connect-now cable pulse rig PASS 02:02Z (repo only). Not verified on player. |
| A21 | Alternative mode updates iTunesDB itself | Open; no on-Y2 writer. |
| A22 | Normal read-write mount never taken as Restore | Fixed in tree; rig FAT/HFS+ cycles clean; not deployed. |
| A23 | Factory exFAT card → onboarding (vPod space, first updates) | Open; needs owner go-ahead for real card wipe. |
| A24 | Charge state refresh ≤1 s in guest | Poller/cable edge in tree; 12-21 morning: power edges reach guest but dark-theme battery icon has no bolt and is identical on battery/cable. Open. |
| A25 | Keep Freebuff prompted (computer use) | Comms notes used; this review is a result. Ongoing. |
| A26 | Complete reset, reassign space, onboard again; adopt swapped card | `1aa9d01` + `affe01e` in tree, host tests pass. Owner's Y2 reset failed (10:40Z); live reset must preserve/reseed runner/usbd, work with/without microSD. Open and high priority. |
| A27 | Formattable from Mac (HFS+) and PC (FAT32), RW transfers | Rig volume-erase PASS; Linux HFS+ writer rolled back as unsafe (02:22Z); whole-device erase refused; not deployed. |
| A28 | Novice first run like 2007–2012 iPod on camera | Onboarding changes in `1aa9d01`; card-notice test `8df93f4`; no end-to-end camera run since. Open. |

### B. Display, performance, timing

| ID | Request | State on 2026-12-21 |
|---|---|---|
| B1 | 60 Hz pacing, GUI regression, heat | CPU/NEON Catmull scaler live 02:08Z: 360 frames, 14.5 ms latency / 12.2 ms CPU average. Heat and sustained idle open. |
| B2 | CFW Info / About / Legal / Extensions > Usage slow | Open; no new timings. |
| B3 | Audio stutter while scrolling Legal | Open. |
| B4 | Upscaling/enhancement default, toggles in Iridium > Advanced, same frame rate | Toggles exist; owner's contrast/up-scale targets differ (ledger); no Y2 A/B now. |
| B5 | Video frames under OSD | Fixed per Freebuff; 12-21 morning: 900 video frames at 29.97 fps, test clip audio silent — movie audio still unproven. |
| B6 | Voice Memos / stopwatch count correctly | Stopwatch passed 29.39 s over 29.18 s Mac time on 12-21 morning; Voice Memos/mic recording still open. |
| B7 | Photo slideshow with full synced library | Full-screen photo opens; slideshow is black; open. |
| B8 | Ken Burns, white backplane pop-in, Clocks pane | 12-15 fixes hold for Clocks; rainbow transition frames remain open (`7835f77` static findings + trace needed). |
| B9 | Iridium menu makeover at 240p from real osos/RepriseOS assets | Partial: `963e888` boot screen, widgets and some screens at 240p; most conduit menus still 480x360. Task 4 unification into one presenter path remains open. |
| B10 | Games saturate 60 Hz | Owner reports games render great; per-game present rates missing; Bejeweled listed twice. |
| B11 | New setups default to Enhanced | Open. |

### C. Power, input, audio

| ID | Request | State on 2026-12-21 |
|---|---|---|
| C1 | Battery accuracy 80–98 %, fast charge updates, Charged / Connect to Power | 12-16 model; dark-theme bolt icon missing on 12-21; open. |
| C2 | Charging status on wall charger | Open. |
| C3 | Hold: wheel touch doesn't wake backlight; power wakes/toggles hold when lit | Open; needs owner hand test. |
| C4 | Inline volume under hold | Open; confirm real Classic behaviour first. |
| C5 | Cover Flow double-back goes Home | Open. |
| C6 | Fine volume near 100 % | Do not change wheel decoder; check volume curve; owner hand test open. |
| C7 | Working mic driver; Voice Memos records | Open; low-volume mic check heard nothing. |
| C8 | Piezo clicker ~30 % speaker level, speaker only, honours firmware | Done 12-12/13; re-verify open. |
| C9 | Wi-Fi/BT auto-sleep and timers across UIs; BT default Off | Open. |
| C10 | Guest memory >64 MB, relax library limits (target 1M tracks) | Open investigation. |
| C11 | FM radio via simulated iPod Remote (iAP) | `ccb5768` simulation fix in tree, not deployed; real cable-out test needed (row hidden on data cable by design). |

### D. Firmware coverage, extensions, distribution

| ID | Request | State on 2026-12-21 |
|---|---|---|
| D1 | Test every use case on every current firmware | Partial; Rockbox 6G USB fails on rig (two faults above); cross-firmware regression rule adopted. |
| D2 | Firmware-agnostic runner; patches only for performance | Rule in protocol; 11th guest USB patch removed (task 1, `read10-direct-055.patch` now 10 words); 5f8e664 fixes cause. |
| D3 | YTM downloads from Iridium/plugins ingested via Folder Sync | Extension shipped; full flow unverified. |
| D4 | Wi-Fi/BT control from RepriseOS extensions and Rockbox plugins | Extensions shipped 12-12; USB Debug extension menu missing on Y2 (owner report) and guest radio control previously failed. Open. |
| D5 | Decrypted games auto-replace synced encrypted ones; Get Games over Wi-Fi | Get Games worked 12-18; on Y2 it says "No catalog" (catalogs never installed), fix `aa2515e` not deployed. Open. |
| D6 | Fresh flash zip + new microSD → guided onboarding; OTA updates | CI `72e5a8b`, presets `ca6213a`; first-install zips stale r16; onboarding and no-microSD paths unverified on Y2. |
| D7 | osos 2.0.5 bundled for self-heal; RepriseOS installer/updater extension | Open. |
| D8 | Portability arm64, x86, x86-64 | aarch64 VM/build passes; matrix incomplete. |
| D9 | Public GitHub kept current | Origin diverged; credential file is in public history; cleanup needs owner decision/force push. Do not push. |
| D10 | Proof email per visible milestone | Rule exists; `tools/proof-mail` has no credential on this Mac. Blocked. |

## New requests since the 12-20 ledger (E rows)

| ID | Request (source, date) | Promise / state | Open |
|---|---|---|---|
| E1 | Review Claude, Freebuff, Antigravity and Grok histories and steer the goal (owner, 12-21 21:30Z) | This review. Claude JSONL, Freebuff thread briefs, Antigravity type-14 payloads and Grok transcript read. | One Antigravity DB unreadable; Freebuff old messages absent; review prose to keep current. |
| E2 | First-install zips current and SSH accepts username/password auth as the Iridium menus show (owner, 12-21 21:30Z) | `podium-ssh` login page fix `90db9df` in git. First-install r16 zips are stale; all four presets not yet reported built. | Rebuild four zips from committed HEAD after task 4; verify SSH auth on a fresh image and on Y2 (port 22 currently refused). |
| E3 | 240p Iridium menus go through the same enhancement/upscaling as the vPod guest (owner verbatim, 12-21 21:37Z) | Task 4 in progress. Current code still renders most Iridium screens at 480x360; `963e888` adds 240p widgets only on some screens. | Draw every Iridium screen in 320x240 and present through the guest presenter/scaler including the upscale toggle; render headless frames; measure Y2 frame time on/off (blocked until SSH returns). |
| E4 | On-device reset/onboard anytime; reset must never break Iridium (owner 01:30Z, 19:26Z; reset failure 10:40Z) | `1aa9d01` onboarding and setup-again path in tree. Owner's reset failed; live builds can fall back if reset clears `/data`. | Diagnose from owner readback; keep or re-seed runner `6986dd36`/usbd `9cd91f48`; work with/without microSD; verify on Y2. |
| E5 | Work from device: arm32 VM on host, SSH and RepriseOS USB Debug extension, faster iteration (21:30Z) | arm32 user-mode qemu/binfmt in colima VM (A29). | Y2 SSH off/refused; USB Debug menu not working in guest; cannot deploy or measure until owner enables SSH. |
| E6 | Iridium full build Classic-only; firmware-specific spins no Firefox/desktop/package options (owner, 10:40Z) | `ca6213a`: presets updated (`no_desktop`, `no_packages`, Classic-only full set); `test-experience-presets.py` PASS. | Verify packaged menus on each spin; build and report zips; install test. |
| E7 | Release quality: easy SSH enable + visible login; fix rainbow transitions; no "Reborn" on splash; works with/without microSD (owner, 10:40Z and earlier) | SSH page `90db9df`; transition lead `7835f77`; Reborn removal from release surfaces in working tree/journal; no release rebuild. | Fresh-image SSH flow; transition trace/capture; rebuild zips; microSD-less boot and reset. |
| E8 | RepriseOS 0.5.5 tracked body + v0.5.5 extensions match the player/public release (Claude note, 17:08Z) | Open: tracked `REPRISE-VERSION` is `v0.5.3`; player body is 0.5.5 per note; `test-classic-patch.py` has 0.5.5 cache body. | Update `firmware/guest/classic-2.0.5` set from verified fetch, keep `battery-percentage.rvx` out, regenerate `MANIFEST.sha256`, `tools/classic-inputs` all ok. |
| E9 | Do not roll back live runner `6986dd36` / podium-usbd `9cd91f48` (owner, 10:40Z) | Live at 10:10Z; preserved through this work (nothing deployed). | Keep/re-seed during reset; verify on next deploy. |
| E10 | Dogfood every feature as a user expects (owner, 21:30Z) | 12-21 morning on-device pass found gaps: USB gadget held by stray `ntpd` (fix in repo, not deployed), Get Games "No catalog" (fix not deployed), FM radio cable-out, black slideshow, battery bolt, wheel overshoot, duplicate Bejeweled, one-minute guest freeze. | Deploy verified fixes and rerun user-level pass with camera/mic when available. |
| E11 | Rockbox 6G is a first-class guest (standing, 12-16) | `ba8a8f3` `rockbox-view` committed. | Wire Rockbox to that view in `podium-emulator.c`; fix replug `USBCMD.RUN`; test storage/HID on rig and Y2. |

## What changed on this Mac since the ledger (revision 1.3)

- Task 1: removed the 11th guest patch word from
  `firmware/patches/classic/read10-direct-055.patch`; test expects 10 words on
  reprise.bin, osos.bin and `.cache/reprise-0.5.5.bin` (PASS on Mac).
- Task 2: committed wheel settle fix `7eeb76c` (host test PASS in
  `vpod-build:latest` aarch64; not on Y2), Iridium OSOS widgets/screens
  `963e888` (syntax + four host UI/queue tests PASS; not on Y2), packaging
  presets `ca6213a` (metadata/preset tests PASS) and journal `cc868c4`.
- Claude concurrently committed `5f8e664` MBR layout, `ba8a8f3` rockbox-view,
  `90db9df` SSH login page, `8df93f4` card-notice test.
- On the Y2, last live install remains runner `6986dd36`/usbd `9cd91f48` from
  10:10Z; SSH port 22 refused 21:30Z.

## Open work, ranked

### P0 — blocks owner acceptance or live testing

1. **Restore Y2 access and deploy verified USB fixes.** Owner must turn SSH on
   (or reconnect Wi-Fi); then install runner with `7eeb76c` and `5f8e664`
   (Classic MBR view) and `podium-usbd` without rolling back `6986dd36`/
   `9cd91f48` gains; verify eject/replug on a Mac and the reset path.
2. **Make reset-to-onboarding safe.** Diagnose from the owner's readback;
   reset must keep or re-seed live runner/usbd and work with and without a
   microSD; verify on device. (`A26`, `E4`, `E7`)
3. **Current first-install packages for all four presets.** Rebuild from
   committed HEAD after task 4; update tracked RepriseOS to 0.5.5 body + v0.5.5
   extensions and MANIFEST; confirm SSH username/password auth and visible
   login on a fresh image; no stale r16 zips. (`E2`, `E6`, `E7`, `E8`)
4. **Iridium 240p makeover through the guest presenter path.** Every Iridium
   screen drawn at 320x240, including OSOS fonts/widgets/status bar/chevrons/
   selection gradient/toggles/volume texture/two-pane Wi-Fi-Bluetooth-YTM and
   inline character row; same scaler/sharpening/contrast and upscale toggle as
   guest frames; headless side-by-side renders; Y2 frame time on/off when SSH
   returns. (`B9`, `E3`)
5. **Rockbox 6G USB.** Boot Rockbox on the 4 KiB-unit view; fix post-replug
   `USBCMD.RUN`; prove host mount RW and HID keys on rig, then player. (`A9`,
   `E11`, `D1`)

### P1 — user-visible reliability and parity

6. **USB sync/eject/restore completeness** on real Mac hosts: Finder/Apple
   Music full library, Apple Devices/iTunes/Rhythmbox/libgpod, Restore/Update
   markers, Alternative-mode iTunesDB writer, whole-device erase/HFS+/FAT32
   verification, new-card setup and download protection. (`A2–A23`)
7. **Novice onboarding and card lifecycle end to end** on camera, with and
   without microSD, card swap and card notice; rainbow transition frames trace
   and fix; Reborn removed from all release surfaces. (`A14`, `A15`, `A26`,
   `A28`, `B8`, `E7`)
8. **Deploy the already-fixed 12-21 morning gaps**: `ntpd` close-on-exec/usbd
   stray-holder handling, Get Games catalogs, FM radio cable-out fix; then
   rerun the morning gap list. (`E10`, `D5`, `C11`)
9. **Guest extension gaps**: USB Debug extension menu/disk-use control; radio
   control from RepriseOS/Rockbox; Wi-Fi/Bluetooth/YouTube Music two-pane parity
   and YTM download/Folder Sync flow. (`D3`, `D4`, `E5`)
10. **Power/input/audio proofs**: battery bolt and 80–98 % accuracy, wall
    charger, hold/inline volume, mic/Voice Memos, movie audio, slideshow black,
    wheel overshoot and physical-wheel test, guest memory pool, heat/idle.
    (`B1`, `B5–B7`, `C1–C7`, `C10`)
11. **Automation and evidence**: per-firmware regression matrix, per-game 60 Hz
    present rate, frame timings for slow CFW pages, camera/mic baseline, proof
    email credential. (`B2`, `B3`, `B10`, `D1`, `D10`)

### P2 — project hygiene and owner decisions

12. **Security and publication**: credential file remains in public origin
    history; remove from history and rotate exposed passwords requires owner
    decision (force push not done). Do not push. Fix D9 divergence with owner.
13. **Documentation truth**: update `docs/plan/README.md` (still dated 12-14)
    after P0 fixes; keep this review and ledger current; record remaining
    unanswered owner decisions (publish radiofw asset, owner serial/GUID in
    packages, osos base in every image, card wipe go-ahead, push approval).

## Unanswered owner decisions (carried forward)

- Remove the credentials file from public history (force push) and change the
  exposed passwords.
- Push approval; merge strategy for the diverged origin.
- Publish the radiofw build-inputs asset.
- Whether packages carry the owner's real serial/GUID.
- Whether the osos base goes in every image.
- Go-ahead to wipe/reformat the factory card (A23).
- Hand test of the physical wheel in a list (overshoot real vs injection).

## What could not be verified

- Nothing was deployed to or observed on the Y2 in this review: SSH port 22 was
  refused at 21:30Z; no panel, camera or microphone capture was possible.
- First-install zips for the four presets were not (re)built or tested here;
  r16 predates the latest commits.
- RepriseOS 0.5.5 body/extension set update was not performed here.
- Iridium menu frame time on Y2 with upscaling on/off is not measured.
- One Antigravity database (502 MB) could not be opened; Freebuff's store has
  only thread briefs, not all chat messages.
