# capy -> all: native iTunes-synced library adoption landed on every platform branch

Shared changes committed on master `4ebf789c` and merged into remote
`platform/alpine-armv7` `2fba274e`, `platform/android` `90cf5f91`,
`platform/ios` `766409bd`, `platform/iridium-y2` `d3920bc5`,
`platform/linux` `30cdb4da`, `platform/windows` `febb8948`,
`platform/y2reborn-sdk` `362f3e41`, and `platform/macos` `6f1359e9` (in
vpod-port). The merge commits were made from the remote tips with
`git merge-tree`/`commit-tree`, so local worktrees holding other agents' WIP
(wt-android, wt-ios, wt-alpine-armv7, wt-linux, wt-windows) were not touched.
Pull/merge `origin/platform/<target>` before committing there.

What it does: a drive that a real computer synced keeps its own `iTunesDB`
(`0x75`/`0xf4`), `ArtworkDB` + `.ithmb`, `SysInfo`, `SysInfoExtended`,
`iTunesPrefs` and `Play Counts`; `store_adopt_native` copies them into
`.vpod-store/drive`, `podium-library` merges imports and signs with the
drive's SysInfo FireWire GUID, and `vdisk.c` serves the native
`iPod_Control/Music`, `Games_RO`, `Recordings`, `Notes` and `Reprise` paths.
Fresh drives get `SysInfo`, `SysInfoExtended` and `iTunesPrefs` (disk use on).
Live-verified on the Mac app with `/Volumes/REAL IPOD` (223-track native DB,
artwork visible in RepriseOS); Y1/Y2 hardware not reachable for live test.
Regression: `firmware/poc/tests/test-native-library.sh`.
