# The storage model: one ATA bridge, many volumes

Status: 2026-12-14, revision 6. Owner decision at 17:25Z: **the product is an
iPod Classic guest**. The guest sees one ATA disk. That disk is a simulated
physical volume whose partitions sit at their real offsets. There is no NAND
path and no second storage driver. This page replaces the earlier NAND/Nano 3G
page; the NAND verdict survives as §5.

Grades: **M** measured, **T** host test, **C** code or binary read, **W** public
documentation, **U** unknown.

---

## 1. What the guest gets

The guest owns its filesystem, partition table, iTunes database and Rockbox
configuration. The HAL owns sectors. That boundary is the whole design.

| The guest does | The HAL answers |
|---|---|
| Read the task file, poll status | Command, LBA, count, error and DRQ bits in the same order as CE-ATA |
| IDENTIFY DEVICE | 512-byte logical sectors, LBA48, model and serial strings, UDMA mode |
| Power-up / spin-up sequence | Completion without a mechanical delay |
| Read and write sectors, flush | Bytes at the LBA the guest asked for, or a defined error |
| Mount MBR, APM, FAT32 or HFS+ | Nothing: the bytes are the guest's own |

Window: ATA/CE-ATA at `0x38700000` (`09-device-map.md`, `02-firmware-matrix.md`).
Completion raises IRQ 29 (`03-rockbox-internals.md`). Logical sector size stays
**512**. A guest may use 4096-byte blocks above that; the model never changes
the number it reports (`s5l8702.c` comment at `88-92`).

---

## 2. The volumes we present

One image, one disk, fixed offsets. The same image can live on the SD card, in a
file on the Y2, on a USB stick or in RAM; the guest cannot tell, and must not be
able to.

| Region | Where it starts | What the guest finds |
|---|---|---|
| Whole disk | LBA 0 | MBR (`0xAA55` at `0x1FE`), or APM for an HFS+ volume |
| Firmware partition | first entry with type `0x00` or `0x3F` | `]ih[` at `+0x100`, resource volume with 40-byte image entries (`!ATA`, `NAND`) |
| Data partition | next entry (FAT32 `0x0B`/`0x0C`, or HFS+ `0xAF`) | `iPod_Control/`, `/.rockbox`, `Photos/`, `Recordings/` |
| Rockbox view | inside the data partition | `/.rockbox-<id>` mapped to `/.rockbox` at the directory entry level (`rb_root.c`) |

Rules:

1. **The image is the contract.** A partition may move only when the guest is
   stopped and the image is copied whole. Never rewrite an offset under a
   running guest.
2. **One writer.** The guest or the host, never both. The host path takes
   `/data/podium/LOCK`, stops the guest, writes, verifies, resumes.
3. **Identity is one value.** The serial in the USB descriptor, `SysInfo`, the
   plist and the guest's own SysCfg are the same FireWire GUID. A mismatch is an
   empty library, not an error dialog.
4. **The guest's database stays the guest's.** `podium-library` and `sign-db.py`
   re-sign; they do not rewrite tags in place.
5. **No hidden second disk.** One LUN, one capacity, one block size per
   identity profile (4096 for Classic, 2048 for 5G).

### Host folder drives and the shared store (2026-12-31, updated 2027-01-01)

On computer and phone hosts the drive is a folder rendered as FAT32 by `vdisk`.
The store contract (`docs/STORAGE-UNIFIED.md`) is:

- **The chosen folder/card is the drive.** The user picks a dedicated folder or
  card; vPod keeps its marker and manifest in `<location>/.vpod-store/` inside
  it, and `.vpod-store` is hidden from the guest. Older
  `<location>/.vpod-store/drive` installs stay supported through the same
  marker. Do not choose a Music library folder as the vPod drive; additions
  use Imports or Wi-Fi sync (planned, `22-itunes-wifi-sync.md`).
- **Native libraries are adopted.** A drive synced by iTunes, Finder, Apple
  Devices or libgpod keeps its own `iTunesDB`, `ArtworkDB`/`.ithmb` covers,
  `SysInfo` and play counts; later imports merge into the native database and
  artwork works on every ingest path (`4ebf789c`, `test-native-library.sh`).
- **Real iPod Classic in disk mode.** When a real iPod Classic in disk mode is
  chosen as the drive, vPod uses its disk directly so guest changes land on
  the iPod's own disk. Never write to a real iPod during tests; use synthetic
  drives.
- **RepriseOS Folder Sync is a default extension** in every guest again, so
  MP3s in the selected vPod folder can be synced from the guest.

---

## 3. The three presentations of the same bytes

| Path | Who owns the disk | What the host sees |
|---|---|---|
| Guest CE-ATA | the guest | the guest's own screens and database |
| Linux disk mode (`podium-msc`) | the Y2 | a real iPod identity, Mac mounts it read-write (M) |
| Host sync broker | the host, guest stopped | files, `iTunesDB`, artwork; then resume |

These are not three disks. They are three doors into one image. A change to the
image through any door must be visible through the other two on the next boot.
The gate is a round trip: host writes a file, guest lists it, host reads the
guest's play count back.

The mount gate is the guest's own `iTunesPrefs` byte `0x1F`, not the filesystem
(`05-sync-and-library.md` §1.2). A volume with no `iTunesPrefs` mounts but the
host agent may eject it as "disk mode disabled".

---

## 4. What is open

| Item | Row | Gate |
|---|---|---|
| Guest media arbiter releases TEST UNIT READY | S2.3 | no host impersonation, one attach, one log |
| `iTunesPrefs` exists and says disk use | S2.6 | macOS keeps the volume mounted |
| One database hash algorithm | S2.1 | known-good and known-bad control |
| One real Finder sync of a track, then a playlist | S2.7 | guest plays the synced track |
| USB passthrough switch, on by default | U2.1 | both states change the next attach |
| Two writers never overlap | S2.5 | 20 stop-write-resume cycles, no corruption |

---

## 5. Why there is no NAND mode

The 2020 Hackaday project (`#173985`) swaps the **Nano 3G** NAND and patches the
Nano's flash-ID table and FTL geometry. It does not touch the Classic, and it
cannot lift a Classic limit.

| Claim | Verdict | Evidence |
|---|---|---|
| The Classic image container knows a `NAND` tag | yes | `C`: 40-byte image entries at `0x806ec1c`, tag at `+0x00` |
| The Classic storage stack has a NAND driver | **no** | `C`: ATA `0x38700000` and CE-ATA `0x38A00000`; no FMI/VFL driver. `"NAND FLASH DRIVE"` is a 32 MiB stub |
| A NAND mode would raise the library limit or boot faster | **no** | `C`: the cap is the 64 MiB DRAM arena; the ATA model has no spin-up or seek delay (design property, not a measurement) |

Parked by owner decision: the Nano 3G guest, the NAND FMI model and the
Classic-as-AES-oracle test. They stay out of the plan until the Classic
acceptance list is green. The knowledge is recorded here so nobody re-derives
it; it is not a work item.

The real boot-time work is elsewhere: fewer cold caches, no re-import on launch,
and the guard that restarts a wedged guest (T0.16, T0.19, P6.3).
