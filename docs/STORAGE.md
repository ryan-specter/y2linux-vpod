# The microSD card: Y2Linux and the vPod drive

The card has two partitions:

1. **Y2Linux** (FAT32, label `Y2`, mounted at `/media/sd`): files shared
   over MTP, Reborn's music, IPSWs to install, and the desktop's **apps
   volume** (`.iridium/apps.img`, an ext4 file mounted at `/opt/apps` in the
   desktop) for programs too big for the internal storage, such as Firefox.
   The root has `README.txt`, written at boot by `/usr/bin/iridium-sd-readme`
   when it is missing or empty (an owner's copy is kept), explaining the two
   partitions and not to format the hidden one.
2. **The vPod drive** (type `0xda`): a whole iPod disk, its own partition
   table, the firmware partition (sector 63) and the FAT32 or HFS+ volume that
   iTunes, the iPod software and Rockbox use, 16 MB in. It is not a Linux
   filesystem. Windows Explorer shows only the Y2Linux partition because of
   the outer type `0xda`, so the reserved space looks missing on a PC; Disk
   Management can show the partition as unknown. Only `.iridium/apps.img`
   (inside Y2Linux) is an ext4 Linux filesystem.

## First setup, and setting the drive up for one computer

A card that has never held an iPod disk is set up on the player itself: the
first boot offers **vPod Drive > Set up microSD card**, which shows the split
between the card's ordinary storage (Linux apps, documents, the media a music
player on the Linux side sees) and the vPod's own disk, and does the
formatting. Nothing needs a computer first.

The setup writes the empty `iTunesDB` as well as `iPod_Control`, `Music` and
`SysInfo`. That database is what libgpod/Rhythmbox and Apple's hosts read to
decide the volume is an iPod; folders and `SysInfo` without it are an empty
disk to them, so they offer to initialize a card the menu has just finished.

The FAT32 volume is staged with **4096-byte FAT sectors**, matching the 4096-
byte logical blocks the guest's USB mass-storage LUN presents to a computer.
macOS rejects a 512-byte FAT volume on that LUN with a storage alignment error;
Windows, Linux, macOS and the iPod Classic OS read the 4096-byte layout. The
same sector size is used by **Erase for Windows**, the split setup, and the host
drive formatter, and `iridium-fatmove` preserves it when the split moves.
The setup uses the same writer as the library service; the library scan fills
the database with the files on the volume, and a host's first sync replaces
the empty one with its own. A card made by an older setup (folders and
`SysInfo`, no database) is repaired on the player too: the library service
forces a build when the database is missing, so the watcher or **Rebuild music
library** writes the empty database before a host sees the volume. The service
never writes while a guest is running (the guest owns the volume); on an old
card that is already running a guest, rebuild the library or restart the
player before attaching a host, rather than expecting the repair under it.

Once the drive exists, **vPod Drive** offers one erase per system, and the two
produce different, complete iPod disks:

- **Erase for Windows** makes a FAT32 volume named `IPOD`. Windows, macOS,
  Rockbox and the iPod software all mount it; it is the safe default.
- **Erase for Mac** makes a clean HFS+ volume named `IPOD` on the player,
  using Apple's own formatter, and marks the partition as one. The Mac
  initializes the iPod on its first connection: this kernel's HFS+ writer
  damages a new volume's catalog, so the player leaves the volume empty and
  clean instead of writing files into it. Linux reads it (the player's own
  repair keeps the clean bit set). For a card the player initializes itself
  (with `iTunesDB`, so Rhythmbox and Finder see an iPod at once), use **Erase
  for Windows**: macOS mounts that FAT32 volume too. Rockbox cannot read HFS+,
  so the front end builds it a FAT view of the same music.

The table is not decoration: the runtime serves the firmware partition's
sectors from the internal MMC, and those sectors must belong to the firmware
partition and nothing else. A drive formatted *as* a whole volume (no table,
the file system at sector 0) puts its boot sector, allocation table and root
directory inside that range, so the firmware bytes replaced the guest's own
file system: songs started, then played as noise with the music faintly behind
it, because every cluster chain was resolved through firmware data. Both erases
therefore write the iPod's layout on a bare drive, and the extent generator
refuses to map a drive whose sector 0 is a file system rather than a table.

