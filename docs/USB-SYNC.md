# USB: who the computer talks to, and what it sees

A vPod has two ways to appear on a computer's USB port. Exactly one of them is
live at a time, and the owner sees the same thing either way: an iPod that
iTunes, Finder, the Apple Devices app, Rhythmbox, Strawberry or gtkpod will
sync.

## Current sync evidence (2026-12-05 11:39Z)

This is the only current sync claim in this document; the dated table rows
below are historical observations, not a new transfer.

- The Y2 is on the Linux host as `05ac:1209`, busid `7-1.1`, serial
  `000A2709203608FA`; `/dev/sdb3` is mounted at `/run/media/deck/IPOD` with
  `ro` options.
- `fsck.hfsplus -n` (hfsprogs 540.1-Linux, unmounted) checked the extents,
  catalog, multi-linked files, catalog hierarchy, extended attributes, bitmap
  and volume information, and ended `** The volume IPOD appears to be OK.`
- The native database is 116,494 bytes, version `0x0d`, sha256
  `206d7ee13679506c3f91e47b38af573e6d54395ddc402c143a81ed6c717a17a6`, and
  parses as `version=13 tracks=148 playlists=1`. The hash and parse survived a
  clean read-only unmount/remount. `iTunesPrefs` has `frpd`, 100 bytes, and
  byte `0x1F = 01` (disk use enabled).
- `test-itunesdb` -> `test-itunesdb: ok`. A libgpod writer on a disposable
  `/tmp` copy added a track and rewrote that copy as database version `0x30`;
  the real device database was not changed.
- **No iTunes or Finder sync has been observed.** The Mac runs macOS 27.2 with
  Finder, no iTunes app, no `/Volumes/IPOD`, and no iPod on its USB bus.
  Music's scripting dictionary has no sync command; macOS uses Finder for iPod
  sync. The exact human action is the single one in `docs/STATUS.md`: move the
  cable to the Mac and use Finder's iPod Music pane. `tools/sync-resume`
  currently reports `SYNC_BLOCKED mount-read-only` on Linux; on a writable
  mount it records `SYNC_READY` and detects later database/file changes as
  `SYNC_OBSERVED`.

| Path | Who answers the computer | When |
|---|---|---|
| The guest's own USB stack | the running firmware, through the controller model and the raw-gadget bridge | the guest runs and its driver reaches `USBCMD.RUN` |
| Linux iPod / disk mode | `podium-usb` and the userspace FunctionFS responder `podium-msc` (kernel `mass_storage.vpod` fallback behind `PODIUM_MSC=kernel` or `/data/podium/usb-kernel-msc`) | the bridge did not answer within 25 s or looped on bus resets / bulk-IN errors, or the guest is stopped |

The second path exists so that sync never depends on a firmware detail: `podium-msc` answers SCSI INQUIRY EVPD pages (`0x80`, `0x83`, Apple Checkpoint `0xC0` and `0xC2+`) directly from `/data/podium/checkpoint.xml` alongside standard block I/O, write-protection, and host eject tracking (`START STOP UNIT`). The first path is what shows the guest's own "Connected / Do not disconnect" screens, its own eject, and its own protocol handling, because then it is the device: the bridge queues each bulk-IN transfer descriptor segment individually (split at IOC, short packets, or ZLP so a data phase never merges with its 13-byte CSW).

The bridge's command trace can be summarised and checked for the host's discovery, mount, sync and initialisation coverage with `tools/usb-trace.py`; see [`USB-TRACE.md`](USB-TRACE.md). The Linux disk-mode path now accepts host writes to the media volume and refuses them in the firmware partition; `podium-drive host-format-repair` restores the firmware after the host ejects. The guest-session broker and a live Mac whole-disk erase are still open, and are described in [`USB-FORMAT.md`](USB-FORMAT.md).

## 1. What makes a computer treat the port as an iPod

Three things, and they must agree with the library on the drive:

