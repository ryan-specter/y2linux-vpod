# Iridium first-flash image

This is the image a player can be taken to in a single flash. It is a Y2Linux
first-install release whose system image also carries the vPod, the Iridium
selector, Reborn, Rockbox and its builds, the desktop, the wireless sender and
the reviewed Wi-Fi/Bluetooth/FM firmware.

## Current artifact (2026-12-03)

- Folder: `firmware/out/iridium-9353-guide/Iridium-1.0.0-beta.9.3.53-r4-first-flash/`
- Archive: `firmware/out/iridium-9353-guide/Iridium-1.0.0-beta.9.3.53-r4-first-flash.zip`
- Archive size: **343,343,118 bytes (327 MiB)**
- Archive SHA-256:
  `67feea7daf49567011887dce510f97db801041601df8f1f2ea0de32b3d1d997b`
- Platform: Y2Linux **1.0.0-beta.9.3.53** (`baseline-305`, build commit
  `25f572b10bd28d69568f78ca105e69f40fa555ad`).
- Iridium version: **1.0.0-beta.9.3.53-iridium.4**, update sequence **21004**.
- `Y2ROOT.img`: 512 MiB, **17 MiB free** (4,347 free 4 KiB blocks).
- `Y2DATA.img`: 800 MiB, **522 MiB free** (133,624 free 4 KiB blocks).
- `sha256sum -c SHA256SUMS` passes for every file in the folder.
- `e2fsck -fn` passes on both ext4 images.
- Built with `--no-owner-key --iridium-revision 4`, the 5.5G 1.3 IPSW,
  official Rockbox 4.0, PodBox, RockPod, the desktop root,
  `--radio-firmware firmware/.cache/radiofw` and the verified ARM
  `yt-dlp` 2026.11.23.

This exact archive has **not been flashed or booted**. Everything below under
"Verified in this build" is a host-side check of the images; the live tests
listed later were run on earlier 9.3.42 images with the same components.

## Single-experience builds

The same builder also produces narrower images — iPod software only, one
Rockbox build, or the desktop — that boot straight into that system and keep
the Iridium menu only for radio, networking, USB, SSH and a **Restart** row.
`firmware/iridium-build.py` and its local GUI wrap the flags, and every package
can carry a 4:3 240p–360p splash until the guest's first frame. The contract
the player reads (`/data/podium/experience`), the presets and the firmware
porter's unpacked-image path are in [docs/EXPERIENCES.md](EXPERIENCES.md).

## Wi-Fi, Bluetooth and FM are already in the image

The flash does **not** require a later `system.img` copy. The system image
contains a seed at `/usr/share/podium/seed/podium/radiofw/` holding the nine
reviewed files:

- `WIFI_RAM_CODE_MT6582`, `WMT_SOC.cfg`, `WIFI.defaults`
- `BT.defaults`
- `mt6572_82_patch_e1_0_hdr.bin`, `mt6572_82_patch_e1_1_hdr.bin`
- `modem_1_2g_n.img`
- `mt6627_fm_v1_patch.bin`, `mt6627_fm_v1_coeff.bin`

`S90conduit` copies the seed to `/data/podium/radiofw` on the first start,
verifies `SHA256SUMS`, and hands the folder to Y2Linux's own installer
(`y2-platform firmware install`). If that installer is unavailable it copies
the complete set to `/data/firmware/mt6582` (and the FM files to
`/data/firmware/mt6582/mt6627/`) itself, then restarts the connectivity
service. The files are checked against the platform's reviewed digests both
when the package is built and again on the player, so a mismatched file stops
the install instead of producing a player with a broken radio.

The package builder refuses to produce a radio-less image unless
`--no-radio-firmware` is passed explicitly for a development build. The
current artifact does not use that override.

## Partitions written

Only `BOOTIMG`, `RECOVERY`, `ANDROID` (`Y2ROOT.img`) and `USRDATA`
(`Y2DATA.img`). The scatter files are checked to select nothing else.
Preloader, LK, the partition table, NVRAM, calibration, `PROTECT_*` and
`SECCFG` are never written. `MT6582_preserve_data_scatter.txt` writes only
`BOOTIMG` and `ANDROID` for later updates.

## What is inside

- Y2Linux 1.0.0-beta.9.3.53 kernel and root filesystem.
- The Iridium selector, with systems, Tools, Settings and Help.
- Reborn and its Menu-hold watcher.
- The 5.5G iPod software, version 1.3, and its firmware partition.
- Official Rockbox 4.0, PodBox and RockPod. Each build has its own
  `.rockbox-<id>` folder on the vPod drive and its own
  `/data/podium/rb/<id>` label; music is shared. The runner maps the selected
  folder to `/.rockbox` while that build runs.
- The Iridium desktop at `/data/iridium/desktop`: Xorg, Openbox, PCManFM,
  tint2, LXTerminal, Rhythmbox with libgpod, x11vnc and the wheel pointer.
  The immutable bulk is in `Y2ROOT.img` under `/opt/iridium/desktop-ro`.
- `podium-wireless` (AirPlay 1 RAOP with L16, DLNA AVTransport, CastV2), the
  ALSA tap and the Wireless audio pages.
