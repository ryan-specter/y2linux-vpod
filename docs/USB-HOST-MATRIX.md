# USB host format matrix

Generated 2026-12-05 13:18 UTC by `tools/usb-host-matrix matrix`. The firmware input is `firmware/.cache/poc/firmware.bin` (sha256 `8bddef7f0f9206e2...`). The images hold the real firmware bytes but are not bootable vPod disks: this is a layout and host-formatter test, not a guest boot test.

The question is narrow and important: can a host replace the data volume without moving or overwriting the firmware? This layer supports an in-place volume format and refuses a whole-disk repartition that discards `Apple_MDFW`; the firmware area is not disposable.

| Host | Layout | What actually ran | Result | Evidence |
|---|---|---|---|---|
| Linux | Windows (MBR/FAT32) | `mkfs.fat` in place | pass | firmware at 63, vfat at 32768, label IPOD, errors [] |
| macOS | Mac (APM/HFS+) | `diskutil eraseVolume HFS+` on the HFS+ partition, selected by type | pass | firmware at 63, HFS+ at 262208, header H+, map unchanged True, errors [] |
| macOS | Mac whole-disk | `diskutil eraseDisk HFS+ IPOD APM` | not accepted | APM has no Apple_MDFW; HFS+ starts at 64; the vPod refuses this layout instead of overwriting the firmware |
| Windows | Windows (MBR/FAT32) | `tools/usb-host-check.ps1` | pending | no Windows host is enrolled in the lab |

## What this proves

- **Linux can replace the FAT32 volume in place.** The MBR's type-0 entry stays at 63, the FAT32 partition stays at 32768, and the firmware bytes are byte-identical afterwards.
- **macOS can replace the HFS+ volume in place.** A real `diskutil eraseVolume` on the Apple_HFS entry preserves the APM and `Apple_MDFW` exactly. Selecting the partition by type is not optional: the firmware is `s2` and the data volume `s3` in this layout; an index-based format hits the firmware.
- **Whole-disk Mac erase is not supported.** Disk Utility's `eraseDisk` creates APM + HFS+ at sector 64 and drops `Apple_MDFW`. The vPod's write guard and `host-format-repair` refuse that layout rather than write firmware across the host's new media. Use the volume erase, or a restore path that rebuilds the iPod map.
- **Windows is not claimed.** The MBR/FAT32 contract is checked on Linux, but no Windows host ran the PowerShell probe. Windows' built-in FAT32 formatter also refuses volumes over 32 GB, so a real 80 GB+ vPod needs iTunes/Apple Devices or a large-FAT32 tool, as on a real iPod the large-volume path is the iPod-aware restore, not Explorer.

## Reproduce

```sh
tools/usb-host-matrix linux-format /tmp/win.img --firmware firmware/.cache/poc/firmware.bin --json
tools/usb-host-matrix mac-remote --firmware firmware/.cache/poc/firmware.bin \
+    --ssh ryan@192.168.1.173 --key /home/deck/.ssh/mac_ed25519 --json
tools/usb-host-matrix windows-pending
```

The USB/IP transport is measured separately; `docs/USB-TRANSPORTS.md` has the current direct and Mac-hop figures. macOS has no USB/IP client, so the working Mac host path is a cable test; this matrix runs the real Disk Utility operation on a raw image. USB/IP carries test devices between Linux hosts and the player, not to the Mac.

## Limits

- The images are not booted; a host format still needs a guest boot, Finder/Music mount and a sync for final acceptance.
- The Linux row uses `mkfs.fat`, not Windows' formatter. Its MBR and FAT32 BPB are the Windows iPod layout, but the writer is Linux.
- No real iPod was formatted; the firmware guard is checked on images and by the existing `test-msc` and `test-drive-path` host tests.