1. **USB identity.** Apple's vendor id `0x05ac` and the product id of the
   model. A computer that sees anything else treats the port as a generic
   disk.
2. **The disk's SCSI INQUIRY answer.** 8 bytes of vendor, 16 of product, 4 of
   revision, e.g. `Apple   iPod            1.62`.
3. **The volume's contents.** `iPod_Control/Device/SysInfo` names the exact
   model and capacity; `iPod_Control/iTunes/iTunesDB` lists the library.
   iTunes reads SysInfo before it offers to sync, and offers a restore when
   the database and the model disagree. The card setup writes an empty
   `iTunesDB` for this reason: `iPod_Control` and `SysInfo` without a database
   are an uninitialized disk to libgpod and to Apple's hosts, which offer to
   initialize it.

### Identity profiles

`podium-usb` carries one profile per supported family. By default
`/data/podium/usb-identity` holds `auto`, which follows the installed guest's
`/data/podium/guest/identity` (`video55` on the owner player; `video` for 5G
or `video55` for 5.5G, written at install time). An explicit profile can be
pinned and read back with `podium-usb identity set <profile>`.

| Profile | Model | Product id | INQUIRY revision |
|---|---|---|---|
| `auto` (default) | tracks the installed guest (`video55` here) | matches guest | matches guest |
| `video` | iPod Video 5G | `0x1209` | 1.62 |
| `video55` | iPod Video 5.5G | `0x1209` | 1.62 |
| `photo` | iPod Photo / colour | `0x1204` | 1.62 |
| `classic6` | iPod Classic 6G | `0x1261` | 1.62 |
| `classic7` | iPod Classic 7G | `0x1261` | 1.62 |
| `nano3` | iPod nano 3G | `0x1262` | 1.00 |
| `nano4` | iPod nano 4G | `0x1263` | 1.00 |
| `nano5` | iPod nano 5G | `0x1265` | 1.00 |

The 5G and 5.5G share a product id, as do the 6G and 7G; the difference is
the firmware version plus the `ModelNumStr`, `FamilyID`, `BuildID`, and
`VisibleBuildID` reported in `SysInfo`, `SysInfoExtended`, and Checkpoint EVPD
pages. The INQUIRY revision is `1.62` on the Video and Classic profiles: both
the 5G Video and the Classic answer `Apple   iPod            1.62` on hardware,
which is also `SysInfoExtended`'s `FireWireVersion`, and the field does not
carry the firmware version. The Photo profile answers `1.62` too, and the nano
profiles `1.00`, but those two are this build's values: no hardware capture of
a Photo or a nano has confirmed them.

The FireWire GUID is the device's and survives a model change. The serial
number names the model: its last three characters come from the suffix set
Apple's "Identify your iPod model" page lists for that model (black 80 GB
Video: `V9R V9S V95 V96 WUC`; black 30 GB Video: `VQM V9M V9N`), and its year/week from
a production window in which that model was built, so a model introduced in
September 2006 is not given a 2006-W06 serial. The number is derived from the
GUID and stays stable for that model; `podium-usb serial set auto` rewrites
`/data/podium/apple-serial` for the current profile, and
`iridium-vpod refresh-identity` heals an automatic number that does not match
the installed model; a number pinned with `serial set` is kept, and `identity
show` reports it instead. The check accepts any two-character factory prefix (real
iPods also came from `Q2`); only the year/week and suffix identify the model.
Apple's database only holds real purchases, so a generated number cannot
produce a coverage record — the sample number that shows "Purchase Date Not
Validated" belongs to a real device. What a generated number fixes is the
device's own consistency, which is what a host can check.

```sh
podium-usb identity list          # the profiles and the live one
podium-usb identity show          # what the gadget reports now
podium-usb identity set auto      # track /data/podium/guest/identity (default)
podium-usb identity set classic7  # pin a specific profile override
```

