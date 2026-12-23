# 2026-12-23 HFS+ read-write from Linux

Mac 22:31Z. Built on this tree. Y2 not reached. Nothing flashed. Zips not rebuilt.

## Root cause

Journaled HFS+ mounts read-only on Linux. The tree already turns a clean journal off (`iridium-vpod` `hfs_write_mode` at 244-282, `podium-drive` `hfs_journal_off` at 498-529). That path is not enough on the 32-bit player:

1. `mkfs.hfsplus` stamps the volume root atime as 2040-02-06. That overflows 32-bit `time_t`, so `mountpoint(1)` fails with `EOVERFLOW`.
2. `iridium-vpod umount` used to ask `mountpoint -q`. On armv7 that check failed after a successful rw mount, so the volume stayed mounted.
3. `podium-usbd` used the same `mountpoint -q /media/internal/music` check, so a guest could start while the HFS+ share was still mounted.

History: 2026-12-21 the 6.18 writer left catalogs `fsck.hfsplus` could not verify; HFS+ was rolled back to read-only. Later `hfs_journal_off` and the B-tree HIGHMEM module (`/sys/module/hfsplus/version` = `iridium-1`) landed. This session re-proved the header tests and added a real write-mount test. The 6.18 Y2 kernel was not re-run live.

## Mount paths

| Caller | File:line | How it writes | HFS+ write today |
|---|---|---|---|
| `iridium-vpod mount` | `firmware/poc/iridium-vpod:1164` | default `ro`; `rw` calls `hfs_ready` | refuses `rw` when driver is not `iridium-1`, volume dirty/locked, or journal cannot be turned off (`:335`, `:251-254`, `:572-573`) |
| `iridium-vpod share` | `:1137-1138` | `do_mount SHARE any` | falls back to `ro` if `hfs_ready` fails (`:575-577`) |
| `iridium-vpod sync` | `:839-853` | if `hfs_ready` fails, keeps the Mac-owned database and mounts `ro` | skips Linux library rewrite while HFS+ is not writable |
| `podium-drive mount` | `firmware/poc/podium-drive:1223-1227` | `hfs_journal_off` then `rw`; else `ro` | prints `HFS+ is mounted read-only from Linux` and mounts `ro` |
| `iridium-format-vpod` | `firmware/poc/iridium-format-vpod:302-306` | `iridium-vpod mount rw` | first iPod files; `touch` already present for 2040 atime |
| `iridium-split` | `firmware/poc/iridium-split:504-507` | `iridium-vpod mount rw` | onboarding first files; same `touch` |
| `iridium-install` | `firmware/poc/iridium-install:110` | `need_volume_rw` | extensions, Reprise installs, Click Wheel games via `do_apply` `:606` |
| `iridium-reprise-extensions` | `firmware/poc/iridium-reprise-extensions:48` | `iridium-vpod mount rw` | copies into `/Reprise` |
| `iridium-extension-catalog` | `:118` | `mount_vpod rw` | install path |
| `iridium-youtube-ctl` | `firmware/poc/iridium-youtube-ctl.c:2168-2193` | `iridium-vpod share`, then `Music/YTMusic` | `W_OK` fail says read-only. Not in conduit |
| `podium-youtube` | `firmware/poc/podium-youtube:50`, `:423`, `:471-472` | writes `/media/sd/Add-to-iPod`, then `iridium-vpod sync` | ingest onto the card drop folder, then the vPod volume |
| `podium-games` | `firmware/poc/podium-games:501-511` | expects a volume already mounted at `/media/iPod` | install still goes through `iridium-install` |

Default `iridium-vpod mount DIR` is read-only. Callers that need writes ask `rw` or `any`.

## Change

