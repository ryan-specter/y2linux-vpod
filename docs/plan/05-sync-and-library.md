# Sync and library: the mental model and the plan

Status: planning document, 2026-12-14. It states what is measured, what is
inferred and what is unknown. A claim without a file path, a command output or
a cited capture is an open question, not a fact.

Scope: a computer must see the vPod as an iPod Classic, mount it, sync a music
library with Finder/Music (macOS), iTunes/Apple Devices (Windows) and
libgpod-based software (Linux), eject it, and the guest must then play the
synced tracks and return play counts and ratings on the next connection.

This document is the sync workstream of `docs/plan/README.md`. It owns:
USB identity as a sync host sees it, the iTunesDB and its signatures, disk
ownership while a host writes, and the host-by-host acceptance ladder.

---

## 0. The one-paragraph model

An iPod Classic is not a protocol device. It is a **USB mass-storage disk with
an Apple identity and a signed library file**. The host mounts the volume,
copies audio files into `iPod_Control/Music/Fnn/`, rewrites
`iPod_Control/iTunes/iTunesDB` (and, on a Classic, usually `iTunesCDB`), signs
the database with a key derived from the device's FireWire GUID, writes
artwork, and unmounts. The firmware reads the database at boot, verifies the
signature, and lists the tracks. Nothing about sync is a live conversation
except the SCSI identity pages the host reads before it trusts the device.
That is why the vPod can replace a real iPod without reproducing a protocol:
it must reproduce a **file layout, a set of identity answers, and one disk
owner at a time**.

There is no AFC and no usbmuxd on a Classic. Those are iOS services. Any plan
that adds them is solving the wrong device. `podnak` (a third-party Classic
sync effort) and `/reverse-engineer-anything` work on this project should treat
the Classic as MSC + `iTunesDB`, not as an iPhone.

---

## 1. What a real Classic does when it is plugged in

