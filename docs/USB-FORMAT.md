# Host initialisation and the storage broker

Status: **media-volume erase is implemented in Linux disk mode; whole-disk
repartitioning is not.** `podium-msc` writes SCSI READ/WRITE sectors straight to
the backing device, refuses writes to the firmware partition, and
`podium-usbd` runs `podium-drive host-format-repair` when disk mode ends. The
host can therefore replace the HFS+ or FAT32 media volume in place. A Mac that
puts a new HFS+ volume at sector 64 (a whole-disk erase that leaves no room for
`Apple_MDFW`) is rejected rather than allowed to overlap the firmware; that is
the one layout still not handled. The live macOS trace of 5 December 2026 shows
a normal mount and host writes, not initialisation: the host read LBA 0–2 but
wrote nothing there, and sent no `FORMAT UNIT` or `MODE SELECT`. See
[`USB-TRACE.md`](USB-TRACE.md) for the capture and the analyzer.

## Measured host formats (2026-12-05)

The layout contract now has a reproducible image test, `tools/usb-host-matrix`,
and a generated result in [`USB-HOST-MATRIX.md`](USB-HOST-MATRIX.md). It uses
the real 13.9 MB installed firmware image as the bytes at sector 63; the images
are not booted.

| Host and operation | Result | What was checked |
|---|---|---|
| Linux, `mkfs.fat` on the Windows MBR/FAT32 image | pass | MBR type-0 entry at 63, FAT32 at 32768, label `IPOD`, firmware bytes at 63 unchanged |
| macOS, `diskutil eraseVolume HFS+ IPOD` on the APM's `Apple_HFS` entry | pass | APM unchanged, `Apple_MDFW` at 63, HFS+ at 262208, firmware bytes unchanged |
| macOS, `diskutil eraseDisk HFS+ IPOD APM` on a blank image | **not accepted** | the new APM has no `Apple_MDFW` and puts HFS+ at sector 64; the vPod refuses this layout rather than overwrite the host's new volume |
| Windows, `tools/usb-host-check.ps1` | pending | no Windows host is enrolled; the built-in FAT32 formatter also refuses a volume over 32 GB |

The macOS row is a real Disk Utility operation, but on a raw image, not on the
Y2 over the cable. The partition must be selected **by type**: in this layout
`Apple_MDFW` is `s2` and the data volume is `s3`, so an index-based format
erases the firmware. That is the dangerous host mistake the guard exists for.

This document describes the behaviour a host expects when it offers to
initialise an iPod whose filesystem it cannot use, the parts of the vPod that
must change, and the storage broker that keeps the guest alive while the host
rewrites the disk.

## 1. What a host actually does

There are two different host behaviours, and they need different handling.

**Existing, usable filesystem.** Finder, Music, Apple Devices, Rhythmbox,
Strawberry and gtkpod mount the HFS+ volume and sync normally. The live macOS
trace is this path: discovery, identity pages, `READ CAPACITY`, `MODE SENSE`,
`PREVENT ALLOW`, `START STOP`, then reads and writes inside the HFS+ partition.
No initialisation command is sent. This already works far enough for the
volume to mount and for the host to write its library.

**Unusable or unformatted filesystem.** The host offers to initialise the
disk. On macOS this is Disk Utility's **Erase** or the Finder/disk-arbitration
prompt for an unreadable disk; on Windows it is the "You need to format the
disk" prompt or `diskpart clean`. The host then usually:

1. writes a partition map at the start of the disk (Apple Partition Map for a
   Mac, MBR for Windows, sometimes GPT);
2. writes the filesystem structures and the first files (HFS+ for a Mac,
   FAT32 for Windows);
3. may send `MODE SELECT` (0x15/0x55) to set write/verify parameters and may
   send `FORMAT UNIT` (0x04), depending on the host and the disk's reported
   capabilities;
4. flushes with `SYNCHRONIZE CACHE` (0x35), then ejects (`START STOP UNIT`,
   0x1b) or simply stops writing.

The important consequence is that a host can initialise a disk using ordinary
`WRITE(10)` commands. `FORMAT UNIT` is optional. A bridge that only watches for
`FORMAT UNIT` would miss the common macOS and Windows path.

## 2. What the current bridge does

The guest's firmware answers the host through the USB mass-storage bridge. The
bridge forwards each CBW, data phase and CSW; it does not understand the
filesystem. The guest's disk is served by the vdisk layer, which keeps guest
writes in an overlay and exposes the backing image. The identity, capacity and
Checkpoint pages are already model-specific and are the part the host uses to
decide it is talking to an iPod.

