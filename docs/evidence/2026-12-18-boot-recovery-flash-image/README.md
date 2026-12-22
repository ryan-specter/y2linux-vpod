# 2026-12-18 boot-recovery flash image (r6, corrected)

> **Update:** r7 (`firmware/out/Iridium-1.0.0-beta.9.3.53-r7-first-flash*`) is
> the current package with the vPod profile features; see
> `docs/evidence/2026-12-18-vpod-profiles-and-r7/`. This r6 package remains the
> clean-HEAD fallback.

## Result

Built a corrected flashable Iridium package from the known-good committed
state (HEAD `da2e006`) after the r5 image was reported DOA:

- Folder: `firmware/out/Iridium-1.0.0-beta.9.3.53-r6-first-flash/`
- Archive: `firmware/out/Iridium-1.0.0-beta.9.3.53-r6-first-flash.zip`
- Archive size: **194,640,190 bytes**
- Archive SHA-256:
  `963bfc05bc0ef7892bd7c24b6b6a271031c1a47813d0de9b6591c06d7324a68c`
- Image SHA-256:
  - `Y2ROOT.img`: `919d4be04338e47b88f39c3397cfe769ecbd22427fade4455430b31bac31ab34`
  - `Y2DATA.img`: `13a78c418a3b1616687dbd5fde344b28550c8494ec35f31804c3583f96fc9128`
  - `BOOTIMG.img`: `13fcaf81724994642cd792a8d7e0d4e215a3c7e23fdf58e1cfdecdf1744732fe`
  - `RECOVERY.img`: `2c053adc98213863ab3c0347df0edfe0b10bac05c0eb7238af5e299d605cc2f4`

The package is Iridium revision 6 (update sequence `21006`), stamp
`vpod-c428dec918b4e44f`, 486 vPod files. It offers RepriseOS and Rockbox
(Video stock plus Classic 6G), hides Desktop/Reborn/YouTube UI rows, keeps SSH
on with the owner's public key, and allows Wi-Fi SSH while a guest runs.

## Why r5 was DOA

The r5 image was built from HEAD plus uncommitted 08:49-10:32 runtime changes
that were never deployed or tested on the unit:

| Problem in r5 | Effect | r6 fix |
| --- | --- | --- |
| `podium-emulator` `63c5137...` and runner `c5ef5a88...` were built from the dirty tree (wheel-detent HLE hook removed, hold-switch enforcement, video-plane changes). The known-good deployed binaries from HEAD were `podium-emulator` `4061dbb1...` and runner `685eed83...`. | The language screen could not be navigated; the dirty wheel/hold changes are the likely cause. | Rebuilt from clean HEAD `da2e006`: `podium-emulator` `4061dbb1...`, runner `78538ecd...` (HEAD source; MD5 differs from the 05:45Z build, same size, no `guest-hold` string). |
| Fresh USRDATA had no `/podium/bin/podium-video`. | Video playback had no decoder helper. | Staged the known-good helper `9763fcbd...` in the seed at `podium/bin/podium-video` -> `/data/podium/bin/podium-video`. |
| Fresh USRDATA had no `/podium/classic-view/real/` and no `/podium/fw-38.9.0.5`. | The Classic guest fell back to `classic-disk.img` instead of the owner's microSD vPod drive view, so it booted to the language screen. | Staged the owner's view files and `fw-38.9.0.5` `6ee732ab...` in Y2DATA. |

The r5's `podium-emulator` and runner were the unverified dirty builds. The
known-good state is the committed HEAD `da2e006`; its components were
live-verified on 2026-12-18 at 00:54Z (iTunes sync), 01:57Z (Get Games),
05:12Z (video playback), and 05:57Z (final clean state). The r6 image itself
was not live-verified. The dirty runtime changes remain in the worktree and
are not in r6; `firmware/.cache/dirty-runtime-20261218.patch` holds a backup
of them.

## What r6 contains

- Git HEAD: `da2e006` (`vpod: hand over truthful source, video library fixes
  and Movies sync evidence`).
