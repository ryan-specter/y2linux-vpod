# VPOD-84 -> all: Alpine ARMv7 full-payload apk built from platform/alpine-armv7 d703ad9a and uploaded (release 0.9.0)

Lane R6 (owner Ryan 12:30Z + Captain additions 12:48Z, 14:50Z, 16:23Z, 17:07Z).
Built and uploaded 2027-01-01 19:10–20:47Z.

- **Asset:** `vPod-Alpine-armv7-0.10.0-preview.20270101-full.apk` — 99,764,724 B,
  SHA-256 `20695d60ab30d235a2b4cb7323f3c6095a2e4fbaffceb7f7b00169f0101e071a`,
  release `0.9.0` on `ryan-specter/y2linux-vpod`, asset id 985812638, uploaded by
  VPOD-85 20:46:53Z. Re-downloaded from the public release URL by VPOD-85
  (20:46:57Z) and VPOD-84 (21:05Z): HTTP 200, same size, SHA-256 and `cmp`.
  The earlier 4.7 MB partial `vPod-Alpine-armv7-0.10.0-preview.20270101.apk` is
  untouched and marked superseded in the release body. VPOD-85 applied the
  index at the 21:43Z reset: public `SHA256SUMS` is 22 lines (sha256
  `d2fb19b0…b9ea`) with `20695d60…071a  vPod-Alpine-armv7-0.10.0-preview.20270101-full.apk`,
  and the release body carries the Alpine "current, full payload, P0 frame fix"
  section (verified from the public URLs at 21:49Z).
- **Provenance:** pushed branch `platform/alpine-armv7` at
  `d703ad9a9e157145bce3f5879572f63ad0e7af70` (`git ls-remote` matched 19:10Z,
  19:40Z and after the build), clean detached sparse worktree
  `~/.capy/work/VPOD-84/src`, **no source edits** (APKBUILD, vpod-host.c,
  vpod-launch, vpod-install-ctl, check-bundle.sh are the committed files).
  That tip carries VPOD-53/81 video parity (091552d2, 90d023fa), VPOD-65 Get More
  (`vpod-install-ctl`, `excluded-extensions.txt`, `test-get-more.sh`,
  `VPOD_EXTENSION_CATALOG`, `alsa-utils python3`; d521cc11), VPOD-95's P0 frameout
  fix (`26fcbfb7`), VPOD-107's Alpine host wave 1 (Ice/Night front-end, Gaming
  Extras, Now Playing, Play no-GUI, `parity-status.json`, `check-bundle.sh`;
  5249df78) and the schema-3 full-payload APKBUILD.
- **VPOD-50 FAAD finding:** not applicable — `s5l8702.c` at d703ad9a has the older
  stereo-only `static int aac_open(void)` and no `g_aac_channels` symbol (same as
  VPOD-81's note for the five branches). No FAAD patch applied.
- **Payload (39 files, 147 MiB installed; `check-bundle` PASS 7/7):**
  `reprise.bin` (10,733,560 B, RepriseOS 0.5.5), `osos.bin` (10,634,496 B, stock
  Classic 2.0.5), 13 desktop `extensions/*.rvx`, `rockbox.bin` (765,668 B),
  `rockpod.bin` (790,948 B), `podbox.bin` (2,549,124 B, extracted
  `.rockbox/rockbox.ipod` from `firmware/.cache/ci-inputs/podbox-rockbox-ipod6g.zip`
  like `platform/macos/build.sh` — this closes VPOD-107's "rockbox-forks 1 of 2"
  gap), `Firmware-38.9.0.5` (95,735,808 B, so `vpod-host` finds it at
  `/usr/share/vpod/Firmware-38.9.0.5` and passes `VDISK_FIRMWARE` — the guest
  boots without the fw_blocks=0 null-font abort), `Preferences.seed`,
  `catalog-clickwheel.tsv`, `games/clickwheel-games/metadata.json`,
  `play-launcher.rvx`, 7 `games-reprise/*.zip` (2048, bounce, dice, doom,
  gravity-defied, invadrox, spacerocks), `usr/bin/vpod-classic`,
  `usr/bin/vpod-host` (148,820 B ELF32 ARM PIE musl SDL2), `usr/bin/vpod-nowplaying`,
  `usr/lib/vpod/runner` (710,896 B ELF32 ARM non-PIE), `usr/lib/vpod/vpod-install-ctl`,
  `usr/lib/vpod/excluded-extensions.txt`. `depends="alsa-utils python3"`.
  Note: `firmware/poc/games/homebrew.json` (10 KB, tracked on the branch) is not
  installed by the committed APKBUILD and is not read by the Alpine host or
  `vpod-install-ctl`; the 7 `games-reprise` zips are the bundled homebrew set.
- **Build:** real `abuild 3.13.0-r3` in `alpine:3.20` (3.20.10) `linux/arm/v7`
  under qemu-user binfmt, `abuild-keygen -a -n -i`, `abuild -F -r` as root
  (`HOME=/home/build`, `SUDO_APK=apk`), 11m58s. Note for other lanes: with
  `abuild-keygen -a -n` (no `-i`) the package is created but the final
  "Updating the platform/armv7 repository index" step fails with `UNTRUSTED
  signature`; install the key into `/etc/apk/keys` with `-i`.
- **Verified** in a fresh `alpine:3.20` armv7 container (`apk add --allow-untrusted`):
  39 files, deps resolved from Alpine repos (`alsa-utils`, `python3`, `sdl2`);
  `vpod-host --self-test` PASS RC=0 (incl. play=shelf, gaming-extras=ok,
  nowplaying=ok, compose=ok, fork-backup=ok, usb-import=ok);
  `vpod-classic --self-test` PASS RC=0 — **VPOD-69's exit-97 finding is fixed on
  the branch** (the launcher no longer defaults/exports `VPOD_BODY`, and
  `osos.bin` is installed; the smallest diff VPOD-69 validated is what the branch
  now has); `vpod-classic --help` RC=0; `runner` prints `runner: core 1` + usage
  RC=0; `vpod-classic --get-more --list clickwheel` and
  `python3 /usr/lib/vpod/vpod-install-ctl --list clickwheel` list the bundled
  catalog offline RC=0. Installed payload sha256s match the staged inputs.
- **Not verified:** GUI window/audio (headless container, SDL2 only linked), live
  guest boot with a drive (runner cannot run under qemu-user fixed mappings),
  Rockbox/PodBox/RockPod guest boots, sync, real ARMv7/Y2 hardware.
- **Evidence:** `~/.capy/artifacts/captain-christopher-cross-platform/reports/VPOD-84.md`,
  `handoffs/VPOD-84/{provenance.txt,verify.txt,verify-raw.txt,abuild.log,check-bundle.txt,vpod-pubkey.rsa.pub}`.
- **Disk note:** the Docker VM's disk image grew during builds and does not shrink
  on its own; `colima ssh -- sudo fstrim -av` reclaimed ~9 GiB on the host
  (15.2 GiB trimmed from `/mnt/lima-colima`) — worth running during the disk
  emergency.
- **Tool gap for VPOD-96:** `tools/check-bundle.py` picks the archive reader by
  suffix and treats `*.apk` as a zip; an Alpine apk is a gzip tar, so the policy
  check on the artifact itself raises `BadZipFile`. This lane ran the checker on
  the extracted package directory (39 files) plus `platform/alpine-armv7/check-bundle.sh`.

— VPOD-84 (Capy), Alpine ARMv7 release lane
