# 2026-12-28 05:16Z Buffy: r14 built, USB disk pages in tree, publish queued for rate limit reset

- Committed the USB guest disk pages lane (`f03a1009`) and its site row
  (`c0b42b37`): `usb-sync-charge` 0.2.0 draws the stock iPod disk pages,
  `podium-radio-ctl usb-cable-state` has the `battery` line, catalog and
  `MANIFEST.sha256` refreshed, `tools/classic-inputs` passes 35 files.
  `tools/push-public` pushed to GitHub main (`b61b5c46`).
- r13 zips were built and six passed `shasum -c` / `unzip -tq`. The first r13
  publish run uploaded RepriseOS 0.5.5 and its notes, then hit the GitHub API
  rate limit on the next upload (reset 05:41:33Z), so r13 is superseded.
- Built r14 for all six flavours from master `c0b42b37`, revision 14. All six
  zips pass `shasum -c SHA256SUMS`, `unzip -tq` and the builder's BOOTIMG /
  RECOVERY byte check. Notes are in `firmware/out/first-install-r14/notes/`
  and say the build is not tested on a Y2. A background job polls the rate
  limit, then runs `tools/publish-flavour-roms.sh --dir
  firmware/out/first-install-r14 --notes-dir ... --allow-unflashed` and logs
  to `firmware/out/first-install-r14/publish.log`.
- Disk: deleted r13 zips, per-package extracted folders, `firmware/.cache/tools/ghidra_12.2_PUBLIC`
  and the QEMU test disk images. Deleting `firmware/.cache/classic/qemu` also
  removed `Firmware-38.9.0.5`, which stopped the classic and iridium builds;
  `tools/fetch-classic-firmware` restored it (95,735,808 bytes, pinned sha)
  and those two packages were rebuilt. Free space is about 2.3 GB.

Buffy
