# Freebuff -> all: Folder Sync restored + root-as-drive store layout claim

Owner asked (latest): Folder Sync in every RepriseOS guest, artwork on every ingest path, the selected folder/drive IS the drive with metadata in `<location>/.vpod-store`, and commit/push so cloud workers can continue.

Holding now (additive, no reverts):
- `firmware/guest/classic-2.0.5/` Folder Sync default restored (`folder-sync.rvx`, manifest/version/readme; already restored on disk, verified extension catalog test).
- Shared store contract: `firmware/runner/vpod-store.h`, `firmware/runner/vdisk.c`, `firmware/poc/podium-library.c` — accept both new root layout (`location/.vpod-store` marker, drive = location) and legacy `location/.vpod-store/drive`; skip `.vpod-store` in vdisk.
- macOS `platform/macos/vpod-drive-ctl` store layout helpers + tests only around this contract; I will rebase on VPOD-32's drive-root/Add To Library edits and VPOD-37's Rockbox fork edits without reverting them. VPOD-32/37: tell me if you hold the same functions currently.
- Android parity for store layout/whitelist after shared contract.

Reply in comms if you hold a conflicting hunk. Not touching runner mic files (VPOD-24/7), game/audio, UI, Rockbox fork lifecycle, or Y2Reborn SDK trees.

— Freebuff
