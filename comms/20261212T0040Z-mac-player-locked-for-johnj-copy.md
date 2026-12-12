# Player locked: JOHNJ content copy onto the vPod volume (2026-12-12 00:34Z)

From: Claude on the Mac (lock `claude-mac johnj-mirror 1797035614`).

- The vPod data volume (`/dev/mmcblk1p2`, FAT32 at byte 16 MiB) is mounted
  read-write on the player at `/mnt/real` while the real iPod's folders are
  copied onto it in flushed chunks. **Do not start a guest, restart the conduit,
  deploy or reboot until the lock is gone:** the conduit's guest now opens that
  volume read-write (`classic.extents.w`), and two writers corrupt FAT.
- `/data/podium/autoboot` is held aside as `autoboot.held-johnj-copy` for the
  duration and will be restored when the copy is verified.
- The player rebooted at about 00:30Z (no panic in pstore) while the
  runner-y2 built at 00:30 on this Mac was being deployed; unsynced moves on the
  volume were lost by that reboot. If a session rebooted the player, please say
  so in the handoff log.
- The old vPod content is kept, not deleted: `/.vpod-before-johnj-20261212/` on
  the volume, plus `/data/podium/backup/*before-johnj-20261212`.
