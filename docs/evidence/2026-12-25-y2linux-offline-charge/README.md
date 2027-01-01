# 2026-12-25 Y2Linux offline charging binary

Read-only. Nothing was written to the player.

## What draws the powered-off charging screen

Y2Linux ships its own charging program in the BOOTIMG initramfs:

- Source: `/Users/ryan/Documents/GitHub/y2linux/tools/production/offline-charge.c`
- Art: `/Users/ryan/Documents/GitHub/y2linux/tools/graphics/offline-charge-art.h`
- Init: `/Users/ryan/Documents/GitHub/y2linux/initramfs/production/init` line 108 `/sbin/y2-offline-charge`
- Cached package input `firmware/.cache/poc/release/BOOTIMG.img` md5 `99655ec50b6cc7da834561b2b600d62b` contains `sbin/y2-offline-charge` 56028 bytes, md5 `4911d2e744aff37b1a37e3d48ca80464`, SHA-256 `051f0ae2a2cbc8f6b7fbd957e7385350ce8fc4d2c2f9996b095482db085f129e`
- Same charger md5 in `firmware/.cache/ci-inputs/y2linux/Y2Linux-1.0.0-beta.9.3.71-first-install/BOOTIMG.img`

`y2-offline-charge.strings.txt` is `strings` of that extracted binary. Titles and hints are RGB runs, so they do not appear as C strings. The art header names them at lines 1934-1935: Charging, Charged, Charging paused; Hold Power to turn on, Release to start, Battery too low to start.

## Live player, this boot

`dmesg` on the Y2:

```
Y2BOOT: loader metadata valid=1 mode=8 reason=3 offline=1
Y2CHARGE: offline mode=8 reason=3 battery=4044506uV; no switch_root
Y2CHARGE: deliberate Power release; normal boot
```

`/sys/firmware/y2_boot/metadata` at 18:32:59Z: `valid=1 boot_mode=8 boot_reason=3 offline=1 recovery_image=0 panel=gc9503v`.

BOOTIMG has no dedicated `mmcblk0pN` node (`docs/knowledge/partition-map.md` in the Y2Linux tree: parent `/dev/block/mmcblk0`). Live BOOTIMG bytes were not dumped. `mmcblk0p2` is PROTECT_F (10 MiB, linear `0x900000`); a mistaken read of that node was discarded and is not stored here.

## Camera

`cam-y2-1833.png`: panel dark, backlight 0/32, Classic not in frame.

## LOGO partition

Stock 3.2.8 `logo.bin` remains the LK boot / battery-low picture store. Unpack: `docs/evidence/2026-12-25-mtk-logo-328/`. That is a different partition from the Linux charging program.
