# 2026-12-19 HFS+/FAT32 drive labels, microSD README and r10

## Result

Built first-install package r10:

- Folder: `firmware/out/Iridium-1.0.0-beta.9.3.53-r10-first-flash/`
- Archive: `firmware/out/Iridium-1.0.0-beta.9.3.53-r10-first-flash.zip`
- Archive size: **195,173,775 bytes**
- Archive SHA-256:
  `03746e0855236094c37135581ccfdbfad44d932d30a230f08abc1063e02511d5`
- Image SHA-256:
  - `Y2ROOT.img`: `4ec1b6c9a0f2f111edd13b47ce0638049ec86605dd0fc8ca717bb3755045f2a0`
  - `Y2DATA.img`: `87b146ce81fc7e3d61e65766d2dc6b6b687e2a5605a63f33fa55c42b747a92ad`
  - `BOOTIMG.img`: `3531ca8a283ee476691e78f11aee9119d970f8a23267d4e1a9a9347d0ed3f917`
  - `RECOVERY.img`: `4cd0cd07efa766f403024883fdeb98a966d34d5a369a65962dac7cab2cd48c73`
- `SHA256SUMS` SHA-256:
  `3ee4f13ec312cf331d826eb19e9581cbb3c97325a17f178197959f2430ed0943`
- `manifest.json` SHA-256:
  `a98b1089eff35f76289b34ad5d8e34891579387f9c3a8c9cf32767deb4d3931e`

Revision 10 (update sequence `21010`, channel `1.0.0-beta.9.3.53-iridium.10`),
stamp `vpod-a11eb5709c87a4dc`, 493 vPod files. r9 remains in `firmware/out`.

## What changed

- **HFS+ and FAT32 labels.** `firmware/poc/iridium-fatlabel.c` now reads and
  writes the volume label for both filesystems, including volumes inside a
  bare disk, MBR, GPT or Apple Partition Map container.
  - FAT32 keeps the primary/backup boot sector and root volume-label entry
    updates; `set`/`name` print the resulting label; `get` opens read-only.
  - HFS+ reads the root folder catalog key and folder thread record and writes
    both on one rebuilt catalog leaf node. It validates the volume header,
    alternate header, catalog extents, node/record offsets and root name
    agreement before writing. Labels are UTF-8 converted to UTF-16BE, up to 255
    units, with `/`, `:` and controls changed to spaces, spaces trimmed and an
    empty result becoming `IPOD`.
  - HFS+ writes are refused when the volume is not cleanly unmounted, is marked
    inconsistent, has an invalid catalog/node, has no room in the leaf node, or
    is journaled with pending changes. A cleanly unmounted journaled volume
    with an empty journal (start equals end) or `needInit` is accepted.
- **Name/label callers.** `iridium-vpod label --from-name`, `iridium-vpod
  label LABEL` and `iridium-profile save` call `iridium-fatlabel name`/`set`
  and store the actual printed label. FAT32 derives the 11-character uppercase
  label; HFS+ keeps the full sanitized name. `podium-conduit.c` Settings >
  Drive label accepts longer labels, preserves spaces and describes both
  filesystems.
- **MicroSD README.** New `/usr/bin/iridium-sd-readme` (mode 0755) writes
  `/media/sd/README.txt` when it is missing or empty and keeps an existing
  owner copy. `S90conduit` runs it after the `/media/sd` mount wait. The text
  explains the two partitions, the hidden vPod drive, not to format or
  repartition the card, and that changing a label from the player/Mac/PC does
  not need a format. It is shipped via `install-vpod.py`.
- **Docs.** `docs/STORAGE.md` documents the README, both label paths, the
  accepted/refused HFS+ states, and that the vPod reserved space is a whole
  iPod disk in outer partition type `0xda` (hidden from Windows Explorer), not
  a Linux filesystem. Only `.iridium/apps.img` inside the visible Y2Linux
  partition is ext4.

## Verification

- `verify.log`:
  - `SHA256SUMS`: 28 files OK; `unzip -tq` no errors; `e2fsck -fn` exit 0 on
    `Y2ROOT.img` and `Y2DATA.img`; guides `install.md` and `VPOD-FLASH.md`
    identical.
  - Manifest: revision `1.0.0-beta.9.3.53-iridium.10`, sequence `21010`,
    stamp `vpod-a11eb5709c87a4dc`, 493 vPod files.
  - Image files `/usr/bin/iridium-fatlabel`, `/usr/bin/iridium-sd-readme`
    (mode 0755, 1990 bytes), `/usr/bin/iridium-vpod`, `/usr/bin/iridium-profile`,
    `/usr/bin/podium-conduit` and `/etc/init.d/S90conduit` match the local
    builds byte-for-byte. `S90conduit` calls `iridium-sd-readme` at lines
    249-250. `iridium-fatlabel` is a stripped static 32-bit ARM EABI5 ELF.