- `podium-ytauth`, `podium-youtube`, `podium-games` and the library/ingest
  tools. The flash also carries the verified ARM `yt-dlp` at
  `/data/podium/bin/yt-dlp`, so YouTube downloads work without a separate
  install; `ffmpeg` remains optional for conversion and embedded cover art.
- Iridium Settings: Brightness (1-32), Click, auto-start, SSH on/off, SSH
  login, remote desktop and the desktop password.
- SSH **off** by default through `/data/podium/flags/manual/ssh_no`.
  Remove that file over MTP or USB disk mode to enable the Wi-Fi listener.
  No owner key is included.

## First boot

1. Flash with SP Flash Tool **Download Only** (or
   `python3 flash-mtkclient.py /path/to/mtkclient`). Never use
   *Format All + Download* or *Firmware Upgrade*.
2. Let the first setup finish, then restart once.
3. The Iridium selector appears. The first start copies the seed to
   `/data/podium`, installs the radio firmware and starts the selected system.
4. SSH is off. For development, remove `ssh_no` from the player's card root,
   the iPod data-volume root, or `/data/podium/flags/manual/`.

## Verified in this build

- `SHA256SUMS` covers every package file and verifies.
- Both ext4 images pass `e2fsck -fn`.
- The radio seed contains the nine files and its `SHA256SUMS` verifies.
- `Y2ROOT.img` contains the PodBox and RockPod firmware and their drive
  folders, the three Rockbox `.rockbox*` directories, `podium-ytauth`,
  `podium-games`, `podium-youtube`, `podium-emulator`, `podium-wireless`, the
  `S90conduit` radio-install block and the SSH-off flag.
- The seed also carries the verified ARM `yt-dlp` at
  `podium/bin/yt-dlp` (checksum in `seed/SUMS`), so `podium-youtube` finds it
  at `/data/podium/bin/yt-dlp` on first boot.
- `podium-ytauth` is an ARM hard-float binary needing only `libssl.so.4`,
  `libcrypto.so.4` and libc; the 9.3.53 root filesystem provides the OpenSSL
  libraries.
- No owner key is in the image.

## Not verified, and not claimed

- This exact archive was not flashed or booted. The first boot, the radio
  installer and the selector therefore remain a hardware test that needs the
  owner's go-ahead.
- The earlier live results (retailOS real-time audio, Rockbox real-time audio,
  the desktop and Rhythmbox playing the vPod drive, Wi-Fi and Bluetooth from a
  staged radio set) were measured on 9.3.42 images. The same runner and tools
  are in this build, but they were not re-measured on 9.3.53.
- The iPod software's own USB "Connected / Do not disconnect" screens are
  still in progress; the fallback is Linux disk mode with the iPod identity.
- **No real iTunes/Finder sync on a Mac or Windows PC has been observed.** As
  of 2026-12-05T11:39Z the Y2 is on the Linux host with its HFS+ volume mounted
  read-only; the Mac has no `/Volumes/IPOD` and no iPod on its USB bus. The
  current device database is native `0x0d`, 148 tracks, sha256
  `206d7ee13679506c3f91e47b38af573e6d54395ddc402c143a81ed6c717a17a6`, and
  `iTunesPrefs` byte `0x1F` is `1`; `test-itunesdb` passes. The outstanding
  action is to attach the Y2 to the Mac and run Finder's iPod sync; see
  `docs/STATUS.md`.
- The Classic 6G/7G software is encrypted and is not supported.
- AirPlay receiver discovery from the player is still less reliable than a
  manual `airplay:HOST:PORT`; DLNA to the living-room TV was verified earlier.

## Earlier artifacts

`firmware/out/full-r3/` and the older `firmware/out/iridium-flash/` are
9.3.42 builds. They are historical: the r3 image predates radio bundling, and
the earlier image has no desktop. Do not use them for a fresh install when the
9.3.53 artifact above is present.

## Rebuilding

```sh
TMPDIR="$PWD/firmware/.tmp" python3 firmware/make-flash-package.py \
  --release firmware/.cache/rel/Y2Linux-1.0.0-beta.9.3.53-first-install \
  --ipsw firmware/.cache/ipod/iPod_25.1.3.ipsw \
  --rockbox firmware/.cache/rockbox/rockbox-ipodvideo-4.0.zip \
  --rockbox-build "podbox=firmware/.cache/rockbox/podbox-ipodvideo-5g.zip=PodBox|Album art and colours from the playing track" \
  --rockbox-build "rockpod=firmware/.cache/rockbox/rockpod-ipodvideo-5g.zip=RockPod|A modern Rockbox build with its own themes" \
  --radio-firmware firmware/.cache/radiofw \
  --desktop-root firmware/.cache/iridium/desktop-root.tar \
  --no-owner-key --iridium-revision 4 \
  --out firmware/out/iridium-9353-guide
```

`firmware/.cache/radiofw` is derived from the owner's stock
`system.img` with `firmware/poc/radio_firmware.py`; it is a build input and is
never committed. `make-flash-package.py` refuses a package whose radio set is
missing or altered.