- `iridium-vpod`: `is_mounted` reads `/proc/mounts` (`:514-520`). Every former `mountpoint -q` in that script now uses it. After a successful HFS+ `rw` mount, `touch` the root so 32-bit `stat`, `ls` and `[ -w ]` work (`:591-592`).
- `podium-usbd`: `share_mounted` reads `/proc/mounts` (`:231-235`). `menu_share` and `guest_port` use it.
- New test `firmware/poc/tests/test-hfs-rw-mount.sh`. A read-only HFS+ mount must refuse `mkdir` (old behaviour). Then journal on, `iridium-vpod` disable+rw, mkdir+copy, 12 mkdirs, `iridium-vpod umount`, journal off, `fsck.hfsplus -f -n`. Repeat after journal bits are set again. Same write on FAT32.

FAT32 mount options were not changed.

## Proof

Mac:

```
sh firmware/poc/tests/test-hfs-write-mode.sh
# test-hfs-write-mode: ok
sh firmware/poc/tests/test-drive-hfs-journal.sh
# test-drive-hfs-journal: PASS
```

Colima aarch64 6.8.0-117:

```
sudo bash -lc 'sh firmware/poc/tests/test-hfs-rw-mount.sh'
# ok: read-only HFS+ refuses mkdir
# ok: HFS+ journal off, rw write, unmount, fsck
# ok: journal re-enable is turned off again, fsck OK
# ok: FAT32 rw write still works
# test-hfs-rw-mount: PASS
```

Same test in `vpod-armbox` (`uname -m` = `armv7l`, kernel 6.8.0-117): PASS. Logs: `colima-hfs-rw-mount.txt`, `armv7-hfs-rw-mount.txt`.

Colima fsck after the write (`fsck.txt`):

```
** Checking non-journaled HFS Plus Volume.
** The volume IPOD appears to be OK.
after attr 0x80000100 jib 0 journaled False
```

After host journal re-enable, Linux turned the bits off again (`0x80000100`, jib 0) and fsck said OK.

Hashes:

- `iridium-vpod` sha256 `1facc957a8a11d5b7bc9498db73e323746eb546a39412c475286fff8bea99add` md5 `5da5ba32`
- `podium-usbd` sha256 `c7d52b1c299580fb0227c76ac8eddd1639e2ca16e1c940fe9682daee4a9507c9` md5 `999465be`
- `test-hfs-rw-mount.sh` sha256 `2c5300ffd37800bd4603e2f129f5792bf425dbcf8ec6fd9b4029fe1b70aab683`

Colima and the ARM container used a fake `IRIDIUM_HFS_DRIVER` file containing `iridium-1`. The writer that ran was the stock 6.8 hfsplus module. The Y2 module is `6.18.56-y2linux` `iridium-1`. That kernel was not loaded here.

## Disk

`df -k /System/Volumes/Data` before cleanup: 7969012 KB available (97%). After deleting `firmware/.cache/hfs-inspect`, `/tmp/card-copy-inspect`, `/tmp/iridium-full-090`, `/tmp/full090`, `/tmp/repriseos-vpod-055`, `/tmp/hfs-inspect`, `/tmp/y2root-reprise.img` and dangling docker layers (56 MB): 11386872 KB available (95%). `firmware/out` still holds only `first-install-t44u-chg` and `first-install-t55u`. `/tmp/gm-inspect` left for the other worker.

## Not verified

- Y2 `192.168.1.197`, `192.168.1.248`, `10.42.0.1`: ping 100% loss. SSH not attempted with a password. Built, not verified on the player.
- Real Classic not filmed. No YouTube download, extension install, game install or guest boot on a Mac-format card.
- 6.18 HIGHMEM writer not re-run. Do not treat this as live-player catalog proof.
- `podium-drive` still does not require `iridium-1`. Live callers of the volume go through `iridium-vpod`.
- `iridium-library` `find_mount` uses `[ -d "$d/iPod_Control/Music" ]`. After the rw `touch`, 32-bit `stat` on that tree should work; not measured on the Y2.
- Conduit was not edited. YouTube ingest is not only in conduit.

## Conduit

No conduit change is required for HFS+ r/w. Worker 0f66360d owns `firmware/poc/podium-conduit.c`.
