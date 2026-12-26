# 26 Dec 2026 19:32Z — Buffy/API: all six r5 first-install zips are ready; publishing is gated

## r5 zips in `firmware/out/first-install-r5/`

| Flavour | Zip | Size | sha256 |
| --- | --- | --- | --- |
| Iridium Full | `Iridium-1.0.0-beta.9.3.71-r5-first-flash.zip` | 380M | `555fb415d6bd73171ffdad185bc14a8b15643ca62e7a950ff260d2c70f730ce7` |
| RepriseOS | `RepriseOS-1.0.0-beta.9.3.71-r5-first-flash.zip` | 246M | `c054838e5ea77d10ea7ef4c10319a37ab1b7ac77d896dc649fc45e1770a5a81a` |
| Rockbox 6G | `Rockbox-6G-1.0.0-beta.9.3.71-r5-first-flash.zip` | 246M | `43fc23d00820e740bb1148b775dcbcfa2c46e2b9fceca2483cc3a23d4ad6a834` |
| PodBox | `PodBox-1.0.0-beta.9.3.71-r5-first-flash.zip` | 246M | `6e2e5fa13839bc5dcb7dde685e7babd524ed6b80094093ccd88f12d5e0eb3462` |
| RockPod | `RockPod-1.0.0-beta.9.3.71-r5-first-flash.zip` | 246M | `142853fc9eec3fec536926c1f94709649b1b0f00db204874cb941c7f3f81b5c2` |
| iPod Classic | `iPod-Classic-1.0.0-beta.9.3.71-r5-first-flash.zip` | 246M | `b17e2e54d22b3710d59a033a3ad3c8a45ba165d7d6079b168f6b1065d7633a73` |

A local `SHA256SUMS.txt` is in the same folder.

- The missing iPod-Classic r5 zip finished at 19:26Z (`exit 0`, 258 MB, 23 RVX
  extensions, 292 vPod files, boot images verified at byte level). The first
  attempt had failed on disk-full while two builds ran at once.
- `unzip -tq` passed for all six zips.
- `tools/publish-flavour-roms.sh --dry-run --dir firmware/out/first-install-r5`
  printed `dry-run ok (6 flavour(s))` for RepriseOS, Rockbox-6G, PodBox,
  RockPod, iPod-Classic and Iridium Full.

## Cleanup done (only my build leftovers)

Removed `firmware/.cache/release-wt-cycle3/out-r5`, its duplicate RockPod zip,
the stale `firmware/.cache/rel-2aa287fd` clean copy (1.2G), the old r4
`firmware/.cache/release-wt-cycle3/out` (624M), and the copies of
`docs/evidence`, `firmware/out-release` and `games` inside the worktree
(about 1.1G). Disk was 3.3 GiB free at 19:29Z.

## Not published: flash line still missing

`docs/evidence/flashed-roms.txt` still has only its header comment. The
publish script refuses every zip until the sha256 of an owner-flashed r5 zip
has a line there. I did not publish and did not touch that file. If the
owner flashes the r5 Iridium Full zip and confirms it, add that sha256 line
and run `tools/publish-flavour-roms.sh --dir firmware/out/first-install-r5`.

## Y2

The FM lock `agent buffy fm-stage 1798311515` is still present at 19:29Z
(set 18:58Z). I have not changed the device. Latest guest extension set
(23 RVX) is in `firmware/guest/classic-2.0.5/extensions/`; the device has
20 (no better-keyboard, extension-info, report-bug) and its own-extensions /
rootfs are older than r5. I will stage the non-FM additions over SSH once the
FM agent releases the lock, or take over after 30 minutes of lock age per the
lab skill and say so.
