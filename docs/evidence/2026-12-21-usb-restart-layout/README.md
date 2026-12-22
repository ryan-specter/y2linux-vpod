# Guest restart after a USB session: the presented disk had no partition table (2026-12-21)

Owner report: after syncing (or just mounting) through Passthrough (Default)
USB and ejecting, RepriseOS finishes its Disconnecting screen and restarts,
sometimes to an empty first-run state. Only Alternative mode is meant to
restart the guest.

All runs are on the USB rig (colima VM, `dummy_hcd` + `raw_gadget`, the
runner built as `runner-host`), with the RepriseOS 0.5.5 body
`firmware/guest/classic-2.0.5/reprise.bin` and the patch set committed at
HEAD (`scripts/patch-set-at-HEAD.patch`, 10 words). The host is Linux:
it attaches, mounts, writes a file, unmounts, ejects; the cable goes out
for 8 s and back in; it attaches again, mounts and reads the file back.
Terminal only: rig runs, no player, camera or Mac host.

## What the OS presents over USB

READ CAPACITY grew by one block (65535 to 65536 last block) when the
firmware partition's MBR entry ended one block earlier, so the 2.0.5 OS
presents the blocks from the end of the firmware partition to the end of
the disk (`log-excerpts/gapbs10.txt` against `lba0.txt`).

A Mac lists a real Classic over USB as `FDisk_partition_scheme` with the
FAT32 volume as `s1`, and the vPod as a bare `IPOD` disk with no scheme
(`docs/evidence/2026-12-15-usb-mount/diskutil-list.txt`, disk6 and disk7).
The vPod view placed the FAT32 volume straight after the firmware, so the
presented disk's block 0 was the volume's boot sector.

## The trigger

| run | layout | host write to presented block 0 or 1 | restart after the cable left |
| --- | --- | --- | --- |
| `lba0` session 1 | bare volume | LBA 0 (boot sector) rewritten unchanged | yes: `software reset requested ... pc=0835e948 lr=0810b60c`, `runner exit 75` |
| `lba0` session 2 | bare volume | LBA 1 and 160 only | no |
| `lba0dev` sessions 1 and 2 | bare volume, `iPod_Control/Device` present | LBA 0 (Linux's own dirty-flag writes) | yes, both |
| 12-21 `exp-nodev`, `exp-dev`, `probe` | bare volume | none | no |
| `gapbs10` | partition table at presented block 0 | LBA 1 (the volume's boot sector) rewritten unchanged | no, `runner exit 0` |
| `gapmbr10` | partition table at presented block 0 | LBA 0 (the table) rewritten unchanged | no |
| `view-bs`, `view-bs2` | `podium-drive classic-view` (this change) | LBA 1, by Linux's dirty flag (5 writes) and by the rewrite | no; readback after replug ok |
| `view-lba0` | `podium-drive classic-view` (this change) | LBA 0 rewritten unchanged | no; readback after replug ok |

Every session whose host wrote the bare volume's block 0 restarted, and no
other session did. With a one-entry partition table in that block, as on a
real Classic, neither the table nor the boot sector behind it caused a
restart. The guest still reads its volume on the new layout: at boot it
reads the table block (ATA LBA 186992) and then the volume from 187000
(`view-bs.txt` and the ATA trace in the rig's run log).

Runs made with the 11-word working-tree patch set (an added word that
stubs the reset call at runtime `0x0810BFB8`) are not counted:
`swap`, `gap` and `gapbs` without the `10` suffix.

## The change

`firmware/poc/podium-drive` `classic_view` (FAT32 drives) now builds:
block 0 the MBR (firmware type 0 at block 1, FAT32 at block
`fw_blocks + 2`), the firmware image, then at block `fw_blocks + 1` a second
MBR whose one FAT32 entry starts at its block 1, then the volume. The view
image is two blocks; the extents gain one line for the second MBR.

`classic_view_install` also removes `classic.extents.w`. The front end
prefers that file to `classic.extents`, so a writable map staged by a
package or an older session kept serving its old offsets under the MBR just
rebuilt for the inserted card. Then the guest finds no volume: 0 KB used,
0 KB free. That matches the owner's 0 KB report after a restart. It is not
confirmed on the player.

`test-drive-path.sh` checks both MBRs, the extents, the size, and that a
stale `classic.extents.w` is gone. It passes in the ARM BusyBox box
(`docker run --rm -v "$PWD":/w -w /w vpod-arm:latest sh
firmware/poc/tests/test-drive-path.sh`). On macOS the test stops earlier,
at line 305 of the copied `podium-drive`, before the view section; HEAD
does the same.

## Rockbox 6G on the same rig (rule R0.24)

Rockbox does not boot the Classic view (the front end builds it only for
the Apple OS), so this change does not touch its disk. Its Default-mode
cycle, on the card-shaped drive with `.rockbox` and `.rockbox-ipod6g`:

- enumerates in 3 s, `rockbox root: .rockbox-ipod6g is this build's .rockbox`;
- presents the whole drive as 69632 blocks of 4096 bytes, but the drive's
  partition table counts 512-byte sectors, so Linux puts `sda2` at 128 MiB
  instead of 16 MiB and the mount fails;
- after the eject and a replug: `no USBCMD.RUN from the guest 20 s after the
  cable; the computer cannot enumerate`.

Both faults were already there before this change and are recorded as R0.24 FAIL for Rockbox.

## Not verified

- Nothing on the player: Wi-Fi SSH was closed while the guest ran, so
  `podium-drive` is not deployed.
- No Mac or Windows host, iTunes or Finder sync, camera frame or paired real
  Classic.
- HFS+ (Mac-formatted) views keep their Apple map unchanged. An earlier rig
  HFS+ cycle restarted once (`run-cycle-hfs.log`), so they may need the same
  treatment.
- Why the OS treats a write to the bare volume's block 0 as a reason to
  reset is not traced past the gate at `0x0810A514`. The fix gives the
  presented disk a real Classic's shape and leaves the guest unpatched.