`identity set` changes the presentation, not the disk. `iPod_Control/Device/SysInfo`
is written by `podium-usb write-sysinfo` on an iPod-mode USB attach and by
`iridium-vpod sync`, so the model in the file, the SCSI answer and the
Checkpoint pages agree. The guest owns the disk record at launch: the conduit
no longer calls `refresh-identity` there, because a write drops the guest
snapshot and the next start runs the guest's own Device Preparation import.
`refresh-identity` remains a manual tool; it exits 2 when another writer still
has the volume.

When idle at the Iridium selector, `/data/podium/usb-when-idle` chooses whether
plugging into a computer exports `ipod` (default), `disk` (dual-LUN mass storage),
or `mtp` (keeps MTP + USB SSH active).

The guest path does not use the table for its descriptors: the firmware
supplies those and its INQUIRY data, which is the point of letting it own the
port. The disk's SysInfo comes from the same identity, so a sync host that
reads the volume and the idle presentation see one model.

### The two Apple channels a sync host reads

A Mac decides whether a mounted volume is an iPod by asking the device itself,
and it has two ways to ask:

- **SCSI INQUIRY, EVPD pages.** Page `0x00` lists the supported pages; `0xC0`
is the page directory and `0xC2` upward carry the device's `SysInfoExtended`
property list in 248-byte pages. The guest's own SCSI engine answers these,
which is why the bridge relays command blocks instead of answering SCSI for it.
- **A vendor control read on endpoint 0.** `bRequest 0x40`, `wValue 0x02`,
`wIndex` the 4 KiB chunk index, 4 KiB per read; a short read ends the list. The
bridge forwards it unchanged and logs `apple: vendor read ...` with the chunk
and the length, so a session can be read afterwards. The same request number in
the OUT direction is the charging request a Mac sends at enumeration; the
bridge answers that one itself, because no guest implements it.

Both answers come from the guest. If a computer mounts the volume but never
offers to sync, read the bridge log for these two: a missing `CBW INQUIRY evpd`
line, or a `request c0 40 0002` with no `guest: data` after it, says which
channel the firmware did not answer - and that is a guest-firmware question,
not a disk one. `podium-usb trace` counts the disk commands a session answered
and names whether the guest's own stack or Linux's disk served it.

