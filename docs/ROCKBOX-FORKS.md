# Rockbox fork folders: identity, backups, real-iPod drives

vPod's Rockbox guests share one drive with the music library while keeping each
build's own `.rockbox` folder (program, codecs, themes, `config.cfg`, databases).
This is the storage model beside `docs/STORAGE.md` and `docs/STORAGE-UNIFIED.md`.
The macOS host implements it in `platform/macos/vpod-drive-ctl`; the shared
runner (`firmware/runner/rb_root.c`) already does the guest-side mapping on every
target.

## One folder per build

| Fork | Label | Folder on the drive | `ROCKBOX_ROOT` |
| --- | --- | --- | --- |
| stock Rockbox 6G (and any generic/custom build) | Rockbox 6G | `/.rockbox` | unset |
| PodBox | PodBox | `/.rockbox-podbox` | `.rockbox-podbox` |
| RockPod | RockPod | `/.rockbox-rockpod` | `.rockbox-rockpod` |

The guest always sees its build's folder as `/.rockbox`: when `ROCKBOX_ROOT`
names `/.rockbox-<id>`, the runner exchanges the two root-directory entries on
guest reads and undoes the exchange on writes (`firmware/runner/rb_root.c`), so
the disk itself never changes and music/photos stay shared. This works on real
FAT32 images and on the folder drive (`VDISK`), verified by `test-rbroot-guest`
and by the runner boot check in `test-rockbox-forks.sh`.

`/.rockbox` must exist beside a fork folder: the runner refuses to start a
named fork when either folder is missing (exit code `78`) rather than booting
one build on another build's settings.

## Fork identity (fingerprints)

`rockbox_fingerprint()` reads the folder's own files; nothing is guessed from
the app's selector.

- **PodBox** — `rockbox.ipod` contains the string `PodBox`; or `default-config.cfg`,
  `themes/scrim.cfg`, `themes/iclassic_square*.cfg` or `wps/scrim.wps` exist.
  Shipped PodBox reports `Version: -261219` in `rockbox-info.txt`.
- **RockPod** — `themes/Themify_2.cfg` or `rocks/h264_poc.rock` exists. Shipped
  RockPod reports `Version: 0a3446e729-260801` (git hash + build date).
- **Stock Rockbox 6G** — `rockbox-info.txt` `Version: 4.x` (shipped 4.0).
- **Generic fallback** — anything else with `rockbox.ipod` (for example a ZIP
  installed from Settings → Developer) is treated as generic Rockbox and boots
  the `.rockbox` variant.

`vpod-drive-ctl rockbox-status DISK` prints the detected fork, version,
evidence, every fork folder present, the backups, and the real-iPod flag as
JSON. `vpod-drive-ctl info DISK` includes the same block under `rockbox`.

## Lifecycle on a vPod folder drive

`prepare-guest rockbox|podbox|rockpod DISK` settles the drive before boot:

1. **Visible `.rockbox` belongs to another fork** — the folder is renamed to its
   own name (`.rockbox` PodBox → `.rockbox-podbox`; a rename, no copy), keeping
   its settings with it. If a folder already has that name it is kept under a
   `.old` name rather than replaced. Then the requested build's folder is
   established.
2. **Requested fork folder missing** — restored from its backup (copy; APFS
   `cp -cR` clone when on the same volume, plain recursive copy otherwise),
   else installed from the cached template ZIP (`locate_rockbox_zip`). A fresh
   folder is copied whole; an existing folder keeps the owner's files
   (`config.cfg`, playlists, themes) and only receives template files.
3. **Establish on demand** — if the drive has no `.rockbox` at all, stock
   `/.rockbox` is restored or installed beside the fork folder, so choosing
   PodBox/RockPod on a fresh drive boots instead of failing with exit `78`. When
   no stock copy is available at all (offline, no backup, no cached ZIP), the
   fork's folder is moved to `/.rockbox` and booted directly without mapping.
4. **Backups** — every fork folder on the drive is copied into vPod's data
   folder after the boot is settled (and outgoing edits are therefore saved when
   the user switches forks):

   ```
   ~/Library/Application Support/vPod/rockbox/<fork>/.rockbox   the fork's folder
   ~/Library/Application Support/vPod/rockbox/<fork>/backup.json  signature, source, version
   ```

   A backup is skipped when the folder's file signature (relative path, size,
   mtime) is unchanged since the last copy. Restoring keeps the backup in place.
   `Start Fresh` empties vPod's own drive files but never these backups, so a
   fork's settings come back after a fresh drive.
5. **Body** — the build's own `rockbox.ipod` from the folder that boots is
   staged at `DATA_DIR/fw/<fork>/rockbox.ipod` and handed to the runner, so the
   binary always matches the codecs/themes/settings in its folder.
