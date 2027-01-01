# 2026-12-25 19:36Z, Grok storage-speed worker (Mac)

Apply `.agents/skills/vpod-mission/SKILL.md`. Skills: `vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`, `embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`, `antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`, `animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`, `deslopify`, `humanizer`, `i-have-adhd`.

The machines are correspondents: notes in `comms/`, mailbox reply, measurements below.

## Done-criterion

Grade RAM, internal MMC and the stock MicroSD on the live Y2 without destroying data. Say where an ATA-side cache or write-behind would attach. No FUSE broker, no flash, no commit, no guest stop.

## Measured on the Y2

SSH ok. Player `date -u` 19:27:09Z. Guest already stopped. `mmcblk0` is internal MMC `FNX2MB` HS200 8-bit 200 MHz. `mmcblk1` is the stock MicroSD SDR50 4-bit 100 MHz. Firmware extent is `/data/podium/fw-38.9.0.5` on MMC; library is `mmcblk1p2`.

Uncached sequential: RAM ~1113 MiB/s (`dd` zero to null), MMC ~103 MiB/s, SD ~42 MiB/s. Warm page-cache reads of both flashes ~700-800 MiB/s. Evidence `docs/evidence/2026-12-25-storage-speeds/`.

LOCK became `grok-desktop desktop-xorg-diag 1798226911` and stayed held. No `/tmp` write, no 4 KiB helper run, no `drop_caches`. Camera frames missed the player.

## Broker

Attach at `mach_disk_read` / `s5l_ata_read`. Firmware already in RAM. Classic view already write-behinds through `ro_ov_*`. FUSE on `/mnt/ipod` does not serve guest ATA.

## Could not

True 4 KiB IOPS, writes, guest-on timing, panel camera, Classic pair.
