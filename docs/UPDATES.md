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

## Userspace packages (`apk`)

Iridium and vPod userspace packages update from a signed Alpine (`apk`)
repository on the project's GitHub Pages site, without flashing (live since
2027-01-02, origin/main commit `2553627f`):

- **Directory URL (index + packages):** `https://ryan-specter.github.io/y2linux-vpod/apk/v1/armv7/`
- **Public key:** `https://ryan-specter.github.io/y2linux-vpod/apk/v1/keys/iridium-apk-20261222.rsa.pub` (RSA-4096, key id `iridium-apk-20261222`; the same key signs the package and the index)
- **Packages:** `vpod-0.10.2-r1.apk` (current; the vPod Alpine armv7 payload, built from `platform/alpine-armv7` `65d544d0`; 99,771,898 B, SHA-256 `b033ba10d13f19fbbfb9daeeddc3db7baafdad139a9dce4b53366ac29a96140d`, build UTC `2027-01-02T04:09:41Z`) and the retained `vpod-0.10.1-r1.apk` (built from `9f0bfbd1`; 99,769,869 B, SHA-256 `21cb64074bf6942ab65a444a58b4dbd94ad958017c204aadfe559c63206c62e2`, build UTC `2027-01-02T02:04:58Z`, the same version as the live release asset `vPod-Alpine-armv7-0.10.1-20270102T0204Z-full.apk`)

Per `docs/plan/20-iridium-apk-packages.md` §2, `apk` never runs against `/`
on Y2Linux. It uses a dedicated root on `/data`, so a Y2Linux OTA (which
replaces `/`) leaves the package database intact:

- `/data/iridium/pkgroot/etc/apk/repositories` holds only this one line (never
  Alpine `main`/`community`):
  `https://ryan-specter.github.io/y2linux-vpod/apk/v1`
  (`apk` appends `armv7/APKINDEX.tar.gz` to a repository line.)
- The public key is installed as
  `/data/iridium/pkgroot/etc/apk/keys/iridium-apk-20261222.rsa.pub` (staged at
  flash time, or carried by an `iridium-keys` update).

On the player, the wrapper is `/usr/bin/iridium-pkg` around `apk.static
--root /data/iridium/pkgroot` (plan 20 §4 safe-update lifecycle: stop the
guest, fetch and verify, back up, apply, health-check, roll back on failure).
`apk` updates userspace only: `BOOTIMG`, `RECOVERY` and `Y2ROOT` stay on the
signed recovery OTA (`firmware/iridium_channel.py`) and Reborn's **Check for
Updates**.

Publishing is `tools/publish-apk-repo.sh --apk <file.apk>`: it copies the
package and public key into the site tree, indexes the packages with `apk
index`, signs `APKINDEX.tar.gz` with the persistent RSA-4096 key
`iridium-apk-20261222` (private key kept off git at
`~/.config/vpod/keys/iridium-apk-20261222.rsa`, mode 0600), keeps the newest
3 versions of each package, and writes `SHA256SUMS`.

Checked over the public URL in an `alpine:3.20` armv7 container (`apk-tools
2.14.4`): with only the published public key, `apk --repository
https://ryan-specter.github.io/y2linux-vpod/apk/v1 update` verifies the
signed index and `apk --repository ... add vpod` installs `vpod-0.10.2-r1`
with its dependencies; both versions are listed in the index; `vpod-host
--self-test` and `vpod-classic --self-test` pass. Not yet checked on a Y2
player: the on-device `iridium-pkg` update and rollback path is not built yet.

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
