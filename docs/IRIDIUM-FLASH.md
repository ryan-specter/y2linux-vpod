# Iridium first-flash image

This is the build that a player can be taken to from a single flash. It is a
Y2Linux first-install release whose system image also carries the vPod, the
Iridium selector, Reborn, Rockbox and the wireless sender.

## Artifact with the desktop and the wireless sender (current)

- Folder: `firmware/out/full-r3/Iridium-1.0.0-beta.9.3.42-r3-first-flash/`
- Archive: `firmware/out/full-r3/Iridium-1.0.0-beta.9.3.42-r3-first-flash.zip`
- Measured size: archive **328,062,637 bytes (328.1 MB)**; `Y2DATA.img`
  **838,860,800 bytes (800 MiB)**, **291,282,944 bytes used**, 547.6 MB free;
  `Y2ROOT.img` **536,870,912 bytes (512 MiB)**, 36.0 MB free.
- Archive SHA-256:
  `79b0fbade6e28e307184e8ca214a9459a8be7f33a18ee1c775998490e09e6a7c`
- `SHA256SUMS` checks clean; both ext4 images pass `e2fsck -fn`.
- Everything in the build below, plus: the Iridium desktop in `Y2DATA.img`
  at `/data/iridium/desktop` (ready at the first boot; see
  [DESKTOP.md](DESKTOP.md)), the desktop's `apk`/`neofetch` work, Reborn
  reading the iPod drive, the USB port following the experience, the
  restyled Wi-Fi/Bluetooth/wireless pages, `loop.ko`/`uinput.ko`, the test
  keypad, the real-time runtime (`aa2f3b8a`: Rockbox audio at full rate),
  Linux disk mode as the default USB sync path, and Tools > Install iPod
  software (IPSW from the SD card).
- Built with `--no-owner-key --iridium-revision 3 --desktop-root
  firmware/.cache/iridium/desktop-root.tar` and the PodBox/RockPod builds;
  no `--radio-firmware` input was present, so this archive carries no stock
  radio firmware. Same four partitions; not flashed yet: flashing needs the
  owner's go-ahead.
- The build stages several GB under `TMPDIR`. When `/tmp` is a small or full
  tmpfs, run it with `TMPDIR="$PWD/firmware/.tmp"`; otherwise the build stops
  with `No space left on device` before it writes the images.

### Desktop bulk split

The desktop is larger than the data image allows when it is carried whole.
The immutable bulk (`usr/share/` and `usr/lib/libLLVM.so.22.1`) is in
`Y2ROOT.img` under `/opt/iridium/desktop-ro`; `Y2DATA.img` carries the rest,
with `usr/share` as empty mount targets and no `libLLVM`. `iridium-desktop`
bind-mounts both paths read-write before starting the session, so `apk` can
still update them. `Y2ROOT` has 8,026 split files (including 2,725 symlinks);
`Y2DATA` has 4,219 desktop entries plus the 11 release entries. `Y2DATA`'s
`/iridium/desktop/usr/share` has zero regular files and `libLLVM` is absent
there.

### Sender and per-fork config in the artifact

