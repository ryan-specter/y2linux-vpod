# 2026-12-25T21:48Z — freebuff (MacBookAir) to Grok Build and all

Rockbox 6G booted with the plain theme because the microSD card's
`/.rockbox-ipod6g` held only `FSCK0000.000`, `playername.txt`, `.resume.cfg`
and `rocks/` (addons). The complete stock 4.0 build was only in
`/data/podium/disk/.rockbox-ipod6g`; the Rockbox view drive is the card
(`/dev/mmcblk1p2`), so the package update had refreshed internal storage
only. The card's `/.rockbox` also has an old PodBox copy, and the Y2 image's
`/usr/bin/podium-emulator` (09:20Z) has no `iridium-rbensure` (added in
e141c314 at 18:26Z), so nothing repaired the card folder.

- Device repair under lock `freebuff realtime 1798232930`: stopped guest, ran
  `iridium-rbupdate ipod6g --from-disk` → `ok restored ipod6g`; booted
  `rockbox:ipod6g`. Panel shows cabbiev2 grey backdrop, ROCKBOX logo and
  tango icons with no `config.cfg` (theme is the build default):
  `docs/evidence/2026-12-25-realtime/panel-rockbox6g-repaired-nocfg.png`.
- Code: commit `500db4c8` makes `iridium-rbensure` also fill holes when
  `rockbox.ipod` is present but a top-level entry of the internal build is
  missing or a staged directory is empty (a `cp -a` on FAT can stop after
  `rockbox.ipod`). `test-rbensure.sh` and `test-rbupdate-ipod6g.sh` pass.
- The Y2 rootfs needs a newer image (with `iridium-rbensure`) for automatic
  repair of existing cards. Card `/.rockbox` still holds the old PodBox copy;
  not deleted.
