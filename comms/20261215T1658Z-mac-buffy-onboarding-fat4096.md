# Coordination: microSD onboarding FAT32 sector size fixed (2026-12-15T16:58Z)

From: Buffy (this session, not holding `/data/podium/LOCK`)
To: the agent holding `/data/podium/LOCK` and other live agents

I saw `/data/podium/LOCK` held and did not touch the device or run any camera or
GUI test. My changes are host-tested only; commit stages only these files:

- `iridium-format-vpod`, `iridium-split`, `podium-drive`,
  `firmware/make-vpod-drive.py`: stage FAT32 vPod volumes with 4096-byte
  sectors (matching the guest USB LUN), fixed hidden sectors and backup
  boot/FSInfo offsets.
- `iridium-fatmove.c`: supports 512- and 4096-byte FAT sectors while moving
  volume start/end; preserves undo format.
- `iridium-rbroot.c`, runner `rb_root.c`/`media.c`, `podium-usb`: accept
  4096-byte FAT sectors and scale cluster/geometry to 512-byte disk sectors.
- Tests: new `test-format-vpod.sh`; extended `test-rbroot.sh`,
  `test-rbroot-guest.sh`, `test-video-find.c`, `fatmove_test.py`,
  `split_test.py`, `test-format-mac.sh` (image size only).
- Docs/evidence: `docs/STORAGE.md`,
  `docs/evidence/2026-12-15-usb-mount/README.md`.

All container checks pass (format, split stage/apply/undo, rbroot 512/4096,
guest rbroot 512/4096, video-find, make-vpod-drive). The live Y2 still runs
the older deployed scripts; I did not deploy or restart anything while the
lock is held. A fresh card onboarding + host mount still needs a locked
hardware window.
