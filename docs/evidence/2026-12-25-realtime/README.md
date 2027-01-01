# Real-world Y2 checks, 25 December 2026

Owner request: test the iPod Classic firmwares on the Y2 against real-world
usage, using this Mac's camera and microphone and what the player itself
reports. Fixes and releases run in the Grok Build desktop chats; this folder
holds the independent observations.

## Ground rules

- Read-only checks need no device lock. Anything that starts, stops or
  changes a guest or the USB view takes `/data/podium/LOCK` first and removes
  it on exit (or says who took over a lock older than 30 minutes).
- A picture is one camera frame of the real player (`tools/cam-shot`). A sound
  claim needs a microphone recording (`tools/audio-mic-check`). Logs alone do
  not prove that a person can see or hear the result.
- Do not write the player while another job holds a fresh lock.
- No flash, no preloader, no bootloader, no partition table.

## Scenarios to run on the Y2

Each firmware is exercised as a person would use it, not only booted.

| # | Scenario | How it is checked |
| --- | --- | --- |
| 1 | Power on, selector, start each firmware | camera frames of the menu and each first screen |
| 2 | RepriseOS 0.5.5: boot, browse, play a song | camera frames, `tools/e2e-guest.sh` keys, mic check |
| 3 | iPod Classic 2.0.5 (Apple OS): boot, browse, play a song | camera frames, keys, mic check |
| 4 | Rockbox 6G 4.0: boot, browse, play a song, plugins | camera frames, keys, mic check |
| 5 | PodBox 26.12.19: boot, browse, play a song | camera frames, keys, mic check |
| 6 | RockPod 5.5: boot, browse, play a song | camera frames, keys, mic check |
| 7 | Iridium Full: desktop, Extensions menu, package download rows | camera frames, device logs |
| 8 | Backlight and lock timeout with the guest stopped | camera frames at 0, 3 and 10 s, backlight file |
| 9 | USB cable: disk mode, Mac sees the volume, eject | Mac USB list, mount, device logs |
| 10 | Idle and charging: percentage, temperature, drain | device battery, thermal and charger logs |
| 11 | Hold switch and sleep/wake | camera frames and guest state |
| 12 | Switching firmware without a reboot | device mode file, camera frames |

## Observed so far

- 20:55Z `frame-2055.png`: camera sees the Y2, screen dark.
- 20:48Z to 21:04Z, SSH `root@192.168.1.214` with `~/.ssh/y2_ed25519`:
  mode `reprise`, guest stopped, backlight 0, battery charging, thermal zones
  about 47 C, `/data/podium/LOCK` held by `grok-usb-alt repro 1798230510`
  since 20:28Z.
- Repo state: local HEAD `37f8fe39`, `origin/main` `84bee4bf`; `firmware/out`
  empty; 5 GiB free on the data volume.

## Rockbox 6G theme (21:25Z to 21:39Z)

- Symptom: Rockbox 6G booted with the plain default look (no cabbiev2 grey
  ROCKBOX backdrop, tiny icons); `panel-rockbox6g-now.png`.
- Cause: the microSD card's `/.rockbox-ipod6g` held only `FSCK0000.000`,
  `playername.txt`, `.resume.cfg` and `rocks/` (addons); the complete stock
  4.0 build (`Version: 4.0`, 19.1 MiB, cabbiev2) was only in
  `/data/podium/disk/.rockbox-ipod6g`. The runner log named the card folder:
  `rockbox root: .rockbox-ipod6g is this build's .rockbox (cluster 13)`.
  The card is the Rockbox view drive (`/dev/mmcblk1p2`); the package update
  had refreshed internal storage only. The card's `/.rockbox` also holds an
  old PodBox copy, and `/usr/bin/iridium-rbensure` is not in the Y2 image
  (emulator built 09:20Z, before commit e141c314).
- Repair on device: stopped guest, ran `iridium-rbupdate ipod6g --from-disk`
  (`ok restored ipod6g`); removed a test `config.cfg` from internal and card
  folders to confirm the theme is the build default; booted
  `rockbox:ipod6g`. Panel shows cabbiev2 grey backdrop, ROCKBOX logo, tango
  icons: `panel-rockbox6g-repaired.png`, `panel-rockbox6g-repaired-nocfg.png`.
- Code: `firmware/poc/iridium-rbensure` now also treats a card folder as
  incomplete when `rockbox.ipod` is present but a top-level entry of the
  internal build is missing or a staged directory is empty (a `cp -a` on FAT
  can stop after `rockbox.ipod`). `test-rbensure.sh` and
  `test-rbupdate-ipod6g.sh` pass on the host.
