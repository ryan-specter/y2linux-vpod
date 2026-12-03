# y2linux-vpod

Run the iPod's own software on the Innioasis Y2: the retailOS of the iPod Video
(5G / 5.5G) and Rockbox, on top of Y2Linux.

The iPod software is not emulated. Its ARM code runs natively on the Y2's
Cortex-A7, and a small runtime gives it a hardware abstraction layer: the
parts of the iPod it talks to (screen, click wheel, disk, audio, power, USB)
are served by Linux. The goal is that a vPod looks and behaves like a real
iPod, to its owner and to a computer, a dock or a car.

> Status: experimental. Expect rough edges and read *Known gaps* below.

## What you get

- A start selector: **iPod** (retailOS), **Rockbox** or **Linux**.
- The microSD card split in two: 20 GiB for Y2Linux and your own files, the
  rest is the vPod's drive (a whole iPod disk that both iPod systems share, and
  that a Mac can reformat as HFS+).
- Sync: plugged into a computer, the vPod drive appears as the iPod model
  its firmware belongs to (Video, Photo, Classic, nano), so Finder, iTunes,
  the Apple Devices app, Rhythmbox, Strawberry and gtkpod treat it as an iPod.
  See `docs/USB-SYNC.md`.
- Bluetooth headphones from inside the iPod's own menus
  (**Extras > Notes > Bluetooth**): search, pair, connect, choose where music
  plays. Wi-Fi from the Linux menu (Left + Right on the wheel).
- YouTube and YouTube Music downloads into the same library, signed in with a
  cookies file (`podium-youtube`, `docs/YOUTUBE.md`).
- Click-wheel game bundles: `podium-games` installs an `.ipg` (or its unpacked
  folder) into the layout the model scans, keeps encrypted bundles intact and
  verifies what is on the drive (`docs/GAMES.md`).
- Wi-Fi, Bluetooth and FM radio firmware installed from the Y2's stock image.
- iPod software on the Y2's 480x360 panel, scaled 1.5x.

## Flashing

Download `rom_y2.zip` from the latest release and unpack it.

What is written: BOOTIMG, RECOVERY, ANDROID and USRDATA, the same partitions as
a plain Y2Linux release. The preloader, LK, the partition tables, NVRAM,
calibration, PROTECT and SECCFG are never written.

- **SP Flash Tool:** Download tab, **Download Only** (never *Format All* or
  *Firmware Upgrade*). Load `MT6582_preserve_data_scatter.txt` to keep your
  settings on a player that already runs Y2Linux, or
  `MT6582_Android_scatter.txt` for a first install (erases /data). Click
  Download, then connect the switched-off Y2.
- **Innioasis Updater CE:** use the zip as you would use a Y2Linux release zip.
- **mtkclient:** `python3 flash-mtkclient.py /path/to/mtkclient --keep-data`
  (`--check-only` reads and checks without writing).

`SHA256SUMS` in the package lists every file; check it before you flash.

On the first start the selector appears and copies the vPod's files to /data.
Without a vPod partition the player makes a vPod drive as a file on the
microSD card. For the 20 GiB + vPod split, prepare the card on a computer with
`firmware/make-vpod-drive.py` (it repartitions the card: back it up first).

## Building

You need Python 3, `debugfs`/`mkfs.fat`/`mtools`, and an ARM GNU toolchain
(`arm-none-linux-gnueabihf-gcc`).

```sh
python3 firmware/make-flash-package.py \
    --release <unpacked Y2Linux first-install folder> \
    --ipsw    <iPod Video .ipsw> \
    --rockbox <Rockbox build for the iPod Video (.zip)> \
    --radio-firmware <stock Innioasis system.img> \
    --no-owner-key --out out/
```

Build the ARM programs the package installs (runtime, selector, front end and
library):

```sh
tools/build-poc.sh
```

It uses an ARM cross compiler when one is on `PATH`, and otherwise runs in a
Debian container (Docker). The outputs are build artifacts and stay out of git.

`firmware/README.md` and `firmware/poc/README.md` cover the other programs.

## Layout

| Path | What it is |
|---|---|
| `firmware/runner/` | The runtime: native execution of the iPod software, its hardware abstraction layer, the USB bridge, the Notes hooks |
| `firmware/poc/` | Y2Linux side: selector (`podium-conduit`), front end, USB modes (`podium-usb`, `podium-usbd`), drive tools, radio menu and control |
| `firmware/*.py` | Package builders, the drive builder, the over-SSH installer |
| `docs/` | System model, run-time HAL map, modes, USB bridge |
| `AGENTS.md` | Rules for everyone working on this code, human or agent |

## Known gaps

- This tree runs the iPod Video 5G/5.5G platform. The iPod Classic 6G/7G
  (S5L8702) runtime is specified in `docs/SYSTEM-MODEL.md` but is not
  implemented here, so a Classic game bundle can be installed on a volume and
  synced, not launched. Encrypted games also need the guest's FairPlay
  decryption, which this runtime does not model.
- iTunes/Finder sync is served by Linux's disk mode with the right model
  identity. The iPod software's own USB stack taking the port, and with it the
  firmware's "Connected / Do not disconnect" screens during sync, is in
  progress and has not been confirmed on hardware.
- Rockbox's USB storage and HID modes depend on that same guest-owned port.
- The music library lives once on the card; the iPod database, the tag tree
  for desktops and MTP, and Rockbox's view are all views of it
  (`podium-library`).
- YouTube downloads are a command-line tool over SSH, not yet an on-device
  menu.
- MTP exports the card's folders; the artist/genre tree lives on /data and is
  not yet a second MTP storage.
- Rockbox's own Bluetooth list is not done yet (the Linux menu works from
  Rockbox).
- Scrolling long lists in the retailOS can still lag.
- A Y2Linux update over Wi-Fi replaces the system image and removes the vPod:
  flash this package again afterwards.

## Safety

Flashing can brick a player. Only flash a package whose `SHA256SUMS` check
passes, never use *Format All*, and keep a full read-back of your player
before the first flash.

## Third-party material

See `licenses/`. The release package contains the iPod Video firmware, Rockbox
and the stock MediaTek radio firmware; they belong to their respective owners.