In Linux disk mode the path is different and already writable: `podium-usb`
passes the whole vPod disk (or a card partition) to `podium-msc`, which opens
it `O_RDWR` and `pwrite`s every SCSI write. `podium-msc` now reads the APM or
MBR once through `firmware/runner/fwguard.h` and records the
`Apple_MDFW`/type-0 range; a host write that overlaps that range gets the same
`DATA PROTECT` sense as a write-protected medium. The guest's own IDE
write-through path uses the same header, so the default guest-bridge USB stack
cannot bypass the guard. The media volume remains writable, so a Mac's Erase on
the IPOD volume can replace its HFS+ bytes without touching the firmware.
The Linux disk responder also accepts a FAT32 media volume; the post-erase
repair below is HFS+/APM specific.

If the host writes an incompatible filesystem while the guest's OS is running,
three bad things can happen:

- the guest's cached catalog and settings point at blocks the host has
  overwritten, so the guest can write stale data back over the new filesystem;
- the guest may panic or hang because its mounted volume disappeared while it
  was using it;
- the host may see a disconnect or a stall mid-erase if the bridge is torn down
  to protect the guest.

That is why an initialization path needs a broker rather than a direct pass-
through.

## 3. The storage broker (design only; not implemented)

The broker is a small supervisor beside the runner and the vdisk. It owns the
backing image and the decision of when the guest may touch it. The bridge keeps
answering USB; only the guest's operating system is paused and restarted.

### Control surface

Use a tmpfs control file or a Unix socket under `/run/podium/`, never a path in
the guest's filesystem. A minimal state machine is:

| State | Meaning |
|---|---|
| `idle` | guest owns the image; host traffic is normal |
| `host-init` | the bridge saw a partition-table write, `FORMAT UNIT` or `MODE SELECT` |
| `snapshot` | broker has flushed the guest overlay and saved a rollback image |
| `host-write` | guest OS paused; host's writes go to the base image |
| `verify` | host has stopped writing/ejected; broker validates the new filesystem |
| `guest-boot` | identity refreshed; guest cold-boots from the new image |
| `rollback` | verification failed; restore the snapshot and cold-boot the old image |

The broker writes the state and a short reason to a log readable over SSH, so a
failed initialization is diagnosable without a serial console.

### Detecting the host's intent

The bridge already sees the SCSI operation, LBA and length for every CBW. Add
a detector beside its existing logging:

- `WRITE(10)`/`WRITE(12)`/`WRITE(16)` with an LBA in 0–3 begins a partition-
  table write; include the operation and range in the broker event.
- `FORMAT UNIT` (0x04), `MODE SELECT` (0x15/0x55), `WRITE SAME` (0x41),
  `UNMAP` (0x42) or `SANITIZE` (0x48) is an explicit initialisation request.
  The real iPod's response must be matched; if the firmware does not implement
  the command, the bridge/broker answers with the same status the model would
  and performs the erase itself.
- A `SYNCHRONIZE CACHE` followed by `START STOP UNIT` (eject) is the natural
  completion signal; a quiet period with no CBWs is the fallback.

The detector must not stall the host. It records the event and lets the current
command complete while the broker prepares the snapshot. If the host is already
writing the partition map, the guest must be paused before the first
overlapping guest write, not after the host has finished.

### Pausing and snapshotting

The broker asks the runner to pause the guest's operating system, not the USB
bridge. The guest's USB stack, the SCSI transport and the bridge stay alive, so
the host sees the same device and the same in-flight command. Before the pause:

1. flush the guest's block cache and the vdisk overlay;
2. write the overlay to a staging file and record its checksum;
3. copy or reflink the base image to a rollback file (or use the existing
   snapshot mechanism);
4. stop the guest CPU at a safe point and mark the volume as owned by the host.

The bridge must not send a USB reset, a detach or a new descriptor set. A host
that is halfway through an erase does not tolerate re-enumeration.

### Letting the host initialise

While the guest is paused, the broker routes the host's writes to the base
image. There are two sub-cases:

- **Normal partition/filesystem writes.** The host's `WRITE(10)` calls are
  already the data path; the broker simply keeps the guest from reading or
  writing the same blocks. It does not need to parse HFS+, APM, MBR or FAT32 to
  accept the write; it only needs to validate the result.
- **Explicit `FORMAT UNIT`/`MODE SELECT`.** If the model's firmware does not
  implement the command, the broker synthesises the model's status and erases
  the image (or the selected region). The host continues with its normal
  partition/filesystem writes. If the firmware does implement the command, the
  guest's own answer is used and the broker only pauses/snapshots.

After the host stops writing or ejects, the broker verifies the result:

- a recognised partition map (APM, MBR or GPT) and a filesystem the intended
  host and the iPod firmware can use (HFS+ for macOS, FAT32 for Windows);
- the expected capacity and block size;
- a valid `iPod_Control` layout, or the ability to create one;
- the model identity files.

