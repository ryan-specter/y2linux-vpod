# The storage model: one choice, one drive, nothing erased

Status: 2027-01-01, revision 2. Owner requirements: 2026-12-30 21:42Z (the
user picks a microSD card or folder on any filesystem, the guest uses it
without erasing anything, and a fresh start is only asked during onboarding or
explicitly from settings) and 2027-01-01 (the selected folder/drive itself is
the vPod drive, with metadata in `<location>/.vpod-store` inside it).

This page extends `docs/STORAGE.md` (the card and its split) and restates the
shared contract written in `firmware/runner/vpod-store.h` (`store_claim`,
`store_scan`) and `firmware/poc/podium-library.c` (`--store`). The macOS helper
(`vpod-drive-ctl`), the Y2Reborn SDK launcher, and the Android and iOS hosts
share it. Older `<location>/.vpod-store/drive` installs stay supported.

Revision 3 adds two owner requirements of 2026-12-31 11:58Z: a volume root is
never erased or reset (§1.1), and Add To Library exists on every front-end
(§6). The macOS implementation of both is built and shell-verified; the other
hosts follow the same rule and wording (handoff notes in §6.4).

## 1. The one model

The user chooses where vPod keeps its drive, once, in ordinary words:

1. **The place is theirs.** A whole microSD card, a folder on it, a USB stick,
   or any folder on any volume — `C:\`, the home folder. Pick a **dedicated**
   folder or a card; do not choose your Music library folder as the vPod
   drive. vPod never reformats the chosen place and never renames anything
   outside its metadata folder.
2. **The chosen location is the iPod drive.** vPod keeps its bookkeeping in
   one folder it made inside the location:

```
<location>/                              the iPod volume (iPod_Control/, Music/, ...)
<location>/.vpod-store/vpod-owned        marker, first line "vpod-store 1"
<location>/.vpod-store/library.manifest  written by podium-library
```

   The guest sees the drive's files (`iPod_Control/`, `Music/`, `Import/`, and
   so on) at their real paths; `.vpod-store` is host metadata and is not shown
   in the guest. A `.vpod-store` that vPod did not make, or a link standing in
   its place, is refused with a sentence; a host without `podium-library`
   performs the same three steps itself (macOS `ensure_store_layout`, Android
   `DriveSetup.claimStore`).
3. **Legacy nested stores keep working.** A location with
   `<location>/.vpod-store/drive/` made by an earlier build is detected through
   the same marker and keeps using that nested drive. Files outside
   `.vpod-store` in a legacy store are read-only media, and guest writes there
   are kept as a copy inside `drive` (the store-aware `vdisk.c`). New stores do
   not create a nested `drive`; the chosen folder is the drive. Symlinks are
   refused either way.
4. **A fresh start is only ever an explicit choice.** Onboarding asks it once
   ("Keep what's on this drive?"); settings offer it afterwards (macOS Drive
   popover, Android Controls, iOS Storage menu), always behind a second
   destructive confirmation. Starting fresh empties only vPod's own drive (the
   chosen folder's iPod contents, or the legacy `.vpod-store/drive` plus its
   manifest). It never touches anything outside the chosen drive, and a mounted
   volume root is refused as a fresh-start target.
5. **App-owned folders keep working.** A folder the app created for itself
   (macOS Application Support, Linux `~/.local/share/vpod/drive`, Windows
   `%USERPROFILE%\Music\vPod`, Android app storage, iOS `Documents/Drive`) may
   stay the drive itself with its bookkeeping in `.vpod-store`.
6. **iOS keeps everything in the app sandbox.** Its Documents/Drive is the
   platform's answer to "where should the drive live"; the shared store
   contract, metadata layout and fresh-start wording are identical otherwise.

### 1.1 A volume root is never erased (owner 2026-12-31 11:58Z)

Erase/Reset (Start Fresh and every equivalent) applies **only** to vPod's own
place: the app-owned drive folder, a chosen drive folder's own files, or a
legacy marked `.vpod-store/drive`. Where vPod is the device's main interface
(vPod on Iridium on Y1/Y2 hardware) the card-format authority stays as shipped;
the Reborn APP variant is not a main interface and gets the general-platform
protections.

- **A drive root can never be a fresh-start target.** When the erase target
  resolves to the root of a mounted volume, vPod refuses with a sentence that
  names the rule and points at a vPod folder ("Make One for Me"). macOS
  enforces this in `vpod-drive-ctl fresh` (a st_dev mount-boundary check, so a
  nested mounted volume inside a store is refused too) and again in the Drive
  popover, which disables Start Fresh and says why.
- **Erasing folder contents is allowed, with the stakes spelled out.** The
  double confirmation keeps its copy, and when the chosen place is the host's
  own Music library the confirmation adds the exact sentence:
  "This folder is your Mac's Music library — vPod will delete what it placed
  there and reset its database, not your files." (per-platform voice in each
  host's strings file).
- **Steering copy.** Wherever a drive place is surfaced, the recommendation is
  vPod's own folder (Application Support on macOS, the app's own folder on
  Windows), and a whole external volume earns one more line: vPod keeps its
  files in a `.vpod-store` folder there and never erases the card or device.
  A real iPod Classic chosen as the drive is the case to steer away from.

## 2. The shared wording

One shape, so every platform teaches the same idea:

| Moment | Title | Body | Buttons |
| --- | --- | --- | --- |
| Picking a location | — | "This folder becomes the iPod's drive. vPod keeps its bookkeeping in a `.vpod-store` folder inside it. Pick a dedicated folder or card — not your Music library." | Use This Location (open panel) |
| Onboarding, first run | "Where should vPod keep its drive?" | "Use vPod's folder, or pick a dedicated folder or microSD card. The folder you pick becomes the iPod drive; vPod keeps its own files in a `.vpod-store` folder inside it. Existing `.vpod-store/drive` locations keep working. Do not pick your Music library." | Use vPod's Folder / Choose Folder or microSD… / Not Now |
| Onboarding, content exists | "Keep what's on this drive?" | "Everything stays as it is — recommended. Start fresh only when you want an empty drive: that erases only vPod's own drive files, never anything outside the drive folder." | Keep Everything (default) / Start Fresh… (destructive) |
| Fresh-start confirmation | "Start fresh from an empty drive?" | "The iPod drive's files are erased: the music, videos, photos, extensions and settings in this drive. vPod's bookkeeping in `.vpod-store` is reset; nothing outside this drive is touched." | Erase vPod's Drive Files (destructive) / Keep Everything |

## 3. Parity audit, 2026-12-31 / 2027-01-01

How the drive is chosen today, per platform. "Picker" means the user can
choose a microSD card or a folder on it in the app. The root-as-drive layout
is the target for every host; legacy `.vpod-store/drive` stores are accepted.

| Platform | Drive today | Picker | Preserves content | Onboarding question | State |
| --- | --- | --- | --- | --- | --- |
| macOS (`vpod-port/platform/macos`) | App-owned folder `~/Library/Application Support/vPod/Drive`; legacy image via `VPOD_DRIVE_MODE=image`/`VPOD_DISK`; chosen location's marked store | Yes — Drive & Folder Sync and the onboarding sheet open any mounted volume, SD cards included | Yes — store contract; `test-drive-safety.sh` proves foreign bytes survive guest writes, deletes, renames and re-indexing | First-run sheet: location, then keep-or-fresh, then confirm; Drive popover Start Fresh… afterwards | Shared root-drive + legacy contract updated 2027-01-01; host adapter follows it. UI run and captures pending disk space |
| Windows (`wt-windows`) | App-owned folder `%USERPROFILE%\Music\vPod` (`VPOD_FOLDER`); legacy `disk.img` | Env/settings only; no in-app picker yet | Yes, folder drive writes only inside the drive; store contract to apply | None yet | VPOD-22's lane (store + picker + onboarding) |
| Linux (`wt-linux`) | App-owned folder `~/.local/share/vpod/drive` (`VPOD_FOLDER`, `--folder`); legacy image | Env/CLI only; no in-app picker yet | Yes; README warns to keep a dedicated folder; store contract to apply | None yet | VPOD-22's lane |
| Alpine ARMv7 | Same Linux model | Same | Same | Same | VPOD-22's lane |
| Android (`wt-android`) | App-owned folder chain: shared `/vPod` (all-files access) → app-external → app-internal; a picked folder or card is the drive with `.vpod-store` metadata; legacy nested store accepted | First-run dialog "Pick a folder or card…" (SAF tree → real path under all-files access) and Controls → vPod Drive | Yes — `DriveSetup` never replaces foreign files; only vPod metadata lives in `.vpod-store`, drive content is the chosen folder | First-run dialog (all-files / app folder / pick) + once-only keep-or-fresh before the first start; Controls menu Start Fresh… | Built; device/emulator not run; root-drive contract sync pending |
| iOS (`wt-ios`) | Sandbox `Documents/Drive` with `.vpod-store` metadata, visible in Files | Sandbox is the location (contract: iOS keeps everything in the app sandbox) | Yes — seeds only missing files; imports staged until the guest stops | First-run alert: keep-or-fresh when content exists; Controls → Storage → Start Fresh… | Built; simulator/device not run (no Xcode) |
| Y2Linux / Y2Reborn SDK (`wt-y2reborn-sdk`) | `--drive-scope sd-root` (default when `/media/sd` exists) / folder / image; selected folder is the drive, metadata in `<loc>/.vpod-store`; legacy `.vpod-store/drive` accepted | Yes — launcher flag and app manifests; drive setup in onboarding | Yes — `non_destructive_host_files: true`; `keep.txt` test | Setup-time drive-scope offer; fresh start = the explicit erase-and-split path on the card | Antigravity's lane (built, not verified on hardware) |
| Iridium on the Y2 | Whole-card split: Y2Linux FAT32 + the iPod drive partition (`docs/STORAGE.md`); first boot "vPod Drive → Set up microSD card" shows the split and formats | Yes — split slider (10–90 %) in Settings → Storage; store contract adds whole-card / folder / erase choices on a card without an iPod drive | Split moves files, never erases; the two erases ask for consent on the panel and need `--yes` on the command line | The first-boot setup IS the onboarding; the erase choices are explicit | Shipped on the player; store-aware setup per Grok's contract |

## 4. Filesystem honesty

The store is plain files, so the chosen place may be on **any filesystem** —
exFAT, NTFS, FAT32, ext4, APFS. The guest's volume is the runner's virtual
FAT32 rendered from the folder (`vdisk`), not the host filesystem, so the
host filesystem's limits become these, and only these:

- **No symlinks inside the drive.** The helpers refuse them so indexing and
  write-back cannot escape the drive (macOS `ensure_store_layout`, Android
  `isLink`, the scan's `lstat`-only walk).
- **FAT32 and exFAT hold 2-second file-time ties and case-insensitive
  names.** `vdisk` writes lower-case endings (`.MP3` → `.mp3`) because the
  guest's index keeps 0:00 tracks otherwise, and covers/stamp checks can fail
  on 2-second mtime ties (measured on a vfat loop and Android 14 /sdcard,
  journal 2026-12-30 12:23Z).
- **FAT32 caps a file at 4 GiB.** The store-aware `vdisk` keeps a larger file
  off the volume and says so rather than clamping it.
- **Names must survive FAT and the iTunesDB.** The scan skips names with
  `:` `\` `/` `*` `?` `"` `<` `>` `|`, control characters, and leading dots.