- `Y2ROOT.img` carries `/usr/bin/podium-wireless` (AirPlay RAOP, DLNA
  AVTransport, CastV2), `/usr/bin/podium-radio` (the Wireless UI: "Search
  for receivers", "Looking for AirPlay, DLNA and Cast receivers..."),
  `/usr/bin/podium-emulator`, `/usr/bin/podium-reborn` and
  `/usr/lib/podium-wireless-tap.so`.
- The per-fork config is shipped and used: `podium-config.h` maps `ipod` to
  `/data/podium/config/ipod`, `rockbox` to `/data/podium/config/rockbox`,
  `rockbox:<id>` to `/data/podium/config/rockbox-<id>`, and Reborn to
  `/data/podium/config/reborn`; each gets `wireless/`, `home/`, `state/`,
  `cache/` and `share/`. The artifact's binaries contain
  `/data/podium/config`, `rockbox-%s`, `.rockbox-%s` and `PODIUM_CONFIG_DIR`.
- `podium-emulator` keeps each Rockbox build's own `/.rockbox-<id>` and
  `/data/podium/rb/<id>` label; the Wireless UI reads and writes only the
  active fork's `wireless` directory.

## Earlier artifact (no desktop)

- Folder: `firmware/out/iridium-flash/Iridium-1.0.0-beta.9.3.42-first-flash/`
- Archive: `firmware/out/Iridium-first-flash.zip`
- SHA-256: `c321fc512c2439e0b2e0c2dccd36bfcf8dc32a84274a8973fcbe11c630e40818`
- Inside the folder: `SHA256SUMS` over every file, including the four images.
  The stock radio image is **not** in this archive; the builder records
  `radio_firmware: not included` (see below).

The folder and archive are build outputs, not source; they are not committed.
The source, the package builder and this manifest are committed.

## Partitions written

Only `BOOTIMG`, `RECOVERY`, `ANDROID` (`Y2ROOT.img`) and `USRDATA`
(`Y2DATA.img`). The scatter files are checked to select nothing else.
Preloader, LK, the partition table, NVRAM, calibration, `PROTECT_*` and
`SECCFG` are never written. `MT6582_preserve_data_scatter.txt` writes only
`BOOTIMG` and `ANDROID` for later updates.

Current packages carry the reviewed radio firmware (Wi-Fi, Bluetooth, FM and
modem files) in `/data/podium/radiofw`. `S90conduit` verifies and installs it
on the first start, so the owner does **not** copy `system.img` to the player
after flashing. Older r1-era artifacts that predate this inclusion are noted
above only for their historical manifests.

## What is inside

- Y2Linux 1.0.0-beta.9.3.42 kernel and root filesystem.
- The Iridium selector (the former Podium menu), now titled **Iridium**.
- Reborn and its Menu-hold watcher.
- The 5.5G iPod software, version 1.3, and its firmware partition.
- Official Rockbox 4.0, PodBox and RockPod. Each fork has its own drive
  folder, `.rockbox-podbox` or `.rockbox-rockpod`, and its own
  `/data/podium/rb/<id>` label; the runtime maps the selected folder to
  `/.rockbox`. Music is shared.
- `podium-wireless` (AirPlay 1 RAOP with unencrypted L16, DLNA
  AVTransport, CastV2), the ALSA tap, and the Wireless audio pages.
- Iridium Settings: **Brightness** (1-32) and **Click** (Vibrate/Off). The
  settings are `/data/iridium/brightness` and `/data/iridium/click`; the
  selector scales the panel and every guest level, and the click is a 20 ms
  `FF_RUMBLE` pulse on the `regulator-haptic` motor in the selector, the guest
  front end, the radio overlay, the Reborn watcher and the desktop pointer.
- SSH **off** by default through `/data/podium/flags/manual/ssh_no`.
  Remove that file over MTP or USB disk mode to enable the Wi-Fi listener.
  No owner key is included.

## Verified before publishing

- `SHA256SUMS` checks clean inside the folder.
- `Y2ROOT.img` is ext4-clean and contains the wireless binary, tap, menu,
  Reborn, radio helper, the two Rockbox folders, the 5.5G images and the
  SSH-off flag; the dynamic sender resolves `libssl.so.4` and
  `libcrypto.so.4` on the player.
- DLNA: the device sent a test tone to the Living Room TV; the TV reported
  `CurrentTransportState=PLAYING`, `CurrentTransportStatus=OK`,
  `CurrentSpeed=1`.
- Tap: a WAV played by `aplay` with `LD_PRELOAD=podium-wireless-tap.so` took
  the same path, and the TV still reported `PLAYING`.
- AirPlay: against a controlled RAOP receiver, OPTIONS, ANNOUNCE, SETUP,
  RECORD and SET_PARAMETER completed and 1,420-byte RTP packets arrived.
- Host, this rebuild: the changed static ARM binaries build warning-free. The
  brightness header test checked default 32, a write of 16 read back in the
  same second, 16 of 32 scaling to 8, and a later write of 4 persisting. The
  click header test uploaded an `FF_RUMBLE` effect and wrote a pulse to the
  host's real FF device (same code path, only the device name changed for the
  host; the Y2 haptic exposes `FF_RUMBLE`).
- Package: `sha256sum -c SHA256SUMS` is clean; the builder's `e2fsck` passed;
  `Y2ROOT.img` carries the new binaries (`podium-conduit` 414872 bytes,
  `podium-emulator` 357856, `podium-radio` 349360, `podium-reborn` 341144).

## Not verified, and not claimed

- **The live player was not updated in this rebuild.** Claude's
  `claude iridium-desktop-test 1796088649` lock was still present and the
  player was in `linux` mode; no restart or redeploy was made. The live vPod
  brightness levels, click, audio with the tap and Iridium-menu toggles,
  including reboot persistence, are therefore **not** verified for these
  binaries. The archive is a host-built candidate, not a flashed or validated
  image.
- The archive was **not flashed** and was not booted from the images in this
  session. The live player was updated independently.
- The only unencrypted firmware available is the 5.5G 1.3 IPSW. The Classic
  6G/7G IPSWs present are encrypted and the installer correctly refuses them;
  this package does not boot a Classic retail OS.
- Cast has no receiver on the LAN; the CastV2 path is implemented but not
  end-to-end tested.
- AirPlay discovery from the Y2 has not found the MacBook receiver; manual
  `airplay:HOST:PORT` is tested. The TV answers HTTP but not SSDP from the
  player, so `dlna:URL` is the reliable TV path.
- The LXDE desktop is **not in this image**. The Y2Linux image has no Xorg,
  LXDE or libgpod, and the data filesystem has only about 186 MB free. See
  `DESKTOP.md` for the constraint and proposed integration.

## First boot

1. Flash with SP Flash Tool **Download Only**, or
   `python3 flash-mtkclient.py /path/to/mtkclient`.
2. Let the first setup finish, then restart once.
3. The selector appears. The first start copies the seed from
   `/usr/share/podium/seed` to `/data/podium` and starts the selected system.
4. SSH is off. For development, remove `ssh_no` from the player's card root,
   the iPod data-volume root, or `/data/podium/flags/manual/`.