Both erase every file on the drive and ask for consent on the panel first;
neither touches the card's ordinary storage, and neither writes the firmware
partition. A command line run refuses unless `--yes` is passed, so a probe or
a copied shell line cannot erase a library by accident.

## Changing the split

**Settings → Storage** shows both sides and how much of each is used. The
wheel sets the vPod drive's share (10-90%, in 5% steps); Center checks that
the files fit and asks to confirm. The player then restarts, and
`S02iridium-split` changes the card before anything mounts it. Every file
stays; the menu shows the result once.

How: `iridium-split` (status, plan, apply, undo) moves the boundary in four
journaled steps, each with undo data in `/data/podium/split`:

- vPod grows: Y2Linux's volume ends earlier, the iPod disk's first 16 MB
  (partition table and firmware) is copied to the new boundary with its
  second partition resized, the vPod volume starts earlier, and the card's
  partition table is rewritten;
- vPod shrinks: the same steps in the order vPod volume, iPod disk head,
  Y2Linux volume, table.

`iridium-fatmove` does the volume moves. Each cluster stays on its sectors
and gets a new number; the FATs, every directory entry (with `.` and `..`),
the root cluster, the boot sector and FSInfo are rewritten. Only the used
clusters that would fall outside the new volume are copied, into free
clusters that stay, so growing the vPod drive moves no music at all, and
shrinking it moves only what sits in its first part. A failed step makes
the start script undo the steps already done.

Limits: each side keeps at least 512 MB and enough clusters to remain FAT32;
a plan whose files do not fit is refused before anything changes.

Tests: `firmware/poc/test/fatmove_test.py` and `split_test.py` (host builds,
card images); see their headers.

## One disk, with its firmware where it is fastest

A real iPod is one disk: a partition table, the firmware partition the boot
ROM loads, and the data volume iTunes syncs. The vPod keeps that disk on the
microSD card, because the library is what the owner buys cards for. The
firmware is the opposite kind of data - small, fixed, and read at every boot -
so it lives on the internal MMC, and the runtime stitches the two together so
neither the guest nor a computer can tell.

`podium-drive firmware-map` writes the map the runtime reads
(`/run/podium/disk-extents`), one line per range:

```
<start sector> <sectors> <store> <offset in the store> [w]
```

and the emulator passes it as `DISK_EXTENTS` whenever a guest boots from the
card. The shipped map covers sector 63 to the end of
`/data/podium/guest/firmware.bin`, which is exactly the firmware partition of
the disk the card carries: the partition table, the data volume and every
music file still answer from the card, while those sectors answer from the
MMC. A store is read-only unless its line ends in `w`, because the firmware
file is what the installer put there; a write a computer makes to the firmware
partition lands on the card (where `prepare-apm` keeps the same bytes), never
on the installed image. A map naming a store the player does not have is
ignored for those sectors, so a missing file cannot stop a guest.

Two consequences worth knowing:

- the map changes which hardware answers a sector, never what a sector
  contains, so the partition table needs no change and a Mac's Apple Partition
  Map works unmodified;
- the runtime tells the guest the drive does not rotate (ATA IDENTIFY word
  217, the nominal media rotation rate), so firmware that reads it can skip
  the spin-up and spin-down waits it would apply to a hard drive.

## Rockbox on a Mac-formatted library

A Mac formats the vPod drive as HFS+, which Rockbox cannot read. The emulator
therefore builds a FAT volume for it out of the read-only HFS+ mount: the
music, the folders, the names. That volume is generated, so it holds none of
Rockbox's own files - a Mac never writes them - and a Rockbox guest would boot
without a `/.rockbox` folder at all.

