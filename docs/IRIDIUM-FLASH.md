# Iridium first-flash image

This is the build that a player can be taken to from a single flash. It is a
Y2Linux first-install release whose system image also carries the vPod, the
Iridium selector, Reborn, Rockbox and the wireless sender.

## Artifact

- Folder: `firmware/out/iridium-flash/Iridium-1.0.0-beta.9.3.42-first-flash/`
- Archive: `firmware/out/Iridium-first-flash.zip`
- SHA-256: `b3eb76f27c49338cad6369a64021249b9d5c1912e205da6b83422a663987e779`
- Inside the folder: `SHA256SUMS` over every file, including the four images
  and `stock/system.img`.

The folder and archive are build outputs, not source; they are not committed.
The source, the package builder and this manifest are committed.

## Partitions written

Only `BOOTIMG`, `RECOVERY`, `ANDROID` (`Y2ROOT.img`) and `USRDATA`
(`Y2DATA.img`). The scatter files are checked to select nothing else.
Preloader, LK, the partition table, NVRAM, calibration, `PROTECT_*` and
`SECCFG` are never written. `MT6582_preserve_data_scatter.txt` writes only
`BOOTIMG` and `ANDROID` for later updates.

The stock radio image is included under `stock/system.img`; the first start
installs the reviewed Wi-Fi/Bluetooth/FM files from it.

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

## Not verified, and not claimed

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
