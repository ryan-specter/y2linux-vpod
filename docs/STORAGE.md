# The microSD card: Y2Linux and the vPod drive

The card has two partitions:

1. **Y2Linux** (FAT32, label `Y2`, mounted at `/media/sd`): files shared
   over MTP, Reborn's music, IPSWs to install, and the desktop's **apps
   volume** (`.iridium/apps.img`, an ext4 file mounted at `/opt/apps` in the
   desktop) for programs too big for the internal storage, such as Firefox.
2. **The vPod drive** (type `0xda`): a whole iPod disk, its own partition
   table, the firmware partition (sector 63) and the FAT32 volume that
   iTunes, the iPod software and Rockbox use, 16 MB in.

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