**When macOS asks, and when it does not.** On macOS the decision belongs to
the device discovery agent of the Music framework, and it only runs while a
client (Music, or Finder's device view) is connected to it; with no client the
agent is not running and nothing about the iPod is asked, however long the
volume stays mounted. When it runs it does, in order:

1. On the USB device appearing: a START STOP UNIT (load) through the SCSI
   task interface - the `CBW op 0x1b` pair in the bridge log. It logs this as
   `Performing INJECT command` / `taskStatus = 0`.
2. DiskArbitration callbacks for every disk whose vendor is `Apple` and whose
   model is `iPod` (the INQUIRY vendor and product strings, trimmed). Each
   logs `iPod disk appeared`, then `New iPod device: <id>` where the id is the
   USB serial (the FireWire GUID with bit 25 set), then `mounted` / `has
   filesystem`.
3. The identity read: the vendor control read above (`c0 40 0002`, 4 KiB)
   for a device on the USB path, or INQUIRY EVPD `0xC0` (allocation 255; byte
   3 is the page count, each listed page must be `0xC2` or higher) and then
   each listed page, for a device on the SCSI path. The retail firmware lists
   40 pages (`0xC2`..`0xE9`) and answers each with up to 248 bytes of XML in
   a 252-byte page, a short answer to the 255 bytes asked for: data, a stall,
   then a status-0 CSW with residue 3 (230 for the last page). That is the
   normal short-transfer shape, not a refusal. The joined payloads are the
   firmware's SysInfoExtended (9693 bytes on the 5.5G retail software).
4. The disk-mode decision, once the HFS+ volume is mounted: it reads
   `iPod_Control/iTunes/iTunesPrefs` from the volume. Without that file it logs
   `error reading iTunesPrefs: ... no such file` and carries on; with it, it
   logs `disk mode disabled for device <id> (prefs)` and, as for a real iPod
   whose "Enable disk use" is off, **ejects the volume** (`ejecting (disk mode
   disabled)`; the bridge log shows `op 0x1e` then `op 0x1b`, and the guest
   then answers TEST UNIT READY with "no medium"). The device stays known
   (`Notifying clients (ipod connected)`, and Music logs `Device added`), and
   the sync agent loads the medium again when it syncs.
5. `no volume path for device <id>` is logged at each partition's arrival and
   once more just before `Device <id>: mounted`. That is the agent's own
   order: a check in its disk-appeared handler reads the device's volume path
   before the same handler stores it (`setVolumePath:` follows the `mounted`
   line). It is not a fault of the device; the prefs read right after it uses
   the path.

**iTunesPrefs.** A binary record the sync agent writes, not a plist. What the
agents read and write:

| Offset | Size | Value | Meaning |
|---|---|---|---|
| 0x00 | 4 | `frpd` | magic; a file without it is ignored |
| 0x04 | 4 | `01 00 01 00` | written by the sync agent's default record |
| 0x08 | 8 | `00 00 00 ff 00 00 00 00` | as above |
| 0x10 | 4 | `0c 00 00 00` | 12 in three of the agent's four default records, `0x204` in the fourth |
| 0x14 | 1 | `01` | as above |
| 0x1F | 1 | `00` | disk use: non-zero keeps the volume mounted |

The discovery agent needs at least 32 bytes and reads only the magic and byte
0x1F. The default record is 100 bytes, zero elsewhere; the sync agent rewrites
the file with its own values when it syncs. A player that has never synced has
no iTunesPrefs, and the "error reading" line is then expected. A record whose
byte 0x1F is zero makes the agent eject the volume (`disk mode disabled
(prefs)`); Finder then has no disk to show even though the iPod enumerated, so
a player prepared for Finder setup must have no prefs or a non-zero 0x1F.

**One identity, four places.** The USB serial string, the FireWire GUID in
SysInfo and SysInfoExtended, and `/data/podium/firewire-guid` are the same
value (`000A2709203608FA` on the development player). The agent's
`New iPod device` id is that value ORed with `0x000A270002000000`
(`000A2709223608FA`), so a one-digit difference there is expected. The serial
number (`/data/podium/apple-serial`), model MA450, FamilyID 6 and
UpdaterFamilyID 20 match between SysInfo and the firmware's pages. The bridge keeps the pages it
served as `/run/podium/checkpoint-guest.xml` for this comparison.

Read it with `/usr/bin/log stream --info --predicate 'process BEGINSWITH
"AMPDevice"'` (in zsh, `log` alone is a builtin). A volume that mounts but is
never offered for syncing, with no `iPod disk appeared` line, had no client
connected; open Music and the agent replays every attached disk.

## 2. Power and the cable, and the FireWire screen

The 30-pin connector has two power inputs. USB carries data and power;
FireWire on these players only ever charged. They are distinct pins, and a
guest decides what is on the other end from them:

| Pin | Meaning | What this layer drives |
|---|---|---|
| L5 | USB power present (low) | low whenever there is external power |
| L4 | USB host attached (high) | high only while the bridge holds the port |
| L3 | FireWire power present (low) | never low: this board has no FireWire input |
| B0 | charging (low) | follows the battery state |

The earlier model drove L3 low on every external-power change so the plug-in
would appear sooner. The retail firmware then saw FireWire power and, with no
USB host yet on the port, took the connection for a FireWire one: it answered
with its "FireWire syncing is no longer supported" notice instead of mounting
as an iPod. That is the screen a Mac got. L3 is now always high, and a charger
alone reads as USB power with no host, which is what a wall charger is.

## 3. The guest's own USB, end to end

```
firmware --(controller registers)--> dev_arc.c --(queues, descriptors)-->
    usb_bridge.c --(/dev/raw-gadget)--> musb UDC --> computer
```

- `podium-usbd` sees a computer (`configured` on the UDC) while a guest runs.
  It stops Linux's gadget and MTP responder, writes `/run/podium-usb-bridge`,
  and gives the bridge up to 45 s.
- The bridge takes the controller and raises the cable. The controller model
  reports the connection in `PORTSC` at once, because that is how a device
  learns a host is there.
- The guest's driver initialises and sets `USBCMD.RUN`; only then does the
  bridge call the raw gadget's `RUN` and put the Y2 on the bus, so a computer
  never enumerates a guest that is not ready.
- Control requests, bulk endpoints and resets pass through unchanged. If the
  guest does not answer a request within 5 s, the bridge stalls it rather than
  inventing an answer.
- If the guest never sets `RUN`, never answers the computer, hits 6+ USB bus
  resets within 45 s, or encounters a bulk-IN transfer/babble error,
  `podium-usbd` tears down the bridge cleanly and falls back to `podium-msc`
  (`ipod` or `disk`) so the owner can still mount and sync. A bus reset the
  computer sends while it is probing is not a failure: once the guest's driver
  has reached `USBCMD.RUN` (it answered the cable), a reset loop is waited
  out, and only an unanswered guest falls back. `/data/podium/usb-linux-disk`
  skips the bridge directly.

Known limit (2026-12-04): the retail OS boots in the vPod and its own USB
stack enumerates on a Mac as `05ac:1209 iPod Video` (both configurations,
including the Mass Storage one), so the computer sees the guest's own
APM with `Apple_partition_map`, `Apple_MDFW` and the `IPOD` HFS+ volume,
not the disk-mode stand-in. The Mac mounted `disk5s3` at `/Volumes/IPOD`
(96 GiB free), wrote `Import/native-usb-test.txt`, read the same bytes
back, and ejected the disk; that is a completed native mount and write
through the guest. The Mac's earlier `fsck_hfs` needed several minutes and
the Y2's Wi-Fi listener stopped answering during the repair; it did not
come back after the eject, so a power cycle and a fresh SSH session are
still needed before a longer sync run. A Finder/iTunes database sync, a
large write, and the fixed runner's 31-byte-CBW-against-16 KiB-TD path are
not yet observed on hardware. The microSD
reserved space already carries the vPod (`/media/sd/.vpod`, 3.3 GB) and
Y2Linux (`/media/sd/.iridium`, 4.6 GB); `/data/podium` (144.5 MB) and
`/opt/iridium/desktop-ro` (198.4 MB) are still on internal storage.

Logs: `/data/podium/logs/usb-bridge.log` (the bridge, with each request and
endpoint maxpacket mapping), `/data/podium/logs/msc.log` (`podium-msc` SCSI/EVPD
Checkpoint activity), and `/data/podium/logs/usbd.log` (mode transitions).

### SSH while the guest owns the port

SSH does not depend on which path has the port: a second Dropbear on
`wlan0`'s current address is a separate listener from the platform's USB
one, so while the guest's own USB stack presents the iPod (retailOS or a
Rockbox fork) SSH over Wi-Fi keeps working, and only USB SSH goes away.
The watcher in `podium-flags` manages that listener (`ssh_usb_no` keeps
Wi-Fi only) and holds it down during a guest unless `wifi_ssh_guest` is
present; images built with `--ssh-on` carry that switch, `ssh_on` overrides
the gate, and `podium-powerlink` keeps Wi-Fi up on an idle guest when it is
present.

