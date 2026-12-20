# Owner ledger: every request, all tools, all time (2026-12-20)

Status: 2026-12-20 21:35Z, revision 1.3 (A22, A27 updated; A29 added), Claude on the Mac. This extends
`16-owner-missions-2026-12-16.md` (M1–M9) and `WORKBOARD.md`; it does not replace them.

**Why this page exists.** The owner's requests reach Claude Desktop, Freebuff,
Antigravity and Grok Build, often as the same pasted brief. Items slip between
tools (the mic driver is the owner's example). Each row is one request, who leads
it now, its state, and the one check that closes it.

**Rules**
- A row is **done** only when its check has run and the evidence path is filled in.
- **verify** means work exists but nobody has checked it on the player since 12-18.
- Today's on-device state is the owner's best yet: protect it. No deploy without a
  `.prev` and a journal line.

**Sources read for revision 1:** Claude transcripts 12-11 → 12-20 (owner messages
only), this repo's `journal/`, `comms/`, the `AGENTS.md` handoff log, and the
owner's 12-20 brief. **Not yet read:** Antigravity brain (`~/.gemini/antigravity/brain`,
32 sessions), Grok Build (`~/.grok/build-desktop`) and the Freebuff chat store. A
row they add goes in revision 2.

**Leads:** C = Claude (USB, sync, onboarding, ledger); F = Freebuff worker (display,
perf, timing, audio input, power/input rules, menu makeover). The owner is the only
one who tests the wheel by hand.

## A. USB passthrough, sync, eject, hot-plug (C)

