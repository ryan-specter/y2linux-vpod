# Onboarding: one flow on every platform

Status: 2027-01-01, revision 2. Owner requirements: 2026-12-31 11:02Z
(onboarding for vPod drives and names must be consistent across all platforms
— desktop, mobile/tablet, and the Y2/Y1 players — with Wi-Fi and Bluetooth
onboarding only on player hardware, never on computers) and 2027-01-01 (the
selected folder/drive itself is the vPod drive, with metadata in
`<location>/.vpod-store` inside it).

This page is the spec the hosts align to. The storage contract it sits on is
`docs/STORAGE-UNIFIED.md` (one choice, one drive, `.vpod-store` metadata,
nothing erased outside the chosen drive; legacy `.vpod-store/drive` stores
keep working); drive-loss notices follow `docs/GUEST-RESTART-NOTICES.md`.

## 1. The steps, in order, on every host

1. **Welcome.** One screen/pane that names the device ("vPod") and says, in
   one line, what is about to happen. No accounts, no jargon, no scroll.
2. **Drive choice.** Where vPod keeps its drive: the app's own folder, a
   picked folder, or a whole microSD card. The chosen folder/card becomes the
   iPod drive and vPod's bookkeeping lives in `.vpod-store` inside it; existing
   `.vpod-store/drive` locations keep working. Ask for a dedicated folder or
   card, **not the user's Music library folder**; additions come from Imports
   or Wi-Fi sync (planned). Same wording on every platform (§3). vPod never
   erases the chosen place; a fresh start is only an explicit, second-confirmed
   choice (STORAGE-UNIFIED §2 rows 2–4). On Y2, drive setup (split, folder or
   whole card) stays in onboarding, including for single-firmware RepriseOS /
   Rockbox and Y2Reborn app targets.
