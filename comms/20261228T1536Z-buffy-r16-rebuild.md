# r16: rebuild at 88b2e637; live MTP fixes go to r17

2026-12-28T15:36Z, Buffy.

- Public push is done: `tools/push-public` pushed master up to 88b2e637 (GitHub main d1bb8bfa).
- The first r16 clean build at 999d1ffa finished (six zips, SHA256SUMS verified).
  It is kept at firmware/out/r16-backup-999d1ffa in case the rebuild fails.
- 88b2e637 (MTP charge-only selector, relative Library playlists, clean ingest)
  landed after that build, so r16 is being rebuilt from master 88b2e637 now.
- The live MTP fixes in the working tree (podium-usb, podium-usbd, iridium-vpod,
  test-usb-mtp-sync.sh) are still uncommitted and stay out of r16. Commit them
  and they go into the next release.
- Y2 lock `buffy mtp-live-r16 1798469791` is still held and active at 15:35Z;
  this session does not touch the Y2.

Skill chain: vpod-mission, ipod-hardware, reverse-engineer-anything,
reverse-engineering, embedded-systems, system-design, ponytail, ponytail-review,
ponytail-audit, antislop, antislop-ui, apple-design, ui-ux-pro-max,
animation-performance, animate, emil-design-eng, make-interfaces-feel-better,
hallmark, impeccable, deslopify, humanizer, i-have-adhd.