Measured on the owner's unit `JOHNJ'S IPO`, a 6.5G 120 GB black Classic
(`docs/HOST-CONFORMANCE.md`, 2026-12-11), and from public host captures
(`reports/Real iPod USB behaviour toward hosts.md`).

### 1.1 Identity has four independent answers

The host accepts the device only when these agree. They are produced by four
different components in the vPod today, which is the main structural risk.

| Layer | Real Classic | Where the vPod produces it |
|---|---|---|
| USB device descriptor | VID `0x05ac`, PID `0x1261` for every Classic revision, `bcdDevice 0x0001`, iSerial = FireWire GUID (16 uppercase hex), 2 configurations | guest descriptor through `usb_bridge.c`, or `podium-usb` profile `classic6`/`classic7` |
| SCSI standard INQUIRY | vendor `Apple   `, product `iPod            `, revision `1.62`, SCSI version byte 0, removable direct-access | guest SCSI engine through the bridge; `podium-msc` in Linux disk mode |
| SCSI INQUIRY EVPD | page `0xC0` lists pages `0xC2`..`0xE9` (40 pages, 248 bytes each); the payloads concatenate to the SysInfoExtended plist | guest, or `podium-msc` from `/data/podium/checkpoint.xml` |
| The volume | `iPod_Control/Device/SysInfo`, `SysInfoExtended`, `iTunes/iTunesDB`, `iTunesPrefs` | `podium-usb write-sysinfo`, `iridium-vpod sync`, `podium-library` |

The Classic also answers a **vendor control read** on EP0:
`bmRequestType 0xC0`, `bRequest 0x40`, `wValue 0x02`, `wIndex` = 4 KiB chunk,
`wLength 0x1000`, stopping at the first short reply. macOS may use either the
SCSI pages or this request. Both must serve the same plist.

A real Classic reports **4096-byte logical blocks** in READ CAPACITY; a
5G/5.5G reports 2048. This is a property of the model and must follow the
identity profile. A host that is told one and finds the other can mount but
mis-size transfers.

### 1.2 The mount gate is `iTunesPrefs`, not the filesystem

macOS Disk Arbitration sees the MSC device, matches vendor `Apple` and model
`iPod`, mounts the volume, then reads
`iPod_Control/iTunes/iTunesPrefs`. Byte `0x1F` is the disk-use flag:

- file missing: the agent logs an error and carries on;
- byte `0x1F != 0`: the volume stays mounted and Finder/Music offers the device;
- byte `0x1F == 0`: the agent **ejects the volume** (`disk mode disabled`), and
  Finder shows no disk even though the iPod enumerated.

The vPod volume has **no `iTunesPrefs` at all** today
(`docs/HOST-CONFORMANCE.md`). That is a concrete, cheap difference from the
reference unit (1232 bytes, magic `frpd`, byte `0x1F = 1`). `podium-msc` reads
the file to decide whether to present a medium; nothing writes a default one.

### 1.3 The states on screen

1. Cable in, host enumerates: the guest shows its connected/idle state.
2. Host opens the disk: the guest shows **Do not disconnect**.
3. Host ejects (`START STOP UNIT`): the guest shows **OK to disconnect**.
4. Cable out: the guest returns to its menu. A level-triggered IRQ left
   asserted after unplug is what used to spin the guest at 93 % CPU; the model
   now tears the USB state down in `arc_disconnect()`.

A pull without eject leaves the HFS+ volume dirty. The next host mount repairs
it (`fsck_hfs`, minutes on a large library). The player repairs its own dirty
flag at guest launch (`podium-drive check`), so one pull costs one launch.

### 1.4 What the host writes (the complete list that matters)

| Path | Written by | Why the firmware needs it |
|---|---|---|
| `iPod_Control/iTunes/iTunesDB` | host sync | the library itself |
| `iPod_Control/iTunes/iTunesCDB` | host sync on Classic (compressed sibling) | **UNKNOWN on this unit**: confirm by listing the real volume; tools that support Classic parse both |
| `iPod_Control/iTunes/PlayCounts` | firmware, read and cleared by host | play counts since last sync |
| `iPod_Control/iTunes/iTunesPrefs` | host sync | disk-use gate, sync preferences |
| `iPod_Control/Artwork/ArtworkDB` + `F*.ithmb` | host sync | cover art, per-model RGB565 |
| `iPod_Control/Device/SysInfo`, `SysInfoExtended` | factory / identity layer, read by host | model, capacity, GUID, `DBVersion` |
| `Photos/Photo Database`, `Photos/Full Resolution/...`, `Thumbs/...` | host photo sync | photo library |
| `Recordings/` | firmware | voice memos |
| `iPod_Control/Device/AccessoryPreferences` | host/iAP | accessory settings |

The database is the hard part; files are just files.

---

## 2. The database and its signature

### 2.1 Two different "versions"

Do not confuse them. They appear in the same conversation and mean different
things:

- **`mhbd` header version** (`iTunesDB + 0x10`): the record-layout revision.
  The vPod volume carries `0x0d` (13). libgpod writes `0x30` (48). A real
  Classic's database is commonly `0x30`; the 2.0.5 firmware demonstrably reads
  `0x0d` (the re-signed 29-song database on the player).
- **`DBVersion`** in `SysInfoExtended` / the Checkpoint plist: the **checksum
  scheme**. `0..2` = none, `3` = hash58, `4` = hash72, `5` = hashAB
  (libgpod `itdb_device.c`). The reference Classic reports `DBVersion 3`.

For a Classic identity the plist must say `3`, and the database must carry a
valid hash58 at `mhbd+0x58`. A Video identity says `1` and carries no hash.

### 2.2 hash58 is real, but the repo and libgpod disagree on the exact bytes

Established by measurement on this guest (`da1dfe0`, `firmware/poc/sign-db.py`):

- the guest zeroes **only** the 20-byte hash field at `0x58`;
- it computes HMAC-SHA1 over the whole database with a 64-byte key (20-byte
  key + 44 zero bytes);
- it does **not** zero `db_id` (`0x18`) or the unknown field (`0x32`), and it
  does **not** run libgpod's extra XOR step;
- the pristine database re-signed that way is the one the guest reads; its
  trace ends at `31eafa7c4761a6933a68b455fbfd4f1b4dc73e9a`, and the Music menu
  reports **29 Songs** where it reported "No Music" before.

libgpod and independent ports (`saltpod`, `Syncopation-Pro`, `pygpod`) describe
hash58 as: set `hashing_scheme = 1` at `0x30`, zero `db_id` (`0x18`), the
20 bytes at `0x32` and the hash at `0x58`, derive a key from the GUID with the
LCM and substitution tables, then an HMAC-SHA1 with an XOR step. `saltpod`
states it reproduces what iTunes wrote to a real 160 GB Classic byte for byte.

Both cannot be right for the same input. The likely reconciliation is that an
iTunes-written Classic database already has zero at `0x18` and `0x32`, so the
two descriptions coincide on real files and diverge only on synthetic ones.
**This is the single most important sync experiment** (E3 below). Until it is
run, do not claim that a Finder-written database will be accepted by the guest,
and do not "fix" `sign-db.py` to match libgpod.

Also unresolved in public sources: some third-party tools claim the Classic
needs hash72. The weight of evidence (libgpod's `DBVersion 3`, `pygpod`'s
per-model table, `saltpod`'s hardware verification) says **hash58**. Treat a
hash72 claim as wrong unless a capture from this unit shows otherwise.

### 2.3 What breaks a signed library

- The GUID in the USB serial, the plist, `SysInfo` and the guest's own SysCfg
  must be **one value**. A host signs with the GUID it read; the guest verifies
  with the GUID it holds. A mismatch is an empty library, not an error dialog.
- Any byte change after signing invalidates the hash. Tools that patch tags in
  place must re-sign.
- `podium-library`/`iridium-library` rebuilding the database after a host sync
  will overwrite the host's database (and its playlists). The current guard is
  "leave a signed `0x30`/`0x75` database alone unless `--force`" (`75c0464`).
  That guard is necessary but not sufficient: it does not know whether the
  signature is valid, only whether the version looks modern.

### 2.4 What a host adds beyond tracks

Playlists (master playlist and user playlists, `mhsd` types 2 and 3), smart
playlists, podcast flags, audiobook flags, gapless fields, compilation,
sort fields, ratings, play counts and skips, `mhit` location (`!`/`:iPod_Control:Music:F00:XXXX.mp3`),
file size, duration, bitrate, sample rate, artwork reference. A database that
carries only title/artist/path is enough for "the track appears"; it is not
enough for "it behaves like an iPod library".

Artwork is a separate database (`ArtworkDB`) with `.ithmb` pixel blobs sized
for the panel. No tool in this tree writes artwork; libgpod can. Do not block
the first sync on artwork.

---

## 3. The disk ownership problem (why sync is not just a protocol)

The Y2 has one microSD vPod volume. Three possible owners:

| Owner | Path | Risk |
|---|---|---|
| the guest firmware (retail/Reprise/Rockbox) | `firmware/runner` vdisk + overlay | guest caches the FAT/HFS catalog and writes back |
| Linux disk mode | `podium-usb` + `podium-msc` | nothing else may write |
| the guest's own USB stack through the bridge | `usb_bridge.c` + `dev_arc.c`/`dev_dwc2.c` | host writes while the guest is running |

Two writers on one FAT/HFS volume corrupt it. The project already encodes the
rule (`podium-usb`: "disk on" stops the guest; "disk off" detaches before the
guest starts), but the guest's own USB path violates it by design: the host is
writing the same volume the guest has mounted. That is how a real iPod works
too, which is why the firmware has a media arbiter.

### 3.1 The retail arbiter

Measured in 2.0.5: the USB client is refused (TEST UNIT READY returns
`key 2 ASC 04 ASCQ 01`, "becoming ready") while the media arbiter's owner
(`[arb+32]`) is not the USB client (`0x08168fdc`) and the client's state byte
`[+13]` is 1 (`0x0813b548`). Ownership moves only when the holder calls
`0x08168bf0`. The open fault is **the OS's own disk user never releases the
disk to USB**, so macOS drops the device after repeated not-ready.

Three ways forward, in order of cost:

1. **Find the holder and why it does not release.** Give the guest the same
   event a real iPod gets when the cable is inserted (a media-manager message,
   not a register poke). This is the faithful fix and the only one that keeps
   the firmware's own USB screens honest.
2. **Pause the guest, let Linux own the medium, resume.** The guest's USB stack
   stays alive through the bridge (so the host sees no disconnect) while its
   disk I/O is blocked, the host writes, then the guest is told the medium
   changed. This is the "guest-session broker" of `docs/USB-FORMAT.md` §3,
   still design only.
3. **Stop the guest and use Linux disk mode.** This already works for mount
   and file writes; it does not show the guest's Connected screen and it is
   not "the iPod syncing". Use it for bring-up, not as the product.

A real Classic shows "Do not disconnect" because its firmware released the
volume to USB. The vPod must reproduce that release, not route around it.

### 3.2 The identity write must not drop the guest snapshot

`iridium-vpod refresh-identity` used to run at every conduit launch, rewrite
`SysInfo`, touch `vpod-sync.stamp` and drop the guest snapshot. The guest then
ran its own cold-boot "Device Preparation" import, which drew the white panel
over the menu. The conduit no longer does this at launch (2026-12-13). **A sync
path must not reintroduce an identity write on every attach.** Write identity
only when the model actually changed, and only while the guest is stopped.

---

## 4. Host by host

### 4.1 macOS (Finder / Music, macOS 27)

- The device discovery agent only runs while a client (Music, Finder device
  view) is connected. With no client, the volume mounts and nothing else
  happens. Open Music once after attaching.
- Acceptance is by Disk Arbitration vendor `Apple` + model `iPod`, then the
  Checkpoint/SysInfoExtended plist. The debug stream is:
  `log stream --info --predicate 'process BEGINSWITH "AMPDevice"'`.
- Sync writes the database and artwork, then ejects. "Could not be read /
  Restore" means the device matched but the volume or database did not parse;
  a missing sidebar entry means matching or the Checkpoint failed.
- `diskutil eraseVolume HFS+ IPOD` on the existing volume is accepted by the
  vPod and keeps the APM and `Apple_MDFW`. A whole-disk `eraseDisk` puts HFS+
  at sector 64 and is refused by design.
- macOS 15+ has community reports of Classic mounts being blocked for
  `diskutil mount`; low-level `mount_hfs` still works. Do not build the
  product on `diskutil mount` succeeding.

### 4.2 Windows (iTunes 12.8 / Apple Devices)

- `iPodService.exe` reads the Checkpoint first (SCSI vital pages, or the USB
  `0x40` request), parses `SerialNumber`, `UpdaterFamilyID`,
  `iTunesFamily`/`updaterFamily`, and fails with "no family, BuildID,
  BuildVersion, or GUID" when one is missing. Only then does it fall back to
  `iPod_Control\Device\SysInfo`.
- FamilyID 11 = Classic; UpdaterFamilyID 38 = late-2009 Classic. iTunes has no
  model-number table; it works from these two.
- Windows needs a FAT32 volume. An HFS+ iPod always demands a restore on
  Windows. The built-in formatter refuses FAT32 over 32 GB, so a 120 GB vPod
  needs the iPod-aware restore path or a large-FAT32 tool. `tools/usb-host-check.ps1`
  is the probe; no Windows host is enrolled.
- Two LUNs make `iPodService` treat the device as a card reader (secondary
  report). Present **one** LUN.

### 4.3 Linux (libgpod: Rhythmbox, gtkpod, Strawberry, gpod-utils)

- libgpod ignores USB identity. It needs a **writable** mount with
  `iPod_Control/Device/SysInfo` (including `FirewireGuid`) and
  `iPod_Control/iTunes/`. It identifies the model from the serial suffix or
  `ModelNumStr` (leading letter dropped), and picks the hash from
  `SysInfoExtended`'s `DBVersion`.
- Failure modes are all mount/write: journaled HFS+ mounts read-only under the
  Linux hfsplus driver; a dirty FAT32 mounts read-only; a missing
  `iPod_Control/iTunes` gives "iTunes directory not found".
- libgpod upgrades a `0x0d` database to `0x30` on write. That is fine for the
  host and must be tested against the guest.
- This is the cheapest real sync to run: `tools/ipod-sync` already links
  libgpod, copies a track and writes the database. It has only run on a
  disposable copy.

### 4.4 MTP

MTP is **not** an iPod sync path. It is the Y2's own file access when no guest
owns the port. It must never be presented beside the iPod interface (two
writers, and a Mac may bind a network driver to the USB network). `podium-usb`
already removes MTP and the USB network in disk mode.

---

## 5. What the tree has today, and what each piece proves

| Piece | What it does | What it proves | What it does not |
|---|---|---|---|
| `firmware/poc/podium-usb` | exports the vPod volume as an Apple mass-storage device, stops the guest first; identity profiles; `write-sysinfo` | Linux disk mode enumerates as an iPod | no guest sync; no `iTunesPrefs` writer |
| `firmware/poc/podium-msc` | user-space SCSI: standard INQUIRY, EVPD `0xC0`/`0xC2+`, `iTunesPrefs` read, read/write, firmware-range guard, eject tracking | a host can mount and write; the Apple pages can be served without a guest | no DB writing; no artwork; no broker |
| `firmware/poc/podium-usbd` | port ownership; falls back from the guest bridge to Linux disk mode | one owner at a time | fallback is not sync |
| `firmware/runner/usb_bridge.c` + `dev_arc.c`/`dev_dwc2.c` | forwards the guest's USB stack to the real port | the retail guest enumerates and the Mac mounts/writes through it (2026-12-04) | the guest never releases the disk (arbiter), so a full sync has not happened |
| `firmware/poc/podium-drive` | whole-disk layout, `prepare-apm`, `host-format-repair`, `check` | APM + `Apple_MDFW` survive a Mac volume erase; firmware is guarded | whole-disk erase; live Windows format |
| `tools/ipod-sync` (libgpod) | adds a file, writes a libgpod DB | host-side writer compatibility on a copy | runs with the real GUID; guest acceptance of a libgpod DB is untested |
| `tools/itunesdb-add-track.py` | edits a native `0x0d` DB in place | the original record layout is understood | no checksum (v13 carries none), no artwork |
| `firmware/poc/sign-db.py` | writes the hash the guest traces | the guest accepts a re-signed DB and lists 29 songs | may not match libgpod/iTunes; see E3 |
| `tools/sync-resume`, `tools/mac-ipod-check` | detect a host sync from DB/file hashes | a host did change something | does not prove playback or writeback |
| `podium-library` / `iridium-library` | scans `Music/` and `iPod_Control/Music/`, rebuilds `iTunesDB`, tag views | one library across experiences | rebuilds can overwrite a host DB; signed-DB guard is version-based |

Current hard state: **no Finder, iTunes, Apple Devices or Rhythmbox library
sync has ever been observed against the vPod**, and the Classic guest now reads
a 29-song database. No host has written a database the guest has read. That is
the gap this workstream closes.

---

## 6. The acceptance ladder

Each rung has one observation that closes it. Do not claim a rung from a rung
below it. "The device appeared" is not "the library synced".

| Rung | Claim | The observation that closes it |
|---|---|---|
| **L0** | A host mounts the vPod as an iPod | `ioreg -p IOUSB` shows `05ac:1261`; `diskutil info` shows the volume read-write; `AMPDevice` log shows `iPod disk appeared` |
| **L1** | The host's sync agent accepts the identity | the `AMPDevice` log shows the Checkpoint read and `Device added`; no Restore prompt; `sg_vpd -p 0xc0` returns 40 pages on the Linux path |
| **L2** | One host writes one track and one database | after eject: `iTunesDB` hash and file count changed; the copied file exists under `iPod_Control/Music/Fnn/`; `tools/sync-resume` prints `SYNC_OBSERVED` |
| **L3** | The guest accepts the host's database | boot the guest; Music lists the host's track by name; `ITDB_TRACE` shows the guest's SHA-1 ending at the stored hash field; no "No Music" |
| **L4** | The guest plays the host's track | Now Playing advances and audio is heard in a microphone capture; the play count increments |
| **L5** | The host reads the play count back | attach again; the host's library shows the incremented count; `PlayCounts` is consumed or cleared; the database is re-signed and the guest still lists it |
| **L6** | The same flow works on all three hosts and both album filesystems | macOS Finder/Music on HFS+ and FAT32; Windows iTunes/Apple Devices on FAT32; Rhythmbox/libgpod on both; each with one track, one album, artwork and an eject |

L3 is the rung that matters most. A host writing a database is common; a
Classic guest accepting a **foreign** database is the proof that the identity
and the signature are right.

---

## 7. Experiment runbook

Run these in order on a **scratch volume or a backed-up library**. Take
`/data/podium/LOCK` for anything that stops the guest. Keep the real unit
(`JOHNJ`) read-only except for the one capture in E1.

### E1. Capture the real unit's identity and volume (reference truth)

With `JOHNJ` on the Mac:

```sh
system_profiler SPUSBDataType > johnj-usb.txt
ioreg -p IOUSB -l -w0 > johnj-ioreg.txt
diskutil list; diskutil info /dev/disk2s1
ls -la /Volumes/IPOD/iPod_Control/iTunes/
md5 /Volumes/IPOD/iPod_Control/iTunes/iTunesDB
xxd -l 0x80 /Volumes/IPOD/iPod_Control/iTunes/iTunesDB
```

Record: `mhbd` version at `+0x10`, the 20 bytes at `+0x58`, `db_id` at `+0x18`,
`0x30` scheme, `DBVersion` in `SysInfoExtended`, the presence of `iTunesCDB`,
`PlayCounts`, `ArtworkDB`, and `iTunesPrefs` byte `0x1F`. This is the file E3
needs. Do not modify the unit.

### E2. Make the vPod's volume byte-consistent with a Classic

On the player, with the guest stopped:

```sh
podium-usb identity set classic7          # or classic6
podium-usb identity show
podium-usb write-sysinfo /media/internal/music
grep -E 'ModelNumStr|FirewireGuid|DBVersion' /media/internal/music/iPod_Control/Device/SysInfo*
```

Pass: 12-key `SysInfo`, `xB565` (or the unit's own model string), the same GUID
in the USB serial and both files, `DBVersion 3`, and a default `iTunesPrefs`
(100 bytes, `frpd`, byte `0x1F = 1`). The `iTunesPrefs` writer does not exist
yet; adding it is the first code change.

### E3. Reconcile the signature (the decisive test)

On a copy of the real unit's `iTunesDB`:

1. verify the stored hash with libgpod's algorithm (`saltpod`/`pygpod` or
   `itdb_hash58.c`);
2. verify it with `firmware/poc/sign-db.py`'s HMAC, using the real GUID's key;
3. if they differ, dump `+0x18` and `+0x32..0x45` and see whether the fields
   are zero. If they are zero, both agree and the difference is only for
   synthetic databases. If not, one implementation is wrong and the guest's
   trace decides.

Pass: a statement of which algorithm produces the stored 20 bytes, with the
input file's SHA-256. Do not ship a "fix" before this.

### E4. One real libgpod sync into a scratch volume

On Linux, with a writable image mounted:

```sh
tools/ipod-sync /mnt/ipod /path/to/one.mp3
sh firmware/poc/tests/test-itunesdb.sh
```

Then sign with the guest's key if the DB is not already signed, boot the guest,
and confirm the track appears (L3). This separates "libgpod can write" from
"the guest can read it".

### E5. One real Finder sync (the product path)

1. vPod in Classic identity, guest running, cable to the Mac.
2. Open Music once; watch `log stream` for `iPod disk appeared`.
3. Finder > iPod > Music > sync one track; wait for eject.
4. On the player: hash the database before/after, list the new file, boot the
   guest, play the track, check the play count.
5. Reattach; read the play count in Music.

Pass: L0–L5 in one session. If the guest refuses the database, capture the
guest's `ITDB_TRACE` hash and compare with E3 before changing any code.

### E6. The arbiter fix

Instrument the retail OS's media arbiter (`0x08168bf0`, owner at `[arb+32]`,
client state `[+13]`) while a Mac sends TEST UNIT READY. Find the holder and
the event it waits for. Pass: the guest answers READY and shows "Do not
disconnect" without any host-side answer on its behalf.

### E7. Format and re-initialise

On a scratch image: macOS `eraseVolume`, then a sync; Windows initialise, then
a sync; whole-disk `eraseDisk` must be refused with a clear error. Pass: the
guest cold-boots after each and the firmware partition is byte-identical.

### E8. Writeback

Play a track on the guest, eject, reattach, sync, and read the count on the
host. Pass: the count moved once, the guest's database is re-signed, and the
guest still lists the library.

---

## 8. Risks and open questions

| # | Risk / question | Why it matters | How to settle it |
|---|---|---|---|
| 1 | libgpod hash58 vs the guest's traced hash58 differ on non-zero fields | a Finder/iTunes DB could be rejected | E1 + E3 |
| 2 | `iTunesCDB` presence and role on 2.0.5 | a host may write both; the guest may read only one | list the real volume; delete `iTunesCDB` on a scratch copy and boot |
| 3 | The retail arbiter never releases the disk | no guest-path sync at all | E6 |
| 4 | No `iTunesPrefs` writer | macOS ejects the volume | add the 100-byte record |
| 5 | Identity is produced by four components | one mismatch hides the device | one source of truth derived from the guest's hardware revision |
| 6 | 2048 vs 4096 logical blocks per model | host transfer sizing and mount behaviour | follow the profile; capture READ CAPACITY on the unit |
| 7 | Rebuilds overwrite a host database | playlists and counts lost | stop the library service while a host owns the disk; signed-DB guard |
| 8 | HFS+ journal is read-only on Linux | libgpod cannot write a Mac volume from the player | use FAT32 for the shared library, or a host-side sync only |
| 9 | Windows 32 GB FAT32 formatter limit | a 120 GB vPod cannot be formatted by Explorer | iPod-aware restore or large-FAT tool; document it |
| 10 | Whole-disk Mac erase | HFS+ at sector 64 destroys the firmware entry | keep the refusal; implement the broker before accepting it |
| 11 | Artwork, photos, video, podcasts, audiobooks | "entire feature set" is not just audio | write `ArtworkDB`/`.ithmb` with libgpod; photo DB later |
| 12 | Time zone and clock | a host sets the clock with WRITE BUFFER; a wrong clock breaks "recently added" | implement and verify the 12-byte payload |
| 13 | Dirty-bit handling | a pull without eject costs a repair every launch | keep `podium-drive check`; test the pull case |
| 14 | Third-party hash72 claims | designing to the wrong scheme wastes days | trust `DBVersion 3` + the unit's own DB |

### What not to do

- Do not add AFC, usbmuxd, `MobileDevice`, or an iOS lockdown service. A
  Classic has none of them.
- Do not answer SCSI on the guest's behalf while its own stack is running. The
  host must see the guest's answers; a host-side impersonation hides exactly
  the bug that needs fixing.
- Do not present two LUNs to a sync host.
- Do not let `podium-library` rebuild the database while a host owns the disk.
- Do not write `SysInfo` on every attach; it drops the guest snapshot and
  triggers the cold-boot import.
- Do not claim a sync from a mount, a file write, or a host log alone. L3 is
  the first rung that proves the guest accepted the host's database.

---

## 9. Order of work (sync workstream)

1. **Instrument and capture** (E1): one real Classic's identity and database.
   No code. This is the reference every later claim is compared with.
2. **Identity parity** (E2): the Classic profile writes a 12-key `SysInfo`, the
   matching `SysInfoExtended`, a default `iTunesPrefs`, and follows the guest's
   real sector size.
3. **Signature truth** (E3): settle hash58 on a real file. Then make one
   signer, used by `sign-db.py`, `podium-library` and any test.
4. **Arbiter** (E6): the guest releases the disk to USB. This is the product
   path and the largest piece.
5. **One host, one track** (E4/E5): Linux disk mode first (cheapest), then the
   Mac through the guest. L3 is the gate.
6. **Writeback** (E8) and **formats** (E7).
7. **Feature breadth**: artwork, photos, video, podcasts, audiobooks, smart
   playlists, multiple hosts. Each gets its own rung row and evidence.

The sync workstream is done when L6 is true on the owner's player with the
owner's library, and the evidence folder holds the host logs, the database
hashes and the camera/mic capture of the guest playing the synced track.