- `host-tests.log`:
  - `test-fatlabel.sh`: FAT32 tests plus synthetic HFS+ volumes in bare, MBR,
    GPT and APM containers; get/set/name, spaces/sanitizing, UTF-8, 255-unit
    growth/shrink and 256-unit refusal; clean journal and `needInit` accepted;
    pending journal, mounted/dirty, inconsistent and full-leaf cases refused
    without changing the label.
  - `test-profile.sh`: rename -> drive label uses the `name` helper, profile
    save/restore and card guard tests pass.
  - `iridium-sd-readme` creates README.txt, keeps a non-empty owner copy,
    replaces an empty file and exits 0 when the directory is absent; script
    syntax and `git diff --check` pass.
- `fs-validation.log`:
  - Real 64 MB HFS+ images created with macOS `newfs_hfs`, non-journaled and
    journaled. `iridium-fatlabel set` changed labels to `Mac Test Drive` and
    `Journal Safe`; macOS `/sbin/fsck_hfs -f -n` reported both volumes OK.
    A file written before the journaled label change was still present after
    remount. A UTF-8 label `Café ☕` was written and checked OK by `fsck_hfs`.
  - Real 64 MB FAT32 image created with `mkfs.fat -F 32 -n IPOD` in the Docker
    Debian container. The tool read `IPOD`, set `FAT TEST`, read it back, and
    `fsck.vfat -n` reported the volume clean; `dosfslabel` printed `FAT TEST`.

## Reproduce

Remove any existing `firmware/out/Iridium-1.0.0-beta.9.3.53-r10-first-flash/`
folder and `.zip` first.

```sh
sh tools/build-poc.sh
export PATH="/opt/homebrew/opt/e2fsprogs/sbin:/opt/homebrew/sbin:/opt/homebrew/bin:$PATH"
TMPDIR="$PWD/firmware/.tmp" python3 firmware/make-flash-package.py \
  --release firmware/.cache/rel/Y2Linux-1.0.0-beta.9.3.53-first-install \
  --ipsw firmware/.cache/ipod/iPod_25.1.3.ipsw \
  --rockbox firmware/.cache/rockbox/rockbox-ipodvideo-4.0.zip \
  --classic-rockbox firmware/.cache/rockbox/ipod6g/rockbox-ipod6g-4.0.zip \
  --classic-reprise firmware/.cache/reprise-0.5.5.bin \
  --classic-osos firmware/guest/classic-2.0.5/osos.bin \
  --classic-rvx firmware/.cache/rvx-seed-20261218 \
  --classic-version firmware/.cache/reprise-0.5.5-version.json \
  --classic-view firmware/.cache/classic-view-20261217 \
  --classic-fw firmware/.cache/classic/qemu/Firmware-38.9.0.5 \
  --radio-firmware firmware/.cache/radiofw \
  --ssh-on --key ~/.ssh/y2_ed25519 --iridium-revision 10 \
  --systems reprise,rockbox --no-desktop --no-reborn --no-packages --no-youtube \
  --out firmware/out
```

## Not verified

- The Y2 at `192.168.1.78` was unreachable on 2026-12-19 (ping at 17:08Z
  failed). r10 was not flashed or booted, and the new `/usr/bin/iridium-sd-readme`,
  Settings > Drive label page and on-device label changes were not observed on
  the player.
- No live physical Windows PC or Mac was attached to a card after a label
  change. HFS+ was checked locally with macOS `newfs_hfs`/`fsck_hfs`/mount;
  FAT32 was checked with Linux `mkfs.fat`/`fsck.vfat`/`dosfslabel`. Windows
  Explorer/`chkdsk` and Finder rename behavior were not observed.
- The 90 GB reserved-space card and Windows Disk Management display were not
  tested. The README wording about the hidden partition is based on the outer
  type `0xda` layout in `iridium-split` and `docs/STORAGE.md`.
- Real HFS+ volumes with catalog root records split across different leaf
  nodes, catalog files using more than the first 8 extents, or unusual block
  sizes were not tested; the tool refuses them cleanly when the records cannot
  be read or written safely.