## 4. One library, several views

The library lives on the shared vPod drive, which is the same disk both
firmware families boot. There are two real, writable halves:

- `Music/` is the owner's free-range tree. Its folder and file names are kept,
  and the retail software reaches a file by its actual path.
- `iPod_Control/Music/` is where the retail software, Finder/iTunes and an MTP
  or disk-mode copy put their files.

`podium-library` scans both halves **in place** and writes one `iTunesDB` with
the real paths. Nothing is copied or renamed for the database. The same files
are what Rockbox scans and what `iridium-vpod` mounts for Reborn, the desktop
and MTP.

| View | Built by | Seen by |
|---|---|---|
| `Music/` (real, free-range) | the owner, MTP, disk mode | every experience |
| `iPod_Control/Music/` (real) | iTunes/Finder sync, MTP, disk mode | every experience |
| `iTunesDB` | `podium-library` | the retail firmware, iTunes and libgpod |
| `.rockbox` database | Rockbox's own scan of the same drive | Rockbox and its forks |
| `Artists/` and `Genres/` | `podium-library --views DIR` | the desktop and any file manager |
| `Synced from iTunes/` | `podium-library --views DIR` | the desktop: files under `iPod_Control/Music`, without a second copy |
| `Add-to-iPod/` | `podium-library --ingest DIR` | the owner: anything put here joins the free-range library |