- **The scan stays on one filesystem, follows no links, and stops at its
  bounds** (50,000 entries, 8 levels, 20,000 media files) so choosing `C:\`
  or a whole card costs a known amount. `.vpod-store` itself is metadata and
  is skipped from the guest scan.
- **NTFS on Windows and ext4 on Linux/Android-app-private storage need no
  special case** — the same rules above are all that applies.
- **iOS is APFS in the sandbox; the Y2 card's shared side is FAT32 (label
  `Y2`)** — the store there obeys the same name and size rules.

## 5. Native libraries, real iPods, and what is not verified

- **Native iTunes-synced libraries are adopted.** A drive already synced by
  iTunes, Finder, Apple Devices or libgpod keeps its own `iTunesDB`,
  `ArtworkDB`/`.ithmb` covers, `SysInfo` and play counts. Later imports merge
  into the native database and are signed with the drive's FireWire GUID, and
  artwork is served on every ingest path (commit `4ebf789c`,
  `firmware/poc/tests/test-native-library.sh`).
- **A real iPod Classic in disk mode** can be selected as the drive; vPod then
  uses that disk directly so guest changes land on the iPod's own disk. Never
  write to a real iPod during tests; use synthetic drives.
- **Folder Sync is a default RepriseOS extension** in every guest again, so
  MP3s in the selected vPod folder can be synced from the guest. Host guidance:
  prefer `Import` folders or Wi-Fi sync (the iTunes Wi-Fi sync broker is a
  plan, `docs/plan/22-itunes-wifi-sync.md`, not shipped yet); do not choose a
  Music library folder as the vPod drive.
- macOS: the rebuilt app with the onboarding sheets and Drive popover has not
  run yet; the `fresh` verb and preservation rules are verified by
  `test-drive-safety.sh`.
- Android: nothing has run on a device or emulator; `test-drive-setup.sh`
  (computer) covers store claim, refusal, content and fresh-start logic.
- iOS: `test-storage.sh` (computer) covers content detection and fresh;
  nothing has run in the simulator (Xcode is not installed; do not boot iOS
  simulators on this Mac).
- Windows, Linux, Alpine and the Y2Linux/Y2Reborn host UI: shared store
  contract and host wording are being synced; on-device/VM runs are not done.

## 6. Add To Library (owner 2026-12-31 11:58Z)

Every front-end can import music from outside the vPod drive by copying it in
the way iPod/iTunes expects it placed, and every drive picker offers
"Make One for Me" (a new dedicated folder — "vPod Music" in Documents, or the
host's equivalent) so nobody has to pick a system folder.

### 6.1 The shared flow

1. Pick files or folders (or a USB-transfer drop on phones/tablets).
2. Copy — never move — each media file into the drive the iTunes way:
   `iPod_Control/Music/F<bucket>/VP<hash>.<ext>` (the F00..F49 layout
   `podium-library` writes), lower-case ending included.
3. Rebuild or merge the signed iTunesDB with the guest stopped, under the
   restart-notice contract (`docs/GUEST-RESTART-NOTICES.md`, kind
   `library-sync`: announce before, "Library synced — vPod restarted." after).
4. **Artwork travels with the import** (owner 2026-12-31 16:40Z): a cover
   inside the song (ID3 `APIC`/`PIC`, MP4 `covr`) is extracted and written to
   `iPod_Control/Artwork` so Cover Flow and album covers keep working. The
   artwork database is **append-only**: existing pictures keep their ids and
   bytes, song records that already carry artwork are left alone, and a
   damaged or foreign-format ArtworkDB is never rewritten. `podium-library`
   does this on every ingest path;
   `firmware/poc/tests/test-library-covers.sh` proves a computer-written
   library's records and pictures stay byte-identical.
5. The originals stay where the user picked them.

### 6.2 Where it lives per platform

| Platform | Entry point | State |
| --- | --- | --- |
| macOS | Device menu "Add To Library…" (⌘L) + Drive popover button; files/folders panel; `vpod-drive-ctl sync --filelist` underneath | Built 2026-12-31/2027-01-01; shell-verified (test-drive-safety.sh Add To Library section); UI captures pending |
| Windows | Settings row + file picker, `Make One for Me` in the drive picker; same `podium-library` conventions | Handoff (VPOD-22's lane holds the Windows picker) |
| Linux / Alpine | Host menu row + `--add` file list on the library helper; `Make One for Me` in the storage menu | Handoff |
| Android | SAF import (files/folders → staged copy → `DriveSetup.applyImports` moves them into the drive's Music folder), row in the Controls menu; the imported folder path is the drive folder, visible via the host's USB sharing | Import flow exists (built); a labelled "Add To Library" entry + artwork verify = handoff |
| iOS | Files-app import into the sandbox drive (imports staged until the guest stops); the Documents/Drive path is user-visible in Files | Import flow exists (built, not run); a labelled entry = handoff |
| Y2 / Iridium (device main interface) | Add To Library in Iridium's menus reads from the card and copies into the iPod drive; only the microSD or a folder within it may be selected | Documented row; Iridium menu work is the device lane's |
| Y2Reborn SDK / Reborn APP variant | Same general-platform flow; the launcher's `--import-media` path; the APP variant is NOT a main interface, so it gets the §1.1 protections | Documented row |

### 6.3 Show the vPod folder (owner 2026-12-31 15:33Z)

Wherever the vPod folder is surfaced, a "Show vPod folder in Finder / Explorer
/ file manager" affordance opens it (macOS Drive popover: "Show vPod Folder").
The recommendation copy points at vPod's own folder by default and at a
dedicated folder over a real iPod's disk.

### 6.4 Handoff notes for the mobile and desktop hosts

- The exact strings to reuse live in the macOS pass (`RestartNotice.swift`
  copy stays in its table; the Add To Library picker message is "vPod copies
  the songs into iPod_Control/Music the iTunes way and rebuilds the
  library."; the done line is the `library-sync` done notice).
- Android/iOS: keep imports staged while the guest runs and apply them with
  the guest stopped (both hosts already do), then fire the `library-sync`
  notices. Verify artwork reaches the guest once the store-aware runner sync
  lands on those branches (§5).
- Windows/Linux: the fresh-start verb does not exist there by design (erase
  is an explicit setup choice); when a picker lands, keep §1.1's root guard
  in the same change.