The builds are installed on the internal storage instead, one folder per
build (`/data/podium/disk/.rockbox` and `.rockbox-<id>`), and they are added
to the generated volume at their real names (`VDISK_MANIFEST_EXTRA`, a second
list beside the library's). The guest sees one volume with the Mac's music and
its own folder; the per-build mapping then exchanges `/.rockbox` with the
folder of the build that was selected, as it does on a card whose volume is
real.

Each build's folder must appear in that list at its own name
(`/.rockbox/rockbox-info.txt`, `/.rockbox-<id>/codecs/...`), never nested inside
a folder of the same name (`/.rockbox/.rockbox/...`). A doubled root leaves the
guest with a `/.rockbox` that has no codecs, plugins or theme at all, which
reads as a firmware wearing another build's menus; `tools/e2e-guest.sh` fails a
mode whose build folder is not at its real name.

Rockbox writes its tag database, settings and caches into that folder. On a
generated volume those writes live in the runtime's write overlay, so the
emulator keeps the overlay in `/data/podium/run/rockbox-hfs.overlay`; the
layout id stored with it discards it when the volume changes, and a warm boot
finds the database already built instead of rebuilding it. The overlay is
bounded (4 MB, the sectors the guest actually wrote), so a database larger
than that is rebuilt on the next boot rather than lost silently: the runtime
writes the sectors it can and says `write overlay is full` when it cannot.

Not done yet: on a **FAT** card volume the folders are already the card's, so
nothing needs adding - but a build folder that is missing from the card is
not copied there automatically. The panel names the missing folder; install
the build (or pick another one) and start the guest again. Serving a build's
files from the MMC while the volume stays on the card is the file-system
broker in the mission, not this block-level work.

### The folder on the computer

While a guest's own USB stack holds the port (`docs/MODES.md` §7), the
computer gets the guest's disk: the generated volume, with `/.rockbox` for the
build that is running and every `/.rockbox-<id>` beside it. That is the folder
the firmware in use actually reads, so a plugin dropped into
`/.rockbox/rocks/apps` over the cable is the plugin the running build loads:
the mount edits the live folder, it is not a copy of it. All three folders are
writable from the computer (`/.rockbox` was the stock 4.0 build in the
2026-12-04 session, beside `/.rockbox-podbox` and `/.rockbox-rockpod`).

The write path is the overlay described above: the computer's files (a `.rock`
installed in `rocks/apps`, a settings file) are sectors of the generated
volume, held in the runtime's overlay. They are saved to
`/data/podium/run/rockbox-hfs.overlay` when the guest sleeps or stops, and a
running guest saves the sectors that changed at most every 30 s (the runner
logs `vdisk: the written sectors are saved`), so an install survives a power
cut as well as a normal shutdown. The layout id stored with the sectors means
a saved overlay is only replayed onto the same volume; a library change drops
the old edits rather than misapplying them.

The card's own folders on the internal storage (`/data/podium/disk/.rockbox`,
`.rockbox-<id>`) stay the provisioning copy the generated volume is built
from: a host's edits live in the overlay, and an update package replaces the
folders and starts from them again. Writing through to those folders instead
(so a host edits the files a package ships) is the file-system broker in the
mission, a FUSE/VFS layer over HFS+ and the folders, not this block-level
work.

Rockbox installs carry the Wrapped test plugin when an asset built for the
build's plugin API is cached (`firmware/.cache/wrapped/wrapped-*.rock`,
matched on the API byte in the plugin header): stock 4.0 gets it (API 0x11);
a fork whose plugins are another API does not, and the installer leaves the
foreign plugin out rather than adding one that will not link.

## The writable card folder drive (off by default)

The runtime can serve a folder as a writable FAT32 disk and copy the guest's
changes back into that folder. On the player `podium-emulator` does not use
this unless it is started with `PODIUM_FOLDER_DRIVE=1`. Under the store
contract (`docs/STORAGE-UNIFIED.md`), the folder the user picks is the drive
itself and vPod's marker and manifest live in `<location>/.vpod-store` inside
it; `.vpod-store` is host metadata and is not shown in the guest. Older
locations made as `<location>/.vpod-store/drive` are detected through the same
marker and keep working, with the rest of that location kept as read-only
media. A normal card has its shared partition mounted at `/media/sd` beside
the vPod drive; enabling this mode still skips the drive preparation and USB
export guard, so it stays off until it has passed real iTunes, Finder and USB
sync tests on a player. Do not choose a Music library folder as the vPod
drive; pick a dedicated folder or card and use `Import` or Wi-Fi sync (planned)
for additions.

The older folder disks (the Mac-format view above, `/data/podium/disk` and an
explicit `PODIUM_DISK`) keep their 512-byte layout and the write overlay:
the front end starts them with `VDISK_READONLY=1` and `VDISK_SECTOR_SIZE=512`.
This has been checked on a computer only, not on a Y2.