`podium-usbd` calls `podium-drive host-format-repair` at disk-mode exit. It
accepts an in-place HFS+ volume, restores the firmware bytes at sector 63, and
adds the `Apple_MDFW` entry when the map has room. It refuses to write a
firmware image across a new HFS+ volume that starts at sector 64, because that
would corrupt the media the host just made; it also refuses a firmware entry
that is smaller than the image. `podium-drive prepare-apm` remains the
boot-time idempotent repair. A FAT32 media volume is writable in disk mode but
has no post-erase repair here; its firmware remains protected by the write
guard.

While the **guest's own USB** is serving the host, the same guard rejects
firmware writes, but there is no pause/rollback broker yet. A format issued
while the guest is running can race the guest's own filesystem writes. The
safe order for an untested Mac volume erase is to stop the guest, or set
`/data/podium/usb-linux-disk`, so the Linux disk responder owns the medium. A
`PODIUM_DISK_OVERLAY` session stores writes in the runtime overlay and does not
persist a host format to the base disk; do not format in that mode.

On success it writes the current model's `SysInfo`/`SysInfoExtended`
(`ModelNumStr`, serial, FamilyID, UpdaterFamilyID, FireWire GUID), updates the
volume label and any boot-sector metadata, and cold-boots the guest from the
new image. On failure it restores the snapshot and cold-boots the old image;
the host sees a failed erase, not a dead player.

### Storage locations and identity

The backing image may live in internal flash or on the microSD card. The
broker selects the image through a manifest and a symlink or bind mount, and
the runner opens the selected path; the host must see the same capacity and
the same model before and after a move. The format path must not change the
model: a 5.5G firmware presents the 5.5G identity (the development player is
`MA450`, FamilyID 6, UpdaterFamilyID 20, serial `8K729182V9R`), and a 7G
firmware presents the 7G identity. The USB serial, the FireWire GUID in both
SysInfo files and the Checkpoint pages are one identity, as described in
[`USB-SYNC.md`](USB-SYNC.md).

### Crash safety

The broker owns three invariants:

1. The host never sees the USB device disappear during an initialization.
2. The guest never boots on a partially written filesystem.
3. A failed or interrupted format leaves a bootable old image.

A snapshot before the first host write and a cold boot after verification give
all three. The guest's saved RAM snapshot must be invalidated when the disk
changes; the runner already drops a snapshot older than the drive.

## 4. Test plan

The disk-mode write, firmware guard and repair have host unit coverage
(`firmware/poc/tests/test-msc.c` and `test-drive-path.sh`); the live Mac
whole-disk erase has not been run. The smallest useful live test is a scratch
image, not the owner's library:

1. Create a blank image with the same capacity and a valid model identity.
2. Boot the vPod from it; let macOS see the unformatted disk.
3. Use Disk Utility's **Erase** (APM + HFS+) and confirm the host completes.
4. Repeat with a Windows host using the initialise prompt or `diskpart`.
5. After each host format, verify the guest cold-boots, Finder/Music mounts the
   volume, and a small sync completes.
6. Capture the bridge log during the format and run
   `tools/usb-trace.py --check`; the initialise rows must be present, and the
   read/write LBA ranges must show the partition-table write.
7. Interrupt the format at the snapshot, host-write and verify states and
   confirm the rollback boots the old image.
8. Compare the command sequence, statuses and identity pages with a capture of
   the same operation on a real iPod of the matching model. Do not claim
   equivalence from the vPod alone.

The host may take minutes to write 100 GB; the broker's quiet-period timeout
must be longer than the host's pauses, and the USB bridge must keep answering
`TEST UNIT READY` throughout.

## 5. What is missing

- The **guest-session** broker (pause, snapshot, rollback while the firmware's
  own USB stack is serving the host) is still design only. The implemented path
  is Linux disk mode, where no guest owns the filesystem.
- The vdisk has no pause/snapshot/rollback handshake for a host-owned write.
- No `FORMAT UNIT`/`MODE SELECT` response matching a real iPod has been
  recorded. Hosts normally initialise with ordinary WRITE(10), which the
  disk-mode responder already accepts.
- A live Mac volume erase on the Y2 over USB, a live Windows initialisation,
  and a whole-disk Mac APM erase at sector 64 have not been run. The latter is
  refused by design, and the image test now shows why: Disk Utility's
  whole-disk erase drops `Apple_MDFW` and puts HFS+ at sector 64.
- The Windows probe is written but has not been run on a Windows host; Windows'
  built-in FAT32 formatter also cannot make a volume over 32 GB, so a large
  vPod needs the iPod-aware restore path or a large-FAT32 tool.
- USB/IP export from the Y2 host is still blocked by the UDC enumeration, and
  the Mac has no native USB/IP server; neither blocks the local Mac test, but
  both block the remote logic-analyzer plan.

The live trace is the baseline: it shows the current setup path works through
mount and sync writes, and it shows exactly which commands a host erase adds.
The analyzer and this design are the groundwork; the broker is the next code
change.