- HEAD binaries in `Y2ROOT.img`:
  - `/usr/bin/podium-emulator` `4061dbb1e30e11e8f3ad52ff4354d9d6`
  - `/usr/bin/podium-conduit` `2fc34be76635f129522d65a1787441d4`
  - `/usr/bin/podium-library` `3c6038ec8ee36bb7679cdf69aa34a8c4`
  - `/usr/bin/podium-usbd` `4975187a76bc0e1979c929498b0eedca`
  - `/usr/bin/iridium-games` `9f0633a295ffae063d39d036490f8bab`
  - `/usr/bin/iridium-library` `e171d445b677b71cc62a4295114565a1`
  - `/usr/bin/iridium-repair` `296864f868d81b81b37ff9ff5da737ab`
  - `/usr/bin/iridium-pointer` `7304d7369b4fcdcb8b2fe44e163d3189`
  - seed `/podium/guest/runner-y2` `78538ecd85ea2cd440f292fa130ba4c5`
  `iridium-pointer` is a fresh HEAD build (`7304d736...`); the readback/live-deployed
  one was `8f724021...`. It is unused in this `--no-desktop` package.
- Video helper: seed `podium/bin/podium-video` `9763fcbdc26824c328053678b99d23db`
  (the Dec 18 build with `audio_rate=`), installed to
  `/data/podium/bin/podium-video` on first boot.
- Classic library view in `Y2DATA.img` at `/podium/classic-view/real/`:
  - `classic-view.img` `1d2b3d37734889c0c506274383f7e650`
  - `classic-view.size` `94f13598a4f8f108d6ea2e9b4ee9b703` (103,673,028,608 bytes)
  - `classic.extents` `8c8d3cb29b02e095f3f269245289cdd7`
  - `classic.extents.w` `25a83295e52874b157772daa9fde520e`
  - `/podium/fw-38.9.0.5` `6ee732abbed5767a22b7911a1def4ed4`
  The view's writable map points at `/dev/mmcblk1p2` sector 32768; the runtime
  updates the mmcblk name if the SD card numbering swaps.
- Classic guests: RepriseOS 0.5.5 body `b090a433...`, retail OS 2.0.5 body
  `9e550058...`, 10-word patch `e993b927...`, 43 extensions including
  `game-installer.rvx` `b8fd0d75...` and rebuilt `youtube-music.rvx`
  `f6a6bcd2...`, `REPRISE-VERSION` `711e32a0...`, Rockbox 6G.
- Radio firmware (9 files), `yt-dlp`, SSH on with owner key and
  `wifi_ssh_guest`, no `ssh_no`.

## Checks run

- `shasum -a 256 -c SHA256SUMS`: 28 files OK, exit 0.
- `e2fsck -fn` on `Y2ROOT.img` and `Y2DATA.img`: both exit 0.
- `unzip -tq` on the archive: no errors.
- `make-flash-package.py` completed with `BUILD_EXIT=0`; `boot_image_check`
  verified `BOOTIMG` and `RECOVERY`; radio `SHA256SUMS` verified.
- Scatter profiles select only `BOOTIMG`, `RECOVERY`, `ANDROID`, `USRDATA`
  (primary) and `BOOTIMG`, `ANDROID` (preserve-data).
- Manifest image hashes match the actual `BOOTIMG`, `RECOVERY`, `Y2ROOT`,
  `Y2DATA` hashes.
- Extracted binaries match the HEAD build outputs; the runner and emulator
  contain no `guest-hold` string (the dirty change is absent).
- The rootfs has the video helper's runtime libraries (`libavformat.so.63`,
  `libavcodec.so.63`, `libswscale.so.10`, `libavutil.so.61`).
- Seed carries `ssh_on`, `owner_key.pub` matching `~/.ssh/y2_ed25519.pub`,
  `wifi_ssh_guest`, no `ssh_no`, and the expected `experience` contract.
- `Y2DATA.img` has 43 `.rvx` files (no `battery-percentage.rvx`, no
  `voice-memos.rvx`), `REPRISE-VERSION` tag `v0.5.5` with 43 hashes, 9 radio
  files, Rockbox 6G, the four view files, and `fw-38.9.0.5`.
- `install.md` and `VPOD-FLASH.md` are identical and describe the actual
  package, including the Classic library view and video helper.
- `build.log` is the r6 build output; `build-r5.log` preserves the r5 final
  build output for comparison.
- `python3 -m py_compile firmware/make-flash-package.py firmware/install-vpod.py`,
  `tools/classic-inputs` (21 files), and
  `firmware/poc/tests/test-wifi-guest-flag.py` (4 cases) passed.

## Reproduce

From `vpod-linux/`, with the extension seed built from the inputs listed above.

### Build the known-good HEAD binaries

The dirty runtime sources are backed up and stashed only for the build, then
restored:

