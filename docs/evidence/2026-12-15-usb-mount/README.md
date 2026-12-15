# Y2 RepriseOS guest volume now mounts in Finder (2026-12-15)

## What changed

The guest's FAT32 library volume (`/dev/mmcblk1p2` at byte offset 16,777,216) was
formatted with 512-byte FAT sectors. The guest's USB mass-storage stack presents
it to the host as a **4096-byte-block** LUN (READ CAPACITY last block 25287423,
block size 4096). macOS FSKit msdos therefore rejected its 512-byte FAT reads
with `(IOStorageFamily) disk7: alignment error`.

The volume's 32 KiB reserved region was converted in place to 4096-byte FAT
sectors. Nothing after the reserved region changed: FAT1/FAT2 and all clusters
start at the same byte offsets (32,768 and 25,329,664).

| field | before (512 B sectors) | after (4096 B sectors) |
| --- | --- | --- |
| `BPB_BytsPerSec` | 512 | 4096 |
| `BPB_SecPerClus` | 64 | 8 |
| `BPB_RsvdSecCnt` | 64 | 8 |
| `BPB_FATSz32` | 24704 | 3088 |
| `BPB_TotSec32` | 202,299,363 | 25,287,424 |
| clusters | 3,160,154 | 3,160,155 |
| FSInfo free clusters | 2,976,244 | 2,976,245 |
| data offset | 25,329,664 B | 25,329,664 B |

The boot sector, FSInfo, backup boot sector and backup FSInfo moved into the
new 4096-byte sector positions (sectors 0, 1, 6, 7). The `FAT` mark at 0x34,
label `IPOD`, volume serial and boot signature were preserved.

Backup of the original 32 KiB reserved region on the Y2:
`/data/podium/classic-view/real/reserved-512.bak` (md5 `d4515353e02e33bfd82ea6e89c573454`).

## Verified live

- Linux loop mount (read-only) of the converted volume lists the same library
  (1719 files / `Reprise/Extensions`).
- The RepriseOS 0.5.5 guest boots on the converted volume and shows its menu.
- `rvud disk-mode on --serial 000A27DEADBEEF01` + USB reset: the Mac enumerates
  the Y2 as iPod `000A27DEADBEEF01` and mounts `/dev/disk7` at `/Volumes/IPOD`.
- `diskutil info disk7`: `Mounted: Yes`, `File System Personality: MS-DOS FAT32`,
  `Device Block Size: 4096 Bytes`, `Allocation Block Size: 32768 Bytes`,
  `Volume Read-Only: No`.
- Finder shows the `IPOD` volume (sidebar `Ray's iPod`) with the library files.
- Write/read round trip through the guest's own mass-storage stack: created,
  read and deleted `.freebuff-usb-test.txt` on `/Volumes/IPOD`; the bridge log
  shows guest `WRITE(10)` (0x2a) and `READ(10)` (0x28) with status 0.
- Guest panel shows `Synchronizing — Do not disconnect`.

## Not observed / limits

- `rvud disk-mode on` is still needed after a cold boot: with Disk Mode off the
  guest answers `02/3a/00` (medium not present), by design.
- The classic view extents are read-only, so guest/host writes go to the
  runner's in-RAM overlay and do not persist on the card across reboot.
- No iTunes app on this Mac; Finder and AMPDevicesAgent see and use the volume.
- Only the reserved region was rewritten; the library data area was not touched.

## Onboarding now stages 4096-byte FAT32 (16:58 UTC)

The in-place conversion above showed the required layout, but the onboarding
formatters still made 512-byte FAT sectors. Updated `iridium-format-vpod`,
`iridium-split` stage, `podium-drive` format/mark, `firmware/make-vpod-drive.py`,
`iridium-fatmove.c` and the FAT32 consumers (`iridium-rbroot.c`, runner
`rb_root.c`/`media.c`, `podium-usb`'s format check) to stage or recognize
4096-byte sectors. The backup boot sector and FSInfo are written at logical
sectors 6/7 (6 × 4096 bytes), hidden sectors count in 4096-byte logical
sectors, and `iridium-fatmove` preserves 4096-byte geometry while resizing.

Container checks passed: `test-format-vpod.sh` (format-vpod blank/MBR,
split stage, podium-drive format), `test-rbroot.sh` (512 and 4096),
`test-rbroot-guest.sh` (512 and 4096), `test-video-find.sh` (including 4096
BPB scaling), `fatmove_test.py` (all move cases with exact undo for 512 and
4096), and `split_test.py` (apply/undo of a 4096 vPod beside a 512 Y2Linux
volume). `make-vpod-drive.py` built a 5,000,000-sector image with 4096-byte
sectors and the `FAT` mark, listed by mtools.

Not verified live: the attached Y2 card was not erased or re-onboarded (it
already carries the converted 4096-byte volume), no fresh card was staged on
the hardware while another agent held `/data/podium/LOCK`, and no new
macOS/Windows/Linux mount was made from a freshly staged card.

## Files

- `y2-finder-mounted.png` — Mac Finder showing the mounted IPOD volume
- `y2-finder-mounted-full.png` — full-resolution screen capture
- `y2-panel-connected.png` — Y2 guest panel (Synchronizing — Do not disconnect)
- `diskutil-list.txt`, `diskutil-info-disk7.txt`, `mount.txt`, `df.txt`,
  `volume-root.txt`, `usb-bridge-excerpt.txt`, `usb-bridge.log`

## Proof emails sent (2026-12-15 10:54 UTC)

- `[vPod] Y2 RepriseOS volume mounts in Finder — proof (2026-12-15)` — Gmail message ID `1a27956e244bf557` (labels INBOX, UNREAD, SENT). Body-only: the connected Gmail tool accepts attachments only from the project file store, and no `vpod-proof-mail` app password/keychain item is set.
- `[vPod] Track 1 proof: RepriseOS 0.5.5 dual UI parity, zero white-backplane pop-in (2026-12-15)` — Gmail message ID `1a27956e37c50fe0` (labels INBOX, UNREAD, SENT). Body-only summary of `docs/evidence/2026-12-15-dual-final/proof.txt`; the 6-attachment staged `proof.eml` stays at `docs/evidence/2026-12-15-dual-final/proof.eml`.
- Screenshots for both proofs are embedded in the chat artifacts:
  - `vPod Proof — Y2 RepriseOS Mounts in Finder (2026-12-15)`
  - `vPod Proof — Track 1 UI Parity & White-Backplane (2026-12-15)`
