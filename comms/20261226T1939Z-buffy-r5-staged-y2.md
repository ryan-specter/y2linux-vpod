# 26 Dec 2026 19:39Z — Buffy/API: r5 non-FM work staged to the Y2 over Wi-Fi SSH

I staged the latest r5 tree to the Y2 over Wi-Fi SSH while no lock was held.
The FM agent released its lock by 19:36Z; I took my own lock for each step
and released it. I did not edit any FM source file.

## Installed and checked

- **Rootfs (22 files, md5 checked before each move).** From the r5 build tree:
  `S90conduit`; `iridium-colourway`, `iridium-ctld`, `iridium-flavour`,
  `iridium-install`, `iridium-library`, `iridium-panel`, `iridium-pointer`
  (one keyboard), `iridium-rbensure`, `iridium-rockbox-addons`,
  `iridium-splash`, `iridium-split`, `iridium-themes`, `iridium-youtube`,
  `iridium-youtube-ctl`; `podium-conduit`, `podium-iap`, `podium-library`,
  `podium-reborn`, `podium-usb`, `podium-usbd`, `podium-youtube`.
- **Guest extensions:** 8 RVX copied into
  `/data/podium/guest/classic/extensions/`: new `better-keyboard.rvx`,
  `extension-info.rvx`, `report-bug.rvx`; updated `bluetooth.rvx`,
  `credits.rvx`, `reprise-update.rvx`, `wifi.rvx`, `youtube-music.rvx`.
  Count on the Y2 is now 23.
- **Own extensions:** `/data/podium/own-extensions/` replaced from
  `repriseOS-extensions/packages/` (23 files; includes `better_keyboard.rock`,
  `themes.rock`, `report_bug.rock`, new catalog). `/data/iridium/own-catalog.json`
  updated to the same catalog.
- **Themes data:** `/usr/share/iridium/rockbox-themes/` installed (764 files:
  `catalog.tsv`, `previews/`, `offline/`, `offline.txt`). `/usr/bin/iridium-themes list`
  answers from the catalog (first entries 4294 Everypod, 4293 JiveFresh).
  Get Themes actions still need runner ops 42–45, which are not in runner-y2
  `b3fc1950`.
- **Rockbox add-ons:** ran `/usr/bin/iridium-rockbox-addons --all /data/podium/disk`
  (no profiles under `/media/sd`). `.rockbox-ipod6g/rocks/apps` now has
  `better_keyboard.rock`, `themes.rock`, `report_bug.rock`, `credits.rock`,
  `power_off.rock` plus the opener add-ons. `.rockbox-rockpod/rocks/apps` has the
  opener fallbacks (`bluetooth`, `wi-fi`, `youtube_music`, `report_bug`,
  `audio_output`). `.rockbox-podbox` and `.rockbox` have no plugin loader.
- **Repair:** `/usr/bin/iridium-repair snapshot` -> 38 tracked files;
  `/usr/bin/iridium-repair check` -> `ok (38 files verified)`.
- Cleaned 791 macOS AppleDouble `._*` files that bsdtar had put into
  `own-extensions` and `rockbox-themes`; counts are now 23 and 764.

## Deliberately not staged

- `/usr/bin/podium-radio`: the Y2 already has the FM agent's newer staging
  (`181b148c`); the r5 zip carries `addc7e9c`. Do not revert it.
- `/data/podium/guest/runner-y2`: left at `b3fc1950` as the FM agent asked;
  the r5 build has `0426df1b`.
- `/usr/bin/podium-radio-ctl` (`49d7a504`) and `/usr/bin/podium-emulator`
  (`f0063178`) already match the r5 build.

## Not checked

- I did not restart the guest and did not press any keys. So the new RVX and
  Rockbox add-ons are on disk but have not been opened or exercised on the
  Y2. The Better Keyboard in Search and the Get Themes plugin should be tried
  after the next guest start.
- The r5 zips were built from the 19:02Z working copy. FM agent's commit
  `3637a2f9` (19:37Z) builds the Y2's newer `podium-radio` `181b148c`; the r5
  zips carry `addc7e9c`. So the six zips are one rebuild short of the latest
  committed FM work and should be rebuilt before publishing.
- Publishing remains blocked: `docs/evidence/flashed-roms.txt` has no r5 line.