| # | Request | First asked | Lead | State | Closing check |
|---|---|---|---|---|---|
| A1 | Guest presents to Mac/PC as an iPod or a drive, while the guest runs | 12-11 | C | **verify, blocked today:** `/run/podium/usb-cable-sim`=`0` (since 19:04) hides the cable; port is `[CDP]`. Rig (colima dummy_hcd) attaches the guest disk: 65536×4 KiB, partition read, 120 KiB reads | Mac `ioreg` shows 05ac:1261 + serial; `diskutil list` shows the volume |
| A2 | Not "needs Restore": Finder/iTunes offer sync | 12-20 | C | open | Finder device page shows sync tabs, no Restore banner |
| A3 | Eject from Mac → guest shows "Ejecting"/"OK to disconnect" | 12-20 | C | **rig PASS (in tree, uncommitted):** eject now gets good status (bridge waits for the guest's CSW + 300 ms); player not checked | `diskutil eject` → panel frame of the guest's screen |
| A4 | Replug, and cable in after eject, reconnect without a guest restart | 12-20 | C | **rig PASS with a guest reboot:** after eject + unplug the guest itself requests a reset (leave-USB handler `0x0810b5e0` → vmethod +0x90); front end restarts it; reattach in 34 s and the written file reads back. Open: does a real Classic reboot there? | unplug/replug ×3 → enumerates each time; guest charging screen follows |
| A5 | Charge detect triggers the USB (re)connect; USB only tried on a data host | 12-20 | C | **partly in tree:** usb_role.c start gate (SDP/CDP), cable.c | hot-plug test log + guest screen |
| A6 | iTunesDB header error from Folder Sync after a USB drop | 12-20 | C | open | Folder Sync runs clean after a sync, extension unmodified |
| A7 | Automate this Mac: sync all music, videos, photos, podcasts, name "Ryan's Y2" | 12-20 | C | partial: 12-18 Finder sync wrote a 45 KB iTunesDB (4 tracks) | scripted `tools/` sync run + on-device library counts |
| A8 | Renames on the device and from Finder don't break the iTunesDB header | 12-20 | C | 12-17 rename patch deployed, **live rename not verified** | rename ×3 each way, then sync + Folder Sync clean |
| A9 | Rockbox 6G mass storage and HID through the bridge | 12-11 | C | 12-12 Rockbox RO export worked (podium-msc path); guest-bridge MSC open | Mac mounts Rockbox's own MSC volume RW; HID keys reach the Mac |
| A10 | Disk Use mode; initialise/format from Mac or PC | 12-11 | C | open | Disk Utility erase + iTunes "Restore" flow on the rig, then the player |
| A11 | iTunes Restore (DFU-style) → stop guest, wipe, Iridium RepriseOS installer | 12-20 | C | **in tree, uncommitted (not mine):** C6 restore/update markers in usb_bridge.c | Restore click → marker → installer screen |
| A12 | iTunes Update → stop guest, keep media, update RepriseOS on device | 12-20 | C | same as A11 | Update click → RepriseOS version bumps, library intact |
| A13 | Works with Apple Music, Finder, Apple Devices (Win), iTunes, Rhythmbox, libgpod | 12-11 | C | Finder/Music partial | one sync per host app |
| A14 | Brand-new card: syncable like a new iPod, only the 3 stock games | 12-20 | C | open | reformat 128 GB on the Y2 → onboarding → first sync |
| A15 | Card swap → onboarding; SD removal handled like an iPod (no crash) | 12-12 | C | open | swap test with camera |
| A16 | Linux-side broker presents the same iPod when the guest isn't running | 12-12 | C | podium-msc exists (12-12) | sync with guest stopped, same identity |
| A17 | Compatible with Rockbox Utility and the RepriseOS installer on the computer | 12-12 | C | open | each installer detects and installs to the vPod |
| A18 | Emulate disk mode, WTF/DFU, "Connect to iTunes to restore" on failure; Menu+Select restart | 12-12 | C | Menu+Select 12 s opens vPod Drive setup (12-15) | each mode reachable and shown on the panel |
| A19 | Ledger protects on-device downloads (YouTube Music, games) from sync deletion | 12-11 | C | open | sync after a download keeps the file |
| A20 | Quick Menu > **USB**: Mode Default (guest passthrough) / Alternative (guest stops, Y2 Linux presents the same iPod, its disk mounted whatever Disk Use says); **Connect now** | 12-20 | C | **in tree, host test PASS (`test-present.sh`):** top-level USB row shows the mode; page opens on Connect now, Mode, Connection type; `usb-connect-now` makes `podium-usbd` withdraw and re-offer the bridge (or forget an eject's wait-for-unplug) | on the player: Connect now after a Mac eject brings the drive back without a replug |
| A21 | Alternative mode updates the iTunesDB itself (a libgpod-style writer on the Y2) | 12-20 | C | **open:** Alternative presents the volume and identity (podium-msc, 12-12); nothing on the Y2 writes the database yet | a track copied in Alternative mode appears in the guest's Songs after it restarts |
| A22 | A normal read-write mount must not be taken for an iTunes Restore | 12-20 | C | **fixed in tree (rule removed):** a WRITE(10) to LBA 0 is the guest volume's own boot sector (the LUN is the data volume alone), written by every mount, Mac Erase and PC format; the rule cut those sessions and lost the write. Restores are still marked by FORMAT UNIT and Apple C6 0x94. Rig: FAT and HFS+ cycles pass with 0 restore marks (`docs/evidence/2026-12-20-usb-rig/hfs-and-fat-cycle-after.txt`) | an iTunes Restore on a real Mac still reaches the restore flow (not yet run) |
| A23 | Factory card: one 128 GB exFAT partition, then the Y2 onboards it (vPod space, first RepriseOS/Rockbox updates) | 12-20 | C | open; **needs the owner's go-ahead for the wipe** after a backup of `/media/sd/.vpod/rescue-20261211/`, the iTunesDB backups and the classic-view files | reformat → onboarding screens on camera → first sync |
| A24 | Charge state refresh within a second of plug/unplug, in the guest | 12-20 | C | **in tree (not mine, uncommitted):** the front end polls `/run/y2/power.json` every 1 s and the live cable overrides the charging letter; the runner raises a PMU cable edge (seen on the rig: `pmu edge out/in`) | camera: guest status bar bolt appears/disappears ≤ 2 s after plug/unplug |
| A26 | Complete reset: erase the microSD, reassign the space, onboard again; an onboarded card inserted before, during or after is adopted | 12-20 | C | **in tree:** `iridium-split factory` + S02 (committed `affe01e`, `test-split-factory` PASS); vPod Drive and Setup row **Erase microSD card** with two confirmations, onboarding adopts a swapped card between pages (conduit, uncommitted, compiles clean). Needs the owner's go-ahead to run on the real card | camera: erase → New microSD card → Set up → name → Wi-Fi; then swap in an onboarded card mid-flow → "Setup found" |
| A27 | vPod formattable from a Mac (HFS+) and a PC (FAT32) without breaking it; sync and RW transfers on both | 12-20 | C | **rig PASS for a volume erase:** the host erases the IPOD volume as HFS+ through the guest's USB disk, mounts, writes, ejects; after the guest's reboot and replug the file reads back. `podium-drive classic-view` now builds the Mac layout for an HFS+ volume (block 0 `ER`, `Apple_MDFW` + `Apple_HFS`, per the OS's disk probe `0x082B3AF0` and map reader `0x080BDA74`); the guest booted on that view presents the HFS+ volume and the host reads it (`hfs-view-boot.txt`). `test-drive-path` covers the view. **Open:** a whole-device erase (GUID/APM map inside the data partition) is refused, not normalised; Linux mounts HFS+ read-only by design, so YouTube Music ingest and the Alternative-mode writer need FAT32; Rockbox reads HFS+ only through its FAT view; nothing deployed to the player | Mac Disk Utility erase of IPOD → guest boots with the volume, Finder syncs, copy RW; same from Windows (FAT32) |
| A28 | Novice-first: set up like a 2007-2012 iPod, music, videos, games on camera | 12-20 | C+F | Quick Menu USB reduced to Connect now + Mode (frames in `docs/evidence/2026-12-20-usb-quick-menu/`); camera pass asked of Freebuff (comms 21:15Z) | a first-time run on camera end to end, every confusing step logged |
| A29 | Test first in a 32-bit ARM VM on this Mac, then confirm on the Y2 | 12-20 | C | **in place:** qemu user-mode ARM with `binfmt` in the colima VM (`/etc/binfmt.d/qemu-arm.conf`; Ubuntu skips it on arm64 hosts, and these cores have no 32-bit mode), so armhf binaries and `--platform linux/arm/v7` containers run. Pass shaped like the player (glibc armhf + BusyBox applets): see `firmware/.cache/armpass/`. Alpine/musl is not player-like: its regex stops at invalid UTF-8, so `grep FAT` misses real boot sectors there; the player is glibc + BusyBox 1.38 (`grep` matches binary) | every Iridium/USB change runs the ARM pass before a Y2 deploy |
| A25 | Keep Freebuff prompted with tasks throughout (computer use) | 12-20 | C | comms notes 20:50Z and 21:00Z; the Mac screen was locked, so no message was queued in its window | a queued message visible in Freebuff's window, and its reply in `comms/` |

## B. Display, performance, timing (F)

| # | Request | First asked | Lead | State | Closing check |
|---|---|---|---|---|---|
| B1 | 60 Hz pacing; GUI regression, heat | 12-11 | F | in progress (F 20:38 note); suspect user_debug=31 trap tax | `present:` ≤16.7 ms sustained, idle CPU and cpu-thermal flat |
| B2 | CFW Info / About / Legal / Extensions > Usage slow (**not the wheel**) | 12-20 | F | open | frame timing on each screen, before and after |
| B3 | Audio stutter while scrolling Legal | 12-20 | F | open | mic recording while scrolling, no gaps |
| B4 | Upscaling + enhancement on by default; toggles in Iridium > Advanced; same frame rate | 12-16 (M1/M2) | F | toggles live on the player (F, 20:38); **contrast 5% vs owner's 0.3**; 1.5x bilinear vs owner's 0.5 upscale; "pin sharp" not compared | A/B camera frames vs earlier screenshots, `present:` both ways |
| B5 | Video frames draw under the OSD | 12-20 | F | **fixed per F 20:38** (mount before decode), audio of movies unproven | camera + mic on a movie with sound |
| B6 | Voice Memos / stopwatch count 2 s per second | 12-20 | F | open | stopwatch vs Mac clock over 60 s |
| B7 | Photo slideshows: transitions with a full synced photo library | 12-20 | F (+C sync) | open | slideshow camera capture after A7 |
| B8 | Ken Burns pane, white backplane pop-in, Clocks pane | 12-12 | F | 12-15 fixes; re-shoot | camera frames of home ↔ settings |
| B9 | Iridium menu makeover at 240p from real osos/RepriseOS assets; /impeccable + /improve-animations | 12-16 (M6), 12-20 | F | open | rendered frames beside the guest's own screens |
| B10 | Games saturate 60 Hz | 12-20 | F | games "render great" (owner) | per-game present rate |
| B11 | New setups default to enhanced emulation | 12-20 | F | open | fresh flash → setting reads enhanced |

## C. Power, input, audio (F unless noted)

| # | Request | First asked | Lead | State | Closing check |
|---|---|---|---|---|---|
| C1 | Battery accuracy at 80–98 %; fast charge-state updates; keep Charged / Connect to Power | 12-11, 12-20 | F | 12-16 model; accuracy open; **charge state blocked today by A1's sim file** | guest % vs host % across 80–100 |
| C2 | Charging status on a wall charger too | 12-12 | F | open | charger → guest charging icon |
| C3 | Hold: wheel touch doesn't wake the backlight; power wakes, or toggles hold when lit | 12-20 | F | open | hand test by the owner |
| C4 | Inline (Mikey) volume under hold, as the real iPod does (confirm first) | 12-20 | F | open | source for the real behaviour + test |
| C5 | Cover Flow double-back goes Home | 12-20 | F | open | Menu in Cover Flow closes the cover only |
| C6 | Fine volume near 100 % | 12-12, 12-20 | F | wheel is good; **do not change the wheel decoder**: look at the volume curve | owner's hand test |
| C7 | Working mic driver, Voice Memos records | 12-20 | F | open | recording plays back the Mac's test tone |
| C8 | Piezo clicker ≈30 % of speaker volume, speaker only, honours firmware settings | 12-12 | F | done 12-12/13; re-verify | mic level check |
| C9 | Wi-Fi/BT auto-sleep (BT off after 2 min unpaired, audio idle 5 min), timers in Iridium/Rockbox/RepriseOS, BT default Off | 12-20 | F | open | timers fire; settings in all three UIs |
| C10 | Guest memory > 64 MB; relax library limits (target 1 M tracks) | 12-16 (M5), 12-20 | F | open | REA evidence of the limit + large-library boot |
| C11 | FM radio via a simulated iPod Radio Remote (iAP); study Podbox | 12-12 | F | radio tuner path exists (12-12) | guest Radio menu tunes the Y2 tuner |

## D. Firmware coverage, extensions, distribution

| # | Request | First asked | Lead | State | Closing check |
|---|---|---|---|---|---|
| D1 | Test every use case on every current firmware (RepriseOS latest, osos 2.0.5, Rockbox 6G, Video retail + Rockbox 5G, Podbox, Rockpod) | 12-12 | C+F | partial | regression matrix rows per firmware |
| D2 | Firmware-agnostic runner; patches/extensions only for performance | 12-11 | all | rule in SKILL.md | review per change |
| D3 | YouTube Music: downloads to Music/YTMusic from Iridium and the plugins, then ingested (Folder Sync unmodified) | 12-12, 12-20 | C (after A6) | extension shipped 12-12 | download → Folder Sync → plays |
| D4 | Wi-Fi/BT control from RepriseOS extensions and Rockbox plugins | 12-12 | F | extension shipped 12-12 | toggle from guest menus |
| D5 | Decrypted click-wheel games: auto-replace synced encrypted ones; Get Games over Wi-Fi | 12-12 | F | Get Games live 12-18 | sync an encrypted game → plays |
| D6 | First flash from a zip + new microSD → guided onboarding; OTA RepriseOS/Rockbox updates | 12-12, 12-20 | C | partial (vPod Setup 12-15) | fresh flash end to end |
| D7 | osos 2.0.5 bundled for self-heal; RepriseOS installer/updater extension | 12-12 | C | open | self-heal from a corrupted body |
| D8 | Portability: arm64, x86, x86-64 | 12-12 | — | host build runs on aarch64 VM (rig) | build matrix |
| D9 | Public GitHub kept current | 12-12 | owner | **origin diverged: ahead 142, behind 127** | owner decides merge vs force |
| D10 | Proof email per visible milestone | 12-14 | all | rule exists | `tools/proof-mail` per milestone |
