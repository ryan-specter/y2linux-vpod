# Firmware packages

Two things live here: the builder for owner-personalised first-install packages,
and the packages it produced.

```
firmware/
  build-package.py     builder (verifies, personalises, writes sums)
  out/                 built packages (not committed)
  .cache/              downloaded releases and stock images (not committed)
```

## Build a package

```sh
python3 firmware/build-package.py \
  --release firmware/.cache/<release>-first-install.zip \
  --output  firmware/out/y2-1.0.0-beta.9.3.42-ssh \
  --public-key ~/.ssh/y2_ed25519.pub \
  --stock-system firmware/.cache/stock-system.img
```

What the builder guarantees:

- every payload matches its declared SHA-256 (recovery against the release
  checksum list, the rest against the release manifest);
- the scatter file selects **exactly** BOOTIMG, RECOVERY, ANDROID and USRDATA,
  at the stock coordinates, and every protected row is off;
- the data image is ext4, label `Y2DATA`, fixed UUID, contains one root-owned
  `0600` authorized_keys entry, and passes `e2fsck -f -n`;
- the stock system image, if given, contains the five radio files with the
  expected digests (checked here once at download time, and again by the player
  at install time);
- `SHA256SUMS` covers every file and verifies.

It refuses to produce a package if any check fails.

## Current package

`out/y2-1.0.0-beta.9.3.42-ssh/`

| File | Size | Purpose |
| --- | --- | --- |
| BOOTIMG.img | 7.3 MiB | Linux 6.18 kernel + rescue initramfs |
| RECOVERY.img | 7.3 MiB | Update/rollback image |
| Y2ROOT.img | 512 MiB | Root filesystem |
| Y2DATA.img | 800 MiB | Data, with this computer's SSH key |
| MT6582_Android_scatter.txt | — | First install: the four rows above |
| MT6582_preserve_data_scatter.txt | — | Later updates: kernel + root only |
| stock/system.img | 820 MiB | Stock system: radio firmware and the way back |
| flash-mtkclient.sh | — | Linux flashing wrapper |
| manifest.json, SHA256SUMS, README.md | — | Receipt, integrity, instructions |

## Flash

SP Flash Tool: Download Only, load `MT6582_Android_scatter.txt`, verify the four
ticked rows, Download, then connect the switched-off player.

MTKClient: `./flash-mtkclient.sh` (asks for confirmation; requires `mtkclient`).

After the first boot, on this computer:

```sh
tools/y2 net up
tools/y2 wait
tools/y2 ssh
```

## Update later

Flash a newer package with `MT6582_preserve_data_scatter.txt`. It writes only
BOOTIMG and ANDROID; settings, library and radio firmware stay.

## Back to stock

Load the stock scatter, select only BOOTIMG, RECOVERY, ANDROID and USRDATA with
the stock files. Never tick PRELOADER or UBOOT.

## Radio firmware

The package ships the stock image but does not modify the device with it. After
the first boot either copy `stock/system.img` into the player's `Firmware`
folder over USB, or run:

```sh
tools/y2 radio firmware/.cache/stock-system.img
```

The player verifies each radio file against its known digest, keeps the five it
needs, and deletes the copy. It never writes calibration or MAC data.