## A drive synced by a real computer

When iTunes, Finder, Apple Devices or a libgpod-based program has synced the
iPod volume, its `iPod_Control/iTunes/iTunesDB`, `Artwork/ArtworkDB` with its
`.ithmb` pictures and `Device/{SysInfo,SysInfoExtended}` are the source of
truth. vPod adopts them instead of generating a new library: on a new
root-drive store the native files stay in the chosen drive itself; on a legacy
`.vpod-store/drive` store `store_adopt_native` copies the native database,
artwork, identity files and `Play Counts` into that nested drive and removes
any stale manifest. `podium-library` merges later imports into the native
database and signs it with the drive's own FireWire GUID; `vdisk.c` serves
native Music, Games_RO, Recordings, Notes and Reprise paths so the guest shows
the same tracks, videos and covers as the hardware iPod. Artwork is generated
or preserved on every ingest path (Import, folder sync, native merge) and
covers are served by the guest's ArtworkDB. The location's files are never
moved or modified outside the drive's own bookkeeping.

A freshly made vPod drive gets `Device/SysInfo`, `Device/SysInfoExtended` and
`iTunes/iTunesPrefs` (with disk use enabled) before a computer sees it, so
Finder, Music/iTunes, Apple Devices and libgpod accept it. Host regression
coverage is `firmware/poc/tests/test-native-library.sh` and
`firmware/poc/tests/test-vpod-store.sh`.

## When the card is missing or pulled

- **No usable drive at boot:** the guest does not start, and a page in the
  iPod's own style says which of these it is and what to do: `No microSD
  card`, `This card isn't set up yet`, `RepriseOS can't use this card`, or
  `RepriseOS can't start` when the player's own software is incomplete. The
  centre button tries again, Menu goes to Iridium, and putting a card in
  starts the iPod by itself. An explicit `PODIUM_DISK` or `PODIUM_DISK_IMAGE`
  (a test, a desktop run) is the one exception, because those name a drive the
  caller supplied.
- **The iPod's firmware partition** (fonts and resources; the OS cannot draw
  without it) is part of the drive a Classic guest sees. Every package carries
  it at `/usr/share/podium/fw-38.9.0.5` in the system image, and
  `podium-drive classic-view` gives the iPod its own copy in `/data/podium/`,
  again whenever that copy is missing or incomplete. Packages built before
  2026-12-22 had no copy at all, and every set-up ended at "Classic disk not
  found"; the packager now refuses to build one like that, and
  `firmware/poc/tests/first-install-rig.sh` sets up blank cards with a finished
  zip's own system image and starts RepriseOS from them.
- **Card pulled while a guest runs:** the front end tests the drive every two
  seconds with a read of its first sector (the block node often stays behind
  when a card is removed, so its presence proves nothing). The guest is
  stopped the polite way, settings flushed, and the panel says `Your card is
  out`. Putting it back starts the iPod again.

The same supervision stops a guest whose CPU spins (see `docs/RUNTIME-HAL.md`)
and one that holds the board above 78 C for fifteen seconds, below the
platform's own 80 C cap.

## Two-LUN USB Mass Storage & Shared Views

In generic USB disk mode (`podium-usb disk on` and `desktop-disk on`),
`podium-msc` presents up to two LUNs cleanly:

- **LUN 0 (`vPod Media`)**: the virtual iPod media partition/image (`/dev/mmcblk1p2` or `.vpod/iPod.img`).
- **LUN 1 (`Y2Linux`)**: the leftover microSD FAT32 partition (`/dev/mmcblk1p1`) used by Y2Linux, exported only after cleanly unmounting `/media/sd`. If `/media/sd` is held busy (for example because `/opt/apps` loop apps or an active Xorg/Xvfb desktop session have files open there), `podium-usb` skips LUN 1 safely and exports LUN 0 alone; `disk off` / `desktop-off` remounts `/media/sd`.