The tag trees are symlinks on the Linux-side ext4 volume. They are an
organisation view, not a second store: deleting a link there does not delete
the track. Delete or rename in `Music/` or `iPod_Control/Music/` (or through
MTP/disk mode) to change the real file; the next scan updates `iTunesDB` and
the views. MTP exports the shared volume, not the tag trees; that remains a
future MTP storage.

### 4.1 Which disk a guest boots

A card's vPod partition is a whole iPod disk: its own partition table, the
firmware partition and a data volume that can begin at sector 0 (a bare
volume) or at sector 32768 (the usual whole-disk layout). `podium-drive
path` used to look only for FAT at sector 0, so the card's real 96 GB volume
was reported as absent and both guests fell back to the small folder disk.
It now detects vfat or hfsplus at either base. `iridium-vpod sync` scans the
volume, moves `/media/sd/Music` onto it on the first shared-library start
(one copy), writes `iTunesDB`, and marks `/data/podium/drive-in-use` only
after a successful build. It touches `/data/podium/vpod-sync.stamp` before the
first write, so a failed or interrupted sync still invalidates a guest
snapshot; the drive's own block-device mtime cannot show those writes.
`podium-emulator` then gives both retailOS and Rockbox the real drive, so the
USB capacity is the same in both.

While that first sync runs, a newly started guest keeps the generated folder
disk; it is a safe fallback, not a second library. The next guest start uses
the prepared drive.

```sh
# Rebuild the database and tag views on the mounted shared volume.
/usr/bin/iridium-library sync

# Inspect the real drive from Linux.
/usr/bin/podium-drive path
/usr/bin/podium-drive fs
```

### 4.2 Mac-formatted drives

The release kernel has no HFS+ support. `hfsplus.ko` is built with the same
vermagic as the player kernel and loaded by `S90conduit`; `iridium-vpod` then
mounts an HFS+ data volume for Linux, Reborn, the desktop and MTP. Disk
Utility/Finder/iTunes can format and sync that volume while the player is in
disk mode, and the Linux side sees the same files.

A Mac-formatted iPod is not only a map and an HFS+ volume. RetailOS expects
the three-part Apple Partition Map layout: the map, an `Apple_MDFW` firmware
partition at sector 63, and the HFS+ data volume as the third map entry. Disk
Utility's `Apple Partition Map` scheme leaves out the firmware entry, and
then the retail software resets in its disk driver before drawing a frame.
`podium-drive prepare-apm` adds exactly that entry and the installed
`/data/podium/guest/firmware.bin`; it preserves the HFS+ partition's start,
length and bytes, writes a backup of the map under
`/data/podium/logs/apm-before.bin`, and is idempotent. `S90conduit` runs it at
boot, and `podium-emulator` runs it before a guest opens the drive, so a Mac
format followed by an eject and immediate launch is covered too. The command
refuses a non-APM drive and a map with more than four entries rather than
rewriting a layout it does not understand.

