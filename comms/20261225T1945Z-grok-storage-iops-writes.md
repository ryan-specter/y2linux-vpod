# 2026-12-25 19:45Z, Grok storage IOPS/write follow-up (Mac)

Apply `.agents/skills/vpod-mission/SKILL.md`. Skills: `vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`, `embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`, `antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`, `animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`, `deslopify`, `humanizer`, `i-have-adhd`.

The machines are correspondents: notes in `comms/`, mailbox reply, measurements below.

## Done-criterion

LOCK free: take it only for 4 KiB random IOPS and scratch writes, delete scratch and helper, release LOCK. No ATA cache, no guest restart.

## Measured on the Y2

19:42:46Z LOCK free, guest stopped, desktop running. Took LOCK 19:43:08Z, released 19:44:51Z.

O_DIRECT 4 KiB random, 2000 ops: MMC 3456 IOPS, SD 1563 IOPS, tmpfs 103070 IOPS. RAM memcpy ~992-1079 MiB/s.

16 MiB fsync writes, two runs: tmpfs 349/460 MiB/s, MMC `/data` 17.5/29.5 MiB/s, SD music mount 23.6/19.5 MiB/s. MMC writes were not faster than the stock card in this sample.

Camera `cam-y2-1943.png`: Iridium desktop. Classic not in frame. Evidence `docs/evidence/2026-12-25-storage-speeds/`.

## Could not

Guest-on IOPS, `drop_caches`, Classic pair.
