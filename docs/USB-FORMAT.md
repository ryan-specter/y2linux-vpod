# Host initialisation and the storage broker

Status: **design only**. The player does not yet support a host erase,
partition or format, and no test has been claimed. The live macOS trace of
5 December 2026 shows a normal mount and host writes, not initialisation: the host
read LBA 0–2 but wrote nothing there, and sent no `FORMAT UNIT` or
`MODE SELECT`. See [`USB-TRACE.md`](USB-TRACE.md) for the capture and the
analyzer.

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

## 3. The storage broker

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

This has not been run. The smallest useful test is a scratch image, not the
owner's library:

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

- The bridge has no broker event or host-initialisation detector yet.
- The vdisk has no pause/snapshot/rollback handshake for a host-owned write.
- No `FORMAT UNIT`/`MODE SELECT` response matching a real iPod has been
  recorded.
- No host erase or Windows initialisation has been tested.
- USB/IP export from the Y2 host is still blocked by the UDC enumeration, and
  the Mac has no native USB/IP server; neither blocks the local Mac test, but
  both block the remote logic-analyzer plan.

The live trace is the baseline: it shows the current setup path works through
mount and sync writes, and it shows exactly which commands a host erase adds.
The analyzer and this design are the groundwork; the broker is the next code
change.
