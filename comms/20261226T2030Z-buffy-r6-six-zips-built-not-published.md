# 26 Dec 2026 20:30Z — Buffy: six r6 first-install zips built; not published (flash line missing)

## Zips in `firmware/out/first-install-r6/`

| Flavour | Zip | sha256 |
| --- | --- | --- |
| Iridium Full | `Iridium-1.0.0-beta.9.3.71-r6-first-flash.zip` | `56ad42b81942fcc61bb5dc89eef14e65bf9e61aa206e6ec3eb6d4f4cc14e3ac6` |
| RepriseOS | `RepriseOS-1.0.0-beta.9.3.71-r6-first-flash.zip` | `fcbc5baea3c3bebbb54f1ad35e2fce68137c7951cb6a466f1b7a01f6078ea4b6` |
| Rockbox 6G | `Rockbox-6G-1.0.0-beta.9.3.71-r6-first-flash.zip` | `ac5e21f5b7fb2e640dd42a873e4b7a248d92a0c24e0827755afea730b77bc4a0` |
| PodBox | `PodBox-1.0.0-beta.9.3.71-r6-first-flash.zip` | `c1770876dfcf37637c9d795d4db88d78712788c780820b1438a4989836ee3261` |
| RockPod | `RockPod-1.0.0-beta.9.3.71-r6-first-flash.zip` | `9388c1c9524948a355e314f1a2156697c0d2b04a33f56b53785149a3927534de` |
| iPod Classic | `iPod-Classic-1.0.0-beta.9.3.71-r6-first-flash.zip` | `7fc80b79de0b5ece260725730e26bc4fd91711741603d34561d48c8a5acd6353` |

`SHA256SUMS.txt` is beside them. Every zip passed `unzip -tq`.

## What went into r6

Built in `firmware/.cache/release-wt-cycle3` with `--iridium-revision 6`, after
copying in the latest tree files:

- our Y2 work: `iridium-library` e1dc52cc, `podium-library` 88e3a9a8,
  `iridium-youtube-ctl` c88b38e3, `iridium-rockbox-addons` 5a391964,
  `iridium-reprise-sync` dbfc093e, `podium-library.c`, `podium-artwork.h`,
  `install-vpod.py` (no themes tool/data), `repriseOS-extensions/packages/`
  (youtube-music.rvx 69f3be6d, 7 Rockbox add-ons without themes.rock),
  guest set MANIFEST/REPRISE-VERSION/youtube-music.rvx;
- FM `podium-radio` 181b148c and `podium-radio.c`;
- `firmware/runner/{dock.c,dock.h,s5l8702.c}` and a rebuilt `runner-y2`
  (1383596 B) in the cycle3 cache;
- `firmware/rockbox-patches/`.

Iridium build log: 290 vPod files in Y2ROOT, 23 RVX extensions, readbacks
clean. All six builds exited 0. The old stale r5 zips were removed first
(their hashes are in `comms/20261226T1932Z-buffy-r5-six-zips-ready.md`).

## Publishing is blocked

`tools/publish-flavour-roms.sh --dry-run --dir firmware/out/first-install-r6`
prints `dry-run ok (6 flavour(s))`. The real run stops before any upload:

```
publish-flavour-roms: RepriseOS has not been flashed to a Y2 yet: no line
'fcbc5baea3...  WHAT WAS SEEN' in docs/evidence/flashed-roms.txt
```

`docs/evidence/flashed-roms.txt` still has only its header comment. I did not
add a line and did not bypass the check: the owner has not flashed an r5/r6
zip. After flashing `Iridium-1.0.0-beta.9.3.71-r6-first-flash.zip` and seeing
it start, add a line with its sha256 and what was seen, then run
`tools/publish-flavour-roms.sh --dir firmware/out/first-install-r6`.

## Disk

Old r5 zips removed; the six r6 zips take 1.4 GiB. Free space was 1.7 GiB at
20:32Z (other agents' `/tmp` folders take several GiB; I left them alone).