Rockbox has no HFS+ driver. For a Mac-formatted drive the front end mounts
the volume read-only and builds Rockbox's usual FAT view from it, with the
volume's size passed through to the virtual disk. Rockbox can play the
library and the USB capacity matches, but its writes stay in the runtime
overlay and are not written back into HFS+. Use FAT32 when Rockbox has to
write, or when the Mac must see Rockbox's own changes.

## 5. Status

| Piece | State |
|---|---|
| Linux disk mode with a per-model Apple identity | working on the device for disk access; no host sync was observed in the 2026-12-05 pass (current evidence above) |
| The database's shape | current device copy parses as native `0x0d`, 148 tracks, sha256 `206d7ee1...`; `firmware/poc/tests/test-itunesdb.sh` passed on 2026-12-05 |
| Identity profiles (`video` … `nano5`) | live: `auto` follows the installed Video 5.5G (`0x1209`, MA450, UpdaterFamilyID 20 from its Checkpoint); the serial names the model, the GUID is stable across models |
| Power model without FireWire | in this tree; fixes the retail firmware's FireWire notice (not yet re-tested on hardware) |
| Guest's own USB: controller model and bridge | Historical 2026-12-04 (not a sync): live, the guest answered the Mac's device, config and string descriptors, both mass-storage endpoints (0x82/0x01) enabled, its SCSI disk served repeated 64-block READ(10) phases with no status-1 CSW after the runner's TD walk became `ARC_TD_MAX` (4096), and the Mac mounted the HFS+ volume, wrote and read a file through it, then ejected the disk. The Y2 was power-cycled and the `7a15...` runner enumerated again on 2026-12-04 (five SCSI commands served) before the cable dropped. Cable-out now tears down the guest's USB interrupt and transfer state (`arc_disconnect`), so the old "Do not disconnect" spin and 64 kHz IRQ storm do not recur; the thermal guard caps the guest at 1.04 GHz. A Finder/iTunes database sync and the 16 KiB write phase are still unverified |
| The firmware's own Connected / Do not disconnect screens | Historical 2026-12-04 (not a sync): retailOS draws its own Do not disconnect screen while the Mac owns the disk, and the Mac lists the guest's APM as `Apple_partition_map`, `Apple_MDFW` and `Apple_HFS IPOD`. The Mac then ran `fsck_hfs -y` on the dirty HFS+ volume; it completed with `The volume IPOD appears to be OK`, mounted `/Volumes/IPOD`, wrote and read back a file, and ejected the disk. The Y2's Wi-Fi stopped answering during the repair; a Finder/iTunes database sync and a large write are not verified |
| Rockbox USB storage / HID mode | Rockbox owns the same port when its driver runs; its screen and mass-storage class depend on the same bridge |
| Tag tree and drop-folder ingest | in this tree; exercised on a workstation |
| One owner of the controller (`podium-port`) | in this tree; its own test passes on a workstation, not yet exercised on the player |
| The connection choices (computer, charger, iAP dock, iAP cable, USB audio) | store and gate correctly in `test-present`; the daemons read them, not yet run on the player |
| The accessory UART relay (`podium-iap`) | frame validation and byte-for-byte relay pass on a workstation; an adapted cable has not been tried |

What has been checked on the player: the identity view and the runner's
handoff (video55/MA450, serial `8K729182V9R`, GUID `000A2709203608FA`). The
volume's HFS+ `iPod_Control/Device/SysInfo` and `SysInfoExtended` carry the
same model, serial, FamilyID 6 and UpdaterFamilyID 20 as the guest's
Checkpoint; the USB attach and `iridium-vpod sync` keep that record matching
the guest's model (`refresh-identity` can rewrite it manually; the conduit no
longer calls it at launch, because the write drops the guest snapshot). On 2026-12-03 20:51 the
guest answered the host's device, config and string descriptors with both
mass-storage endpoints enabled. On 2026-12-04 the retail guest reached its
own Do not disconnect screen, a Mac listed the guest's APM with the new
`Apple_MDFW` entry and the `IPOD` HFS+ volume, and the guest served the
Mac's 32 KiB reads without a status-1 CSW after the TD-walk fix. The Mac's
`fsck_hfs` then completed with `The volume IPOD appears to be OK`; the Mac
mounted `disk5s3` at `/Volumes/IPOD`, wrote
`Import/native-usb-test.txt`, read it back (`md5
5a3387113226f7671bf1c548efd0edaf`), and ejected `disk5`. The Y2's Wi-Fi
and SSH stopped answering during the repair and did not return after the
eject; it was power-cycled, and the same `7a15...` runner enumerated again on
2026-12-04 before its cable dropped, so the volume's on-player copy still was
not re-read over SSH. The HFS+ APM layout, native READ path, mount and a
small native write are therefore confirmed; a Finder/iTunes DB sync and a
16 KiB write remain open. The ARM programs build from source
(`tools/build-poc.sh`); their behaviour on the player is the missing half.

