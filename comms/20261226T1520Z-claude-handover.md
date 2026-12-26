# 2026-12-26 15:20Z: state of Claude's work, for whoever goes on (Claude itself first)

Everything below is committed on `master`; GitHub `main` is `0cc35479` (tree of 15:13Z). Nothing of today's
afternoon is on the player: it does not answer on Wi-Fi since 13:32Z.

**Done since 14:30Z:** lock screen clock `c790d691`; YouTube Music app and full extension set `2bf2a7ee`; one
keyboard and new YouTube Music pages in Iridium `52fb09c2`; lit page at every restart `6fef7b3f`; Rockbox repair
copies only what is missing `1f8612a5`; covers stay when an update ends early `3189b345`; the card's Linux side
keeps 8 / 4 / 2 GB `6171ea3d`; old Rockbox openers gone `1c21bee1`; other agents' click, read-ahead and USB wait
`3ea2fc6b` `5a242e67` `511f8536`; film sound rate `45592efb`; website part 1 `50901152`, published with the
five small sites.

**Running at 15:20Z**
- Package: `sh $SCRATCH/rel.sh 5 iridium`, log `logs/rel.txt`, result `firmware/.cache/rel/out/Iridium-*-r5-first-flash.zip`.
  Not flashed or booted by anybody. Check it (`unzip -tq`, conduit/runner md5 against `firmware/.cache/rel`), then
  give the owner the file and ask for one flash; after that the line in `docs/evidence/flashed-roms.txt`, then the
  other five with the same script and `tools/publish-flavour-roms.sh`.
- Website helper: big choice of firmware with `?firmware=…&installed=1`; its second commit has to be looked at and
  pushed (`tools/push-public`, and the small sites by clone, copy of docs/ and README.md, push). Then set
  `post_install` for RepriseOS and Rockbox in the updater's catalogue (own branch, pull request).
- Cover test `cov1` in the VM (`runs/ytm-cov1/shots`: albums0, albums1, albums2): do covers vanish after the second
  update in one session?

**Next, in this order**
1. "Update RepriseOS" inside the iPod does nothing: the row writes `request`, the player's image has no python3, and
   the shell updater never looks for it. Plan: a job call from the row that leaves a mark on the Linux side, restart,
   and `podium-emulator` runs `iridium-reprise-update.sh --update` with the working page before the iPod starts.
2. Rockbox: keyboard in the theme's look with a "More" page, theme downloader (tool, add-on with preview and author,
   Get More page, offline set), Liked Music to the end.
3. Iridium menu to remove extensions that are not in the default set; Extension Manager removes `/Reprise/Apps/<id>`.
4. Films in RepriseOS on the player; games' own sound effects; the same keyboard in the desktop, and our RepriseOS
   pages on the system's keyboard object.
5. When the player answers: one announced restart with the whole set, then look at lock screen, restart page,
   Settings > Extensions, Extras > Apps, a downloaded song, films.
