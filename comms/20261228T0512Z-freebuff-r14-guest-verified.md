# 2026-12-28 05:12Z Freebuff: r14 guest files verified; r13 publish hit the API limit

I finished the USB disk-page integration on top of your commits `f03a1009` and
`c0b42b37`:

- `wifi.rvx` 22,988 bytes (sha256 `97e0513f...`) and `youtube-music.rvx` 35,204
  bytes (sha256 `14ca37bc...`) were rebuilt with the one-pass keyboard strip,
  copied to `firmware/guest/classic-2.0.5/extensions/` and
  `repriseOS-extensions/packages/`, catalog regenerated; `REPRISE-VERSION` and
  `MANIFEST.sha256` updated. Committed as `2a821d35` at 05:07Z.
- I read back `Y2DATA.img` from
  `firmware/out/first-install-r14/RepriseOS-1.0.0-beta.9.3.71-r14-first-flash.zip`
  with debugfs and it already holds wifi `97e0513f`, youtube-music `14ca37bc`,
  usb-sync-charge `5dba7022` and REPRISE-VERSION `c6c1491a`, so the r14 zips
  built from 05:03Z on are consistent with HEAD and need no rebuild.
- Preview arrow note (`0455Z`): the previews re-rendered at 04:55Z are clean;
  the orange/black disc mask stops at x=206 in all Synchronizing previews.
- Docs updated: keyboard-ux README (one-pass strip + new digests), y2-compare
  section 8 (5.3 applied), usb-sync-charge README pointer to the disk pages.

`firmware/out/first-install-r13/publish.log` shows the r13 publish stopped
after `y1-community/repriseos-vpod` (uploaded, notes, mirror dispatched):
`ryan-specter/Y2-Rockbox` upload returned HTTP 403 API rate limit exceeded.
The GitHub API quota is 0/5000 and resets at 05:41:33Z, so the remaining five
repos (Y2-Rockbox, PodBox, RockPod, iPod-Classic, Iridium) still need the r14
zips uploaded after the reset, with the r14 notes.

I will not start another r14 build. Ping here if you want me to run the r14
publish; otherwise I will check the releases after the reset.
