# Iridium updates

Iridium is a Y2Linux system, and it updates the way Y2Linux does: Reborn's
**Settings → About & Updates → Check for Updates**, then **Update Now**.
The player downloads a signed package, checks it, writes the package's
recovery image, restarts into it, and the recovery replaces the system and
boot images. `/data` is never written by an update, so music, settings, the
desktop, the iPod software and the vPod drive stay as they are.

## Why Iridium has its own channel

A stock Y2Linux package carries a stock system image. Installed on an
Iridium player, it would replace Iridium with plain Y2Linux. So an Iridium
image:

- **points its channel at Iridium's releases**:
  `/etc/y2linux/update-channel.json` names
  `https://github.com/ryan-specter/y2linux-vpod/releases/latest/download/manifest.json`.
  Every Y2Linux release is published there again, rebuilt with Iridium in it,
  so Reborn's updates still arrive, with Iridium kept;
- **trusts Iridium's release key** (`firmware/iridium-release.pub`, key id
  `iridium-release-20261201`) in addition to the Y2Linux keys, in
  `/etc/y2linux/update-trust.json` of the system image and of the initramfs
  in BOOTIMG and RECOVERY. The recovery that installs a package is the one
  inside that package, so it knows the key. A stock Y2Linux system refuses an
  Iridium package ("unknown/revoked signing key"); an Iridium system can still
  install a Y2Linux package if its channel is pointed back at Y2Linux;
- **numbers its releases** as the Y2Linux sequence plus Iridium's revision
  (1-99): for example, Iridium r1 on Y2Linux `1.0.0-beta.9.3.53` (sequence `21000`)
  is sequence `21001` (`1.0.0-beta.9.3.53-iridium.1`). Every Iridium build is
  newer than the Y2Linux release it is made from and older than the next one,
  so the updater's replay and downgrade checks keep working.

## Radio firmware bundling

Iridium flash packages bundle verified Wi-Fi, Bluetooth, and FM firmware blobs
inside `/usr/share/podium/seed/podium/radiofw/` (installed to `/data/podium/radiofw`
and verified file by file against `SHA256SUMS`) so first-time flashes bring up
wireless hardware without needing a separate `system.img` transfer.
`firmware/make-flash-package.py` refuses to build without a verified radio
firmware set unless `--no-radio-firmware` is explicitly passed.

An owner may point a player elsewhere with `/data/updates/channel.json`
(`{"schema":1,"name":"…","manifest_url":"…"}`); redirects are still limited
to GitHub's hosts, and authenticity comes from the signature, not the URL.

## The first start after an update

The updater keeps the new system only when Reborn draws and reports itself
healthy on its first start; otherwise it restores the previous system. While
the update journal (`/data/updates/state.json`) says `PendingHealth`, the
Iridium menu therefore starts Reborn instead of showing itself. Leaving
Reborn (Menu held) shows the menu as usual.

## Iridium's own files on /data

The system image carries a seed of `/data/podium` (guest images, Rockbox
builds, defaults), installed once per image by `S90conduit`. Its `SUMS` list
gives each file's SHA-256; the list of the image before (`.seed-sums`) shows
what the owner changed. A default the owner left alone is replaced by the
new one; a file they changed (an iPod software they installed) or removed
(`flags/manual/ssh_no`, removed to keep SSH on) stays as it is. Flags are
first-boot defaults only.

## Publishing a release

```sh
python3 firmware/make-flash-package.py --release <Y2Linux first-install folder> \
    --ipsw <iPod 5.5G IPSW> --rockbox <rockbox zip> --rockbox-build … \
    --radio-firmware system.img --desktop-root firmware/.cache/iridium/desktop-root.tar \
    --no-owner-key --iridium-revision N \
    --update-key ~/.local/share/iridium/signing/iridium-release.key --out firmware/out/release
```

This writes the first-flash folder and zip (SP Flash Tool and mtkclient)
and, beside them, `…-rN-update/` with `manifest.json`, `manifest.sig`,
`rootfs.ext4.gz`, `bootimg.img.gz` and `recovery.img.gz`: the same three
images, signed with Y2Linux's own packager. Upload those five files and the
zip to one GitHub release; "latest" is what players check. Raise
`--iridium-revision` for every build on the same Y2Linux release; rebasing
onto a new Y2Linux release starts again at 1.

The private key is made once with Y2Linux's `tools/update/package.py keygen`
and stays in `~/.local/share/iridium/signing/` (mode 0600). It is never
committed, copied into an image, or uploaded. Losing it means a new key,
which only a new flash (or an update signed with the old key that adds the
new one) can bring to players.

## Boot Splash Credits and Modular Self-Repair (`iridium-repair`)

Iridium replaces the stock boot splash in `BOOTIMG`, `RECOVERY` (`sbin/reborn-splash`), and rootfs (`/usr/libexec/reborn-splash`, keeping `.y2linux` alongside it) with the static DRM KMS `iridium-splash` showing the Iridium wordmark (or the Apple logo on a single-firmware package) with an animated loading throbber. Startup captions are kept for errors; credits appear in **Settings > About this player**.

To keep Iridium cleanly modular over upstream Y2Linux/Reborn changes without overwriting Reborn's core tools (`/usr/bin/reborn`, `/usr/sbin/y2-*`):

- `iridium-repair snapshot` mirrors Iridium's userspace binaries, `S90conduit`, splash binary, update channel, and trust key entry into `/data/iridium/overlay/` (plus a self-contained copy at `/data/iridium/repair.sh` on `/data`, which OTA updates preserve).
- On boot (`S90conduit`), `/data/iridium/repair.sh check --quiet` verifies SHA-256 sums, confirms `S90reborn` remains `reborn.disabled`, and confirms `iridium-release-20261201` stays in `/etc/y2linux/update-trust.json`.
- If an upstream update overwrote rootfs files while leaving `/data` intact, `iridium-repair repair` restores Iridium's overlay atomically, backs up any updated upstream `/usr/libexec/reborn-splash` to `.y2linux`, and appends `iridium-release-20261201` back into `update-trust.json` **without removing newly added upstream Y2Linux keys**. You can also run **Tools > System self-repair** from the player's menu.

## Checked

The packages were checked with Y2Linux's own update core, built in its test
mode against the images' trust files: the Iridium system and the recovery
accept the package (every payload verified); a stock system refuses it. The
boot images are rebuilt with Y2Linux's own image writer only after it
reproduces the shipped images byte for byte. Not yet done on a player: a
complete over-the-air install.