Outside guest and disk modes (including when `podium-reborn` runs with no USB
disk export), `podium-usbd` keeps the vPod volume mounted read-write at
`/media/internal/music` for MTP access. `iridium-vpod sync` ingests tracks in
place and builds tag view symlinks (`/data/podium/library-views`) only when the
persistent `/media/internal/music` share path is mounted (so symlinks never
point at a temporary sync mount).

## vPod profile and microSD sync

The inserted microSD is the portable source of a vPod's personal settings.
`iridium-profile` keeps a profile on the card at `/media/sd/.vpod/profile/`
(fallback `.vpod-profile` on the vPod drive when the card's first partition
is read-only) and mirrors it to `/data/podium/profile/`:

- `host/` holds `/data/iridium/{vpod-name,brightness,click,theme,timezone,tz-lat,volume,upscale,rb-usb-fork,vpod-label}`
  and `/etc/TZ`.
- `guest/` holds the guest's settings from the vPod drive:
  `iPod_Control/Device/CFWPreferences` and `.bak`, `iPod_Control/Device/Prefs`,
  `iPod_Control/Device/Preferences`, `iPod_Control/iTunes/iTunesPrefs`,
  `iPod_Control/iTunes/vpod-name`,
  `Reprise/Data/Extensions`, and `.rockbox`/`.rockbox-*` `config.cfg`,
  `fixed.cfg` and `eqs`.

At conduit start `iridium-profile restore` runs before naming/onboarding. A
card profile that is new, has a different id, or is newer than internal
replaces internal and applies its host settings, guest prefs and encrypted
radio keychain (`iridium-keychain`) to the player and drive. With the same id,
a newer internal stamp writes internal back to the card; a blank card is
seeded from internal; a card with a different profile id is never overwritten.
`iridium-profile save` runs after a guest stops and writes both guest and host
changes back to internal and to the same card; `save-host` runs after host
setting/name/label changes; `forget-guest` clears drive prefs after an erase.
The guest owns its settings on the drive: Apple's `Preferences` carries the
backlight brightness and timer. `restore` never replaces a drive settings file
that is newer than the profile copy with the older copy; a drive file newer
than the profile (a boot after the player was powered off while the guest ran)
is kept and folded back into internal and the card, so a guest-side setting is
not reset. A card with a different profile id still replaces the drive's guest
settings.

`iridium-vpod name NAME` and `iridium-vpod label [LABEL]` update the volume
label through `iridium-fatlabel` for both FAT32 and HFS+. FAT32 writes the
primary and backup boot sector plus the root volume-label entry and derives
an 11-character uppercase label from the iPod name. HFS+ keeps the full
sanitized name (up to 255 UTF-16 characters; `/`, `:` and control characters
become spaces) and writes the root folder's catalog key and folder thread
record in its catalog B-tree on one consistent leaf node. It validates the
volume header, alternate header, catalog extents and record layout first, and
refuses a volume that is not cleanly unmounted, is marked inconsistent, has a
journal with pending changes, or has an invalid catalog. A cleanly unmounted
journaled volume with an empty journal (`needInit` or start equal to end) is
accepted, because there is nothing for the Mac to replay. A PC or Mac mounts
the drive under the new label without reporting corruption and without a
reformat. If iTunes renames the iPod on a sync, the next profile save adopts
that name, derives/keeps the drive label, and stores both in the profile.
Renaming from the Mac or PC (without formatting) is also safe: the player
reads the filesystem's label instead of keeping a separate copy.

During a sync, the runner's USB bridge reads the host's SCSI WRITE BUFFER
calendar (year, day-of-year, effective quarter-hour offset, time and DST), sets
the Y2 host clock (persisted with `hwclock -w -u`), then starts
`iridium-time-sync` in the background. That helper restarts `S43y2-time` when
the network is Online, so a fresh `ntpd` steps the host clock from network time
at once; when offline it stops the old daemon so the platform starts a fresh
one when the network comes Online. The guest's RTC window (`pmu_read`
0x59..0x5f) reads the host local clock on every read, so the guest follows
both the iTunes clock and the later network step; the Video machine's PMU RTC
drops any guest-set offset when the host clock jumps. `S43y2-time` keeps the
host clock from the network with `ntpd` when online. Before any on-device
download the conduit checks the network and offers the Wi-Fi page when offline;
it aborts with "Nothing was downloaded" if the connection is still absent.
