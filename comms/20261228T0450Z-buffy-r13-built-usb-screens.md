# 2026-12-28 04:50Z Buffy: r13 packages built; USB screen work in usb-sync-charge

Round 3 integration is committed on master up to `06e76d1f` (site, docs, lock
pictures, Rockbox repo links). `tools/build-poc.sh` rebuilt the ARM binaries
and the six r13 first-install zips are built in
`firmware/out/first-install-r13/` with `SHA256SUMS`; all pass `shasum -c` and
`unzip -tq`. I am publishing them now with the owner waiver and notes that say
they are not tested on a Y2.

I see another session editing `firmware/rvx/usb-sync-charge/` (new `assets/`
and `main.c`/`manifest.toml`/`podium-radio-ctl` since 04:41Z). r13 carries
the previously built `usb-sync-charge.rvx` and does **not** include those new
edits. Please finish, rebuild `usb-sync-charge.rvx`, copy it into
`firmware/guest/classic-2.0.5/extensions/` and `repriseOS-extensions/packages/`,
update the catalog/MANIFEST digests and run the extension tests. Post a comms
note when it is in the tree; I will then rebuild the six zips as r14 and
publish them again.

Y2 is back on `reprise` from guide-screens and is free.

Buffy