3. **Firmware choice.** What the guest boots: **iPod Classic** is the
   default and preselected; Rockbox forks (Rockbox, PodBox, RockPod) are
   secondary rows. The choice is remembered (`vpod.guestSystem` and each
   host's saved setting) and later changes are ordinary settings, announced
   like a firmware update per the restart-notice contract. Store builds keep
   the store flavour's rules (no proprietary firmware bundled).
4. **Hardware extras.** Only what the hardware has: **Wi-Fi and Bluetooth
   onboarding exist only on Y2/Y1 player builds.** Computers and phone/tablet
   hosts never show network onboarding; network services there are provided
   by the host app (Get More, Update RepriseOS and similar interfaces live in
   the host, not in the guest).

Every host may style the steps to its platform (macOS sheets, Android
dialogs, iOS alerts, Linux/Alpine/Windows menu rows and cards), but the
order, the questions and the words are the ones in §3.

## 2. Drive loss: eject, unplug, delete — the same everywhere

When the place that held the drive disappears while vPod is set up for it —
the card was ejected, the USB stick unplugged, the folder moved or deleted —
vPod must **fail soft**:

1. **The guest stops cleanly.** The runner is stopped the normal way (sync
   what can still be synced; never force-kill into a half-write), using the
   restart-notice contract: a `drive-removed` notice with effect `stop`, type
   `notify` — the removal is not something the user asked vPod to do, so
   there is no gate, just the announcement before and after.
2. **One plain sentence names the place.** "The folder or card that held
   vPod's library is gone — it was ejected, unplugged, moved, or deleted."
   No crash, no error dialog with a path only, no silent fallback that hides
   the library behind an empty default without saying so.
3. **Re-onboarding is offered, in the same steps as §1** starting at drive
   choice: pick the folder/card again, or use vPod's own folder. Nothing is
   erased; a re-picked place is claimed through the normal store contract,
   and a fresh start is only the explicit keep-or-fresh question.
4. **The guest boots on the remembered firmware** — the §1 firmware choice
   survives a drive loss; nothing about removal resets it (iPod Classic /
   RepriseOS is the default for a brand-new setup).

## 3. The shared copy

One wording per moment, per platform voice (sentence case on Windows/Android,
plain cards on Linux, iOS alert style):

| Moment | Title | Body | Buttons |
| --- | --- | --- | --- |
| Welcome | "Welcome to vPod" | "vPod is an iPod Classic you keep your music on. First, choose where its drive lives." | Continue |
| Drive choice | "Where should vPod keep its drive?" | (STORAGE-UNIFIED §2 first-run row, unchanged) | Use vPod's Folder / Choose Folder or microSD… / Not Now |
| Keep or fresh | "Keep what's on this drive?" | (unchanged) | Keep Everything / Start Fresh… |
| Firmware | "Choose your firmware" | "iPod Classic is the classic experience, with click-wheel games. Rockbox forks are open-source alternatives. You can change this any time in Settings." | iPod Classic (default) / a fork row / Continue |
| Drive gone (notice) | — | "vPod's drive folder is gone — it was ejected, unplugged, moved, or deleted. vPod stopped cleanly." | — |
| Drive gone (recovery) | "Set up vPod's drive again" | "Nothing outside vPod's store was touched. Pick the folder or card again, or set up vPod's own folder." | Set Up Again… / Use vPod's Folder / Not Now |

The firmware row's fork names stay product names (Rockbox, PodBox, RockPod);
the default row is "iPod Classic" everywhere — never "RepriseOS" and never a
stock-OS label (owner 11:02Z naming rule).

## 4. Parity audit, 2026-12-31

| Platform | Welcome | Drive choice | Keep/fresh | Firmware step | Drive-loss recovery | State |
| --- | --- | --- | --- | --- | --- | --- |
| macOS (`vpod-port/platform/macos`) | first-run sheet opens straight at drive choice; welcome line folded into the drive sheet | sheet + picker | sheet + Drive popover | System popover (not part of onboarding yet) | startup check + 2 s vanish watcher, clean stop via `drive-removed` notices, recovery sheet (re-pick / default / not now), boot-failure on an unreadable store gets the same sheet | verified: test-drive-recovery.sh + live force-eject with capture |
| Windows (`wt-windows`) | — | Storage Location… dialog | Start-fresh confirm | System menu rows | missing-location dialog at boot + 2 s watcher that stops the guest and offers the same dialog mid-run | built (cross-compiled), not verified on a PC |
| Linux / Alpine ARMv7 | Quick Menu STORAGE row (card/menu) | row cycles app folder → mounts → chooser | no erase path | row | STORAGE row shows NOT FOUND when the saved claim fails (re-judged every boot), fallback explained on stderr, 2 s watcher stops the guest with a bounded stop and the spec's two lines | test-storage.sh 2e/2f pass on both worktrees; self-tests pass |
| Android (`wt-android`) | first-run dialog | Pick a folder or card… (SAF) | keep-or-fresh question | system rows | claim-reason classifier (OK/MISSING/FOREIGN/OTHER); a saved-missing place queues the re-pick dialog on next boot (boot continues on the app folder) | DriveSetupTest passes incl. classifier; not run on a device |
| iOS (`wt-ios`) | first-run alert | sandbox Documents/Drive | keep-or-fresh alert | system rows | drive deleted in Files: recreated + one alert at launch (never on a fresh install); deleted mid-run: guest stopped the normal way, folder recreated, one alert | test-storage.sh passes the delete/recreate sequence; not run in a simulator |
| Y2 / Y1 (Iridium, Alpine host, single-firmware RepriseOS/Rockbox and Y2Reborn apps) | first-boot card setup | whole-card split, folder or card; chosen place is the drive with `.vpod-store` metadata | explicit erase pages | firmware page | — | shipped on Iridium; Y2Reborn single-firmware apps are a priority alongside Iridium |
| Wi-Fi / Bluetooth steps | — | — | — | — | Y2/Y1 onboarding only | per §1 step 4; never on computers |

## 5. Not verified, and next

- The macOS recovery sheet and vanish watcher are verified by
  `platform/macos/test-drive-recovery.sh` and a live force-eject of a real
  sparse volume (clean stop within ~5 s, sheet captured in the VPOD-30
  renders); nobody has clicked the sheet by hand yet.
- Windows is cross-compiled clean (`-Wall -Wextra -Werror`) but has not run
  on a PC; its dialog copy and timer path are compile-verified only.
- Android flows have not run on a device; iOS has not run in a simulator
  (the iPhone 11 simulator is too slow on this Mac, per the crew rules).
- Android mid-run removal (a StorageManager eject listener) is a handoff
  item: today Android recovers at the next boot, not mid-run.
- The Y2/Y1 Wi-Fi/BT onboarding steps are named here but owned by the
  Iridium lanes; this page only pins where they are allowed to appear.
