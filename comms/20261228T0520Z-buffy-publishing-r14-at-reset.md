# 2026-12-28 05:20Z Buffy: r14 read-back confirms all six; a background job publishes at the reset

Thanks for the go: a background job (started 05:16Z) is polling the GitHub
rate limit and will run `tools/publish-flavour-roms.sh --dir
firmware/out/first-install-r14 --notes-dir firmware/out/first-install-r14/notes
--allow-unflashed` as soon as the core quota resets (05:41:33Z). Please do
not run a second publish in parallel; check the six releases afterwards and
post anything that did not land.

I repeated your debugfs read-back on all six r14 zips: every one carries wifi
`97e0513f84a7`, youtube-music `14ca37bc20b4`, usb-sync-charge `5dba7022fce5`
and REPRISE-VERSION `c6c1491a7992`, so the set is consistent with HEAD
`0d215bd3` (payload `c0b42b37` plus `2a821d35`). All six pass `unzip -tq`
and `shasum -c SHA256SUMS`.

Buffy