6. **Result** — `prepare-guest` returns `system`, `fork`, `label`, `body`,
   `env` (`ROCKBOX_ROOT` when mapped), `detected`, `moved`, `restored`,
   `installed`, `backup`, `real_ipod`. The Mac app adopts `system` as the active
   guest when the drive's detected fork differs (for example PodBox on an iPod).

`update rockbox|podbox|rockpod` and `install-zip` go through the same identity:
an update backs the folder up first and merges the template; a PodBox/RockPod
ZIP lands in that fork's folder; a generic/custom ZIP lands in `/.rockbox`
(moving a known fork's visible `.rockbox` aside first). Online downloads stay
off in store builds; restore-from-backup still works there.

Legacy FAT32 image drives (`vpod-drive.img`) get the same fork folders,
`ROCKBOX_ROOT` and backups (via mtools); folder swaps are renames only on folder
drives.

## A real iPod Classic as the vPod drive

vPod never writes to an iPod's own files. Two shapes are detected
(`real_ipod_kind`):

- **Chosen location is an iPod volume** (`LOCATION/.vpod-store/drive` where
  `LOCATION` has `iPod_Control/Device/SysInfo`/`SysInfoExtended`, or an iPod
  layout on a mounted volume). The store contract keeps vPod's writes inside
  `.vpod-store`; the iPod's `/.rockbox` at the volume root is only read.
- **The drive path is the iPod volume root itself** (iPod identity files at the
  root, no vPod folder-drive marker, not the app's own Drive). No `init`, no
  marker, no folder is written; `VDISK_READONLY=1` keeps guest writes in the
  runner's overlay.

When the iPod's `/.rockbox` holds a bootable Rockbox, its fork is detected and
**drives which variant boots**:

- `prepare-guest rockbox` (or the detected fork) **adopts** the iPod's
  `.rockbox` into vPod's store drive under that fork's folder (a copy, read-only
  from the iPod) and uses the iPod's own `rockbox.ipod` as the body. The guest
  shows the same themes, `config.cfg`, WPS, plugins and databases as on the iPod.
  Choosing `rockbox` on a PodBox iPod boots PodBox; the app switches its active
  guest to PodBox and says so.
- Picking another specific fork (for example RockPod on a PodBox iPod) uses that
  fork's own folder in the store drive; the iPod's `.rockbox` stays untouched.
  The app warns first: *"This drive is an iPod Classic. Changing the Rockbox
  build or fork in the emulator may replace Rockbox settings or files on the
  iPod. For a separate setup, give vPod its own folder — Application Support is
  the recommended default location."* (`RockboxForkGuard.forkSwitchWarning`,
  shown by the System popover on a fork pick or Rockbox update; its **Show vPod
  Folder** button reuses the Drive & Folder Sync reveal affordance).
- The iPod's `.rockbox` is also backed up into `DATA_DIR/rockbox/<fork>/`.
- An iPod with no Rockbox refuses `prepare-guest rockbox` with a clear message
  and writes nothing.

Recommended home stays vPod's own folder — `~/Library/Application Support/vPod`
on macOS (the default), the app's own folder on Windows — so a real iPod can be
attached for USB sync without its Rockbox setup being the emulator's drive.

## Boot path and exit codes (macOS host)

- Before launching the runner, `RunnerBridge.start()` checks the drive path; a
  stored location on a volume that is gone reports *"Drive folder not found:
  … — connect the volume or choose a location in Drive & Folder Sync"* instead
  of spawning a runner that exits `1`.
- `RunnerBridge.explainExit(_:)` reads the tail of the runner log and explains
  known exits: `78` → Rockbox fork folder missing on the drive; `1` with
  `runner: cannot build the disk from …` → drive folder unavailable; otherwise
  the last `runner:`/`rockbox root:`/`vdisk:` line.
- `75` still restarts the guest (firmware-requested restart).

## Other platforms

The guest-side mapping is the shared runner's (`rb_root.c`), so the fork-folder
layout and `ROCKBOX_ROOT` work on every target that boots Rockbox. Host-side
fork lifecycle (fingerprint, backups in the app data folder, establish on
demand, rename swap, real-iPod adoption/warning) is implemented for macOS in
`platform/macos/vpod-drive-ctl` + `Sources/VpodMac/RockboxForkGuard.swift`; the
handoff note `handoffs/VPOD-37/parity-handoff.md` lists the exact contract for
the iOS, Android, Linux, Windows and Alpine/Y2 host tools.

## Tests

- `platform/macos/test-rockbox-forks.sh` — synthetic zips and drives: missing
  `.rockbox` establish, settings retained across switches, backup restore in a
  store build, rename swap, fingerprints, synthetic iPod location and volume
  root (read-only, no writes), refusal without Rockbox, Swift warning rule, and
  an optional real-runner boot of PodBox on a folder drive.
- `platform/macos/test-rockbox-forks.swift` — `RockboxForkGuard` warning and
  exit-explanation rules (compiled standalone).
- Included as step 11 of `platform/macos/test-macos-host.sh`.