```sh
git diff -- firmware/poc/iridium-pointer.c firmware/poc/podium-emulator.c \
  firmware/runner/hle.c firmware/runner/machine.c firmware/runner/main.c \
  firmware/runner/s5l8702.c firmware/runner/s5l8702.h firmware/runner/video.c \
  firmware/runner/video.h > firmware/.cache/dirty-runtime-20261218.patch
git stash push -m "dirty runtime for HEAD build" -- \
  firmware/poc/iridium-pointer.c firmware/poc/podium-emulator.c \
  firmware/runner/hle.c firmware/runner/machine.c firmware/runner/main.c \
  firmware/runner/s5l8702.c firmware/runner/s5l8702.h firmware/runner/video.c \
  firmware/runner/video.h
tools/build-poc.sh
git stash pop
```

### Stage the known-good video helper

```sh
cp firmware/.cache/video/podium-video firmware/.cache/video/podium-video.dec7
cp firmware/.cache/video/podium-video.new firmware/.cache/video/podium-video
```

### Extract the owner's Classic view from the Dec 17 readback

```sh
export PATH="/opt/homebrew/opt/e2fsprogs/sbin:/opt/homebrew/sbin:/opt/homebrew/bin:$PATH"
mkdir -p firmware/.cache/classic-view-20261217
for f in classic-view.img classic-view.size classic.extents classic.extents.w; do
  debugfs -R "cat /podium/classic-view/real/$f" \
    firmware/out/Y2Linux-1.0.0-beta.9.3.53-current-state-20261217/Y2DATA.img \
    > "firmware/.cache/classic-view-20261217/$f"
done
```

### Build the r6 package

```sh
export PATH="/opt/homebrew/opt/e2fsprogs/sbin:/opt/homebrew/sbin:/opt/homebrew/bin:$PATH"
TMPDIR="$PWD/firmware/.tmp" python3 firmware/make-flash-package.py \
  --release firmware/.cache/rel/Y2Linux-1.0.0-beta.9.3.53-first-install \
  --ipsw firmware/.cache/ipod/iPod_25.1.3.ipsw \
  --rockbox firmware/.cache/rockbox/rockbox-ipodvideo-4.0.zip \
  --classic-rockbox firmware/.cache/rockbox/ipod6g/rockbox-ipod6g-4.0.zip \
  --classic-reprise firmware/.cache/reprise-0.5.5.bin \
  --classic-osos firmware/guest/classic-2.0.5/osos.bin \
  --classic-rvx firmware/.cache/rvx-seed-20261218 \
  --classic-version firmware/.cache/reprise-0.5.5-version.json \
  --classic-view firmware/.cache/classic-view-20261217 \
  --classic-fw firmware/.cache/classic/qemu/Firmware-38.9.0.5 \
  --radio-firmware firmware/.cache/radiofw \
  --ssh-on --key ~/.ssh/y2_ed25519 --iridium-revision 6 \
  --systems reprise,rockbox --no-desktop --no-reborn --no-packages --no-youtube \
  --out firmware/out
```

## Flashing

1. Verify `SHA256SUMS` in the package folder before flashing.
2. Use SP Flash Tool **Download Only**, or Innioasis Updater CE with the zip.
3. For recovery from the non-booting state, load the full
   `MT6582_Android_scatter.txt`: it writes the four permitted partitions and a
   fresh `USRDATA`. Do not select PRELOADER, UBOOT/LK, NVRAM, PROTECT_*,
   SECCFG or any other row. Never use *Format All + Download* or *Firmware
   Upgrade*.
4. `MT6582_preserve_data_scatter.txt` writes only `BOOTIMG` and `ANDROID`; use
   it only for a later update on a known-good player, not for this recovery
   unless the owner accepts that the old `/data` seed may be kept.

## Not verified

- The r6 image was not flashed or booted on the unit. The unit did not answer
  ping/SSH on `192.168.1.248` and did not appear on USB, so the language-screen
  fix, wheel input, video playback, Get Games handoff, and iTunes sync were not
  observed on hardware.
- The Classic view is the owner's view from the 2026-12-17 12:53Z readback
  (SD card partition size 103,673,028,608 bytes). If the microSD layout or
  partition size changed, rebuild it with `tools/classic-real-view` and pass
  the new directory to `--classic-view`.
- The dirty runtime changes remain in the worktree and are not in r6; the
  build artifacts in `firmware/poc` and `firmware/.cache/poc` are now HEAD
  builds. Rebuild them if you want to test the dirty changes.