## 6. When the computer does not show the iPod

The port has one owner: while a guest runs, the firmware's own USB stack is
what the computer enumerates, and the layer never adds a function of its own
(no network adapter, no second disk). Two things go wrong most often.

**The port is still set to another role.** A charger, an iAP dock or USB audio
choice leaves no mass-storage interface for a computer to mount. Quick Menu >
Connect to computer sets the port to the guest's own USB in one press and
clears the Linux disk-mode override (`/data/podium/usb-linux-disk`) that would
otherwise present a generic drive instead of an iPod. The USB connection page
keeps the other roles for when they are wanted.

**The Mac's connection agent has not run.** Finder and Music discover an iPod
through Disk Arbitration, which starts when one of them looks at the port. If
the player does not appear in Finder, open Music, or the TV app for video, and
leave it in front for a few seconds; the device appears without a replug. A
computer that already saw the device and ejected it needs the cable put back,
because an ejected volume is not re-scanned by itself.

Eject before unplugging. A pull without an eject leaves the HFS+ volume's
"unmounted" bit clear, and a Mac then repairs the whole library the next time
it attaches — minutes of `fsck_hfs` instead of an immediate mount. The player
repairs that flag itself at the next guest launch (`podium-drive check`, which
runs `fsck.hfsplus -q` and `-fy` only when the volume is dirty), and again
when Linux disk mode ends, so a single pull costs one launch rather than every
host. The volume is journaled HFS+ on a Mac-formatted drive, which this kernel
mounts read-only; the repair therefore runs on the raw volume, never through a
mount.

Never use `udisksctl power-off`: it switches the computer's USB port off, and
the player only comes back after a replug.

### Host check for the guest's own USB

The guest path needs a computer on the cable; it cannot be exercised from the
player alone. Start a retailOS guest with the cable in, then on the computer:

```sh
lsusb -d 05ac: ; lsblk -o NAME,SIZE,LABEL,MODEL
sudo sg_raw /dev/sdX 12 00 00 00 24 00                 # INQUIRY, 36 bytes
sudo sg_raw /dev/sdX 25 00 00 00 00 00 00 00 00 00     # READ CAPACITY(10)
```

A capacity of zero or a `GET_DESCRIPTOR` timeout in
`/data/podium/logs/usb-bridge.log` means the guest's USB task did not finish
enumeration; restart the guest with the cable in, then compare
`iPod_Control/Device/SysInfo`'s `ModelNumStr` with `podium-usb identity show`,
mount the volume read-only, write one file into `Import/`, and eject with
`eject /dev/sdX`. Do not use `udisksctl power-off`: it switches the computer's
port off and the player only returns after a replug. The cable was in on 2026-12-03 20:51 and the guest enumerated, but this
Linux desktop's `lsusb -d 05ac:` was empty, so the cable is on the Mac.
macOS Disk Arbitration and `fsck_hfs` generated the SCSI traffic described
above; the `sg_raw` commands themselves were not run from this desktop.
Power-cycle the Y2 first if the Wi-Fi listener is gone, then run the
commands from the host on the cable.
