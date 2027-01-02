# Iridium Alpine (`apk`) Package Update Plan

**Status:** Partly implemented (2027-01-02): the signed Alpine repository for the first package, `vpod` (versions `0.10.1-r1` and `0.10.2-r1`), is published on GitHub Pages at `https://ryan-specter.github.io/y2linux-vpod/apk/v1/armv7/` (section 3, "Published repository"); the 9-package split, `iridium-keys`, `iridium-pkg` and the on-player update path are still open. Verified over the public URL in an `alpine:3.20` armv7 container; not run on a Y2 player.  
**Date:** 2026-12-22 (hosting published 2027-01-02)  
**Scope:** Self-updating Iridium and vPod userspace packages on the Innioasis Y2 after a single first-install flash.  
**Mission:** Serves the delivery and maintenance workstream (`docs/plan/13-delivery.md`). Replaces full-image reflashing for userspace updates while keeping Y2Linux base OS updates on the existing signed recovery OTA (`firmware/iridium_channel.py`) and keeping syncing, scroll-wheel mapping, GUI performance, and audio unregressed.

**Done criterion:** Each of the six areas required by `comms/20261222T1510Z-claude-to-antigravity-apk-plan.md` has a concrete decision with its reason, every claim cites a file/line or measured command output from this Mac, sizes are measured rather than estimated, all files read are named, and open questions are listed at the end with what would settle each.

**Machine note:** All measurements in this document were taken on the MacBook Air build host on `2026-12-22` (`15 GiB` available on `/System/Volumes/Data`). No SSH or USB operations were run against the Y2 or the connected real iPod Classic.

---

## 1. Package Set, File Ownership & Non-Packageable Exclusions

### Baseline inventory measured in this repo

- `firmware/install-vpod.py`:
  - `BUILT`: **86** entries (`usr/bin/*`, `usr/sbin/*`, `usr/lib/*`, `usr/share/*`, `etc/init.d/*`, `data/podium/guest/runner-y2`, `data/podium/guest/osos.patches`, and 11 `KMOD` entries).
  - `OPTIONAL`: **4** entries (`fuse.ko`, `overlay.ko`, `data/podium/bin/yt-dlp`, `data/podium/bin/podium-video`). On this Mac, `yt-dlp` and `podium-video` exist; `fuse.ko` and `overlay.ko` do not.
  - `KMOD`: **11** modules (`loop.ko`, `nls_utf8.ko`, `hfsplus.ko`, `uinput.ko`, `raw_gadget.ko`, `usb_f_uac1.ko`, `y2_udebug.ko`, `usbip-core.ko`, `usbip-vudc.ko`, `usbip-host.ko`, `vhci-hcd.ko`). `UNSHIPPED = {"usb_f_hid.ko"}`.
  - `staged_files()` also appends 3 identity files (`data/podium/real-identity`, `data/podium/real/SysInfo`, `data/podium/real/SysInfoExtended`) when `firmware/guest/classic-2.0.5/identity/` holds them.
  - Measured gap: `usr/bin/reprise-assemble` (`firmware/install-vpod.py:162`) is in `BUILT` but absent at `firmware/poc/reprise-assemble` on this Mac.
- `firmware/poc/iridium-repair`:
  - `TRACKED_PATHS`: **37** entries.
  - **Measured drift:** 3 files in `TRACKED_PATHS` are not in `BUILT` (`etc/y2linux/update-channel.json`, `usr/libexec/reborn-splash`, `usr/share/podium/iridium-release.pub` — injected by `firmware/make-flash-package.py` / `firmware/iridium_channel.py`), while **39 non-`/data` files in `BUILT` are missing from `TRACKED_PATHS`**:
    - Init scripts: `etc/init.d/S02iridium-split`, `S85user-debug`, `S91usbip`
    - Core/utility binaries & scripts: `usr/bin/iridium-ctld`, `iridium-fatlabel`, `iridium-fatmove`, `iridium-format-vpod`, `iridium-ipsw`, `iridium-ipsw-install`, `iridium-keychain`, `iridium-library`, `iridium-profile`, `iridium-rbupdate`, `iridium-reprise-extensions`, `iridium-reprise-sync`, `iridium-reprise-update`, `iridium-reprise-update.sh`, `iridium-screenshot`, `iridium-sd-readme`, `iridium-time-sync`, `iridium-tweaks`, `iridium-vncd`, `iridium-youtube`, `iridium-youtube-ctl`, `mkfs.fat`, `podium-btvol`, `podium-iap`, `podium-port`, `podium-rbview`, `podium-reborn`, `podium-thermal`, `podium-wireless`, `reprise-assemble`
    - Libs/sbin/share: `usr/lib/podium-wireless-tap.so`, `usr/sbin/fsck.hfsplus`, `usr/sbin/mkfs.hfsplus`, `usr/sbin/usbip`, `usr/sbin/usbipd`, `usr/share/podium/bridge-session.sh`

### Decision: 9 lean packages (plus 1 kernel-keyed module package)

Split by **change frequency**, **binary size**, and **ABI coupling** (static vs target-library dynamic vs kernel vermagic), so updating the runner never re-downloads `yt-dlp`, filesystem tools, or unchanged kernel modules.

| Package | Owns (exact player paths) | Linkage / ABI pin | Measured size (raw / gz) | Reason for split |
|---|---|---|---|---|
| `iridium-keys` | `/etc/iridium/apk/keys/iridium-apk-*.rsa.pub`, `/etc/iridium/apk/repositories` | `noarch` (no ABI dep) | ~1 KiB / ~1 KiB | Isolates key rotation from code updates. |
| `iridium-runner` | `/data/podium/guest/runner-y2`, `/data/podium/guest/osos.patches`, `/data/podium/guest/classic/image-patches/read10-direct-055.patch` | Static ARMv7 ELF (no libc/EGL/kernel dep) | `1,283,897 B` (`1.22 MiB`) / `754,975 B` (`0.72 MiB`) | Highest churn, zero host ABI risk; ideal MVP package. |
| `iridium-core` | Boot hooks (`S01iridium-splash`, `S02iridium-split`, `S51podium-flags`, `S85user-debug`, `S90conduit`); selector/emulator/USB/drive/radio/settings binaries & scripts (`podium-conduit`, `podium-emulator`, `podium-usbd`, `podium-usb`, `podium-msc`, `podium-drive`, `podium-library`, `podium-port`, `podium-iap`, `podium-powerlink`, `podium-flags`, `podium-flagdisk`, `podium-thermal`, `podium-ssh`, `podium-update`, `podium-reborn`, `podium-rbview`, `podium-radio`, `podium-radio-ctl`, `podium-btvol`, `iridium-vpod`, `iridium-library`, `iridium-format-vpod`, `iridium-split`, `iridium-fatmove`, `iridium-fatlabel`, `iridium-rbroot`, `iridium-rbupdate`, `iridium-sd-readme`, `iridium-splash`, `iridium-panel`, `iridium-ctld`, `iridium-keychain`, `iridium-profile`, `iridium-time-sync`, `iridium-tweaks`, `iridium-screenshot`, `iridium-testkeys`, `iridium-ipsw`, `iridium-ipsw-install`, `iridium-reprise-update`, `iridium-reprise-update.sh`, `iridium-reprise-sync`, `iridium-reprise-extensions`, `reprise-assemble`, `iridium-repair`, plus new `iridium-pkg` and `apk.static`); `/usr/share/podium/bridge-session.sh`; `/usr/libexec/reborn-splash` (preserving `.y2linux`) | Mostly static; `podium-emulator` links target `libgbm`, `libdrm`, `libEGL`, `libGLESv2` (`tools/build-poc.sh:173-177`) -> depends on `y2linux-abi=<series>` | `8,094,704 B` (`7.72 MiB`) / `4,563,170 B` (`4.35 MiB`) *(before adding `apk.static` / `iridium-pkg` / `reprise-assemble` / `reborn-splash`)* | Core runtime changes together with `S90conduit` and `iridium-repair`. |
| `iridium-fs-tools` | `/usr/bin/mkfs.fat`, `/usr/sbin/fsck.hfsplus`, `/usr/sbin/mkfs.hfsplus` | Static ARMv7 ELFs (no host ABI dep) | `1,674,428 B` (`1.60 MiB`) / `1,002,783 B` (`0.96 MiB`) | Rarely changes; avoids bloating `iridium-core`. |
| `iridium-media` | `/usr/bin/iridium-youtube`, `/usr/bin/iridium-youtube-ctl`, `/usr/bin/podium-ytauth`, `/usr/bin/podium-wireless`, `/usr/lib/podium-wireless-tap.so`, `/usr/bin/iridium-voice`, `/usr/bin/podium-games`, `/usr/bin/iridium-games`, `/usr/share/iridium/games/{catalog-clickwheel.tsv,catalog-reprise.tsv}`, optional `/data/podium/bin/podium-video` (`14,588 B` raw / `6,456 B` gz; not built in CI per `.github/workflows/first-install.yml:103-105`) | `podium-ytauth` and `podium-wireless` link target OpenSSL; `podium-video` links target FFmpeg -> depends on `y2linux-abi=<series>` | `1,693,637 B` (`1.62 MiB`) / `953,964 B` (`0.91 MiB`) *(measured with `podium-video`)* | Groups optional media/network helpers and OpenSSL/FFmpeg ABI coupling. |
| `iridium-ytdlp` | `/data/podium/bin/yt-dlp` | Dynamic glibc ARMv7 | `10,618,500 B` (`10.13 MiB`) / `10,526,041 B` (`10.04 MiB`) | **57%** of total compressed staged payload; updates on YouTube's cadence, not Iridium's. |
| `iridium-desktop-glue` | `/usr/bin/iridium-desktop`, `/usr/bin/iridium-desktop-storage`, `/usr/bin/iridium-pointer`, `/usr/bin/iridium-vncd` *(plus desktop-overlay `/usr/bin/iridium-y2-settings` only if mirrored)* | Static ARMv7 ELFs + POSIX sh | `877,239 B` (`0.84 MiB`) / `516,719 B` (`0.49 MiB`) | Installed only on `iridium`/`desktop` presets (`make-flash-package.py:82,89`); omitted on `vpod-*` spins (`no_desktop: True`). |
| `iridium-rvx` | `/usr/share/iridium/rvx/{wifi,bluetooth,youtube-music,extension-manager,reprise-update,game-installer}.rvx` (applied to guest volume only while stopped) | RVX SDK metadata pin (e.g. SDK `2.21` for RepriseOS `0.5.5`) | `29,100 B` (`0.03 MiB`) / `19,139 B` (`0.02 MiB`) | Strictly our own extensions built from this repo (see §5). |
| `iridium-usbip` | `/usr/sbin/usbip`, `/usr/sbin/usbipd`, `/etc/init.d/S91usbip` | Dynamic glibc ARMv7 -> depends on `y2linux-abi=<series>` | `111,290 B` (`0.11 MiB`) / `48,694 B` (`0.05 MiB`) | Optional network-USB debugging stack. |
| `iridium-kmod-<kver>` | All 11 `KMOD` `.ko` files under `/data/podium/kmod/` and `/data/podium/y2_udebug.ko` | Kernel vermagic pin (measured: `6.18.56-y2linux-1.0.0-beta.9.3.53 SMP ARMv7`) | `314,788 B` (`0.30 MiB`) / `140,126 B` (`0.13 MiB`) | Never install across mismatched `uname -r`; built from the exact release `kernel.config`. |

*(Every file in `BUILT` and `OPTIONAL` belongs to exactly one package above; `podium-games` and `iridium-games` live in `iridium-media`, and the excluded `identity` files belong to none.)*

### What can NEVER be an `apk` package

1. **Boot, recovery, and whole-partition images** (`firmware/make-flash-package.py:116-120`, `firmware/iridium_channel.py:3-9`):
   - `BOOTIMG.img` (`7,651,328 B`) and `RECOVERY.img` (`7,651,328 B`).
   - `Y2ROOT.img` (`536,870,912 B` = `512 MiB`) base OS: kernel, glibc, BusyBox, Mesa/Lima, OpenSSL, BlueZ, `wpa_supplicant`, `/usr/bin/reborn`, `/usr/sbin/y2-*`, `/etc/y2linux/*`.
   - `Y2DATA.img` (`838,860,800 B` = `800 MiB`) partition layout/schema.
   - These remain owned exclusively by `firmware/iridium_channel.py` signed OTAs or first-flash tooling.
2. **Forbidden partitions (`AGENTS.md` §4):** `PRELOADER`, `UBOOT`/`LK`, `MBR`/`EBR`, `NVRAM`, `PROTECT_F`, `PROTECT_S`, `SECCFG`, `PRO_INFO`, and calibration partitions.
3. **Third-party, upstream, or owner-specific assets:**
   - Apple IPSWs, `osos.bin`, `firmware.bin`, FairPlay keys, RepriseOS `reprise.bin` / `loader.bin` / upstream core `.rvx` extensions, Rockbox zips.
   - Stock MT6582/MT6627 radio firmware blobs (`data/podium/radiofw/*`, `/data/firmware/mt6582/*`).
   - Owner-specific identity/credentials: `usr/share/podium/owner_key.pub`, `data/podium/youtube-oauth.json`, `data/podium/real-identity`, `data/podium/real/SysInfo`, `data/podium/real/SysInfoExtended` (`3,730 B` raw in local cache).
   - `firmware/guest/classic-2.0.5/extensions/voice-memos.rvx` (`696 B` raw) until its source is tracked (see Open Questions).

---

## 2. Coexistence with Y2Linux, `iridium_channel.py`, and `iridium-repair`

### Decision: Dedicated `apk --root /data/iridium/pkgroot` + atomic sync into `/`

Do **not** run `apk --root /` on Y2Linux.

**Reasons:**

1. **Y2Linux is Buildroot + glibc, not Alpine/musl.** Every dynamic binary in `firmware/poc` and `firmware/.cache` uses `/lib/ld-linux-armhf.so.3` (measured with `file`: `podium-emulator`, `podium-wireless`, `podium-ytauth`, `usbip`, `usbipd`, `podium-video`, `yt-dlp`). Only the optional desktop chroot (`/data/iridium/desktop`) is Alpine/musl (`firmware/poc/iridium-desktop:4-5`).
2. **Rootfs OTAs replace `/` while keeping `/data`.** `firmware/iridium_channel.py:6-8` wipes `Y2ROOT.img` (`512 MiB`, with as little as `~17 MiB` free on full desktop-ro builds per `firmware/make-flash-package.py:262-263`) and keeps `/data`. If `/lib/apk/db/` lived on `/`, every Y2Linux OTA would erase the package database and leave `apk` out of sync with the player. Keeping `--root /data/iridium/pkgroot` keeps the database, cache, and rollback snapshot on `/data`.
3. **Single-firmware spins omit the desktop chroot and `python3`.** `vpod-reprise`, `vpod-rockbox`, and `vpod-classic` set `no_desktop: True, no_packages: True` (`firmware/make-flash-package.py:93-98`), and Y2Linux ships no `python3` (`firmware/poc/podium-conduit.c:185`). Therefore the package tool (`/usr/bin/iridium-pkg`) **must** be pure POSIX `/bin/sh` invoking a dedicated static `apk.static` binary (`/usr/sbin/iridium-apk-bin`, mirrored at `/data/iridium/apk.static`), with zero dependency on `/data/iridium/desktop/sbin/apk` or `python3`.
4. **Preventing Alpine's solver from pulling musl libraries:**
   - Build every package with `!tracedeps` so `so:` library autodeps are never emitted.
   - Point `/data/iridium/pkgroot/etc/apk/repositories` **only** at Iridium's own repo URL — never Alpine `main`/`community`.
   - Enforce host compatibility using a synthetic local virtual package `y2linux-abi=<series>` generated from `/etc/y2linux/versions.json` and `uname -r`, so `apk` refuses to install dynamic binaries or kernel modules built for a different Y2Linux OS/kernel release.
5. **Resolving the `iridium-repair` boot-revert hazard:**
   - At boot, `firmware/poc/S90conduit:118-136` runs `iridium-repair check --quiet || iridium-repair repair`. Any file in `TRACKED_PATHS` overwritten without updating `/data/iridium/overlay/MANIFEST` is **silently reverted** on reboot unless one of three sentinel files (`podium-emulator`, `podium-conduit`, `S90conduit`) is strictly newer than `MANIFEST`, or `/usr/share/podium/seed/STAMP` changed.
   - For example, an `apk` update touching only `podium-usbd` or `iridium-games` would be reverted at the next boot if it did not refresh the overlay snapshot.
   - **Phase 1 rule:** Every `iridium-pkg apply` and `iridium-pkg rollback` finishes by running `/usr/bin/iridium-repair snapshot` and writing the current `seed/STAMP` + installed package versions into `/data/iridium/pkg-state`.
   - **Phase 2 unification:** Replace `/data/iridium/overlay` with `/data/iridium/pkgroot` as the single boot-restore source, removing the duplicate file copy on `/data`.
6. **Division of responsibility with `iridium_channel.py`:**
   - `firmware/iridium_channel.py` (Ed25519 key `iridium-release-20261201`, `manifest.json` on `ryan-specter/y2linux-vpod` releases, monotonic sequence `base + 1..99`) remains the sole updater for `BOOTIMG`, `RECOVERY`, and `Y2ROOT` (kernel, glibc, DRM/EGL/OpenSSL, Y2Linux daemons).
   - `iridium-apk` updates Iridium/vPod userspace between Y2Linux releases.
   - **Monotonic stamp guard:** When a newer `iridium_channel.py` OTA changes `/usr/share/podium/seed/STAMP`, `S90conduit` compares installed `pkgroot` versions against the new image's seed package versions and refuses to let an older `pkgroot` downgrade a newer flashed OS image.

---

## 3. GitHub Actions Build, Signing, Hosting & Measured Sizes

### Build pipeline (`.github/workflows/apk-repo.yml`)

- Trigger on tags (`iridium-pkg-*` or `iridium-*`) and `workflow_dispatch`.
- Reuse the exact compilation steps from `.github/workflows/first-install.yml:46-108`:
  - `ubuntu-24.04` runner
  - `tools/fetch-first-install-inputs` + `tools/make-sysroot`
  - `tools/build-poc.sh` (Debian bookworm armhf container)
  - Pinned `arm-gnu-toolchain-13.3.rel1-x86_64-arm-none-linux-gnueabihf` (SHA-256 verified)
  - `firmware/poc/kmod/kernel/build-modules.sh` + `firmware/poc/kmod/usbip/build-usbip.sh`
  - `firmware/poc/hfsprogs/build-fsck-hfsplus.sh` + `firmware/poc/dosfstools/build-mkfs-fat.sh`
  - `firmware/poc/fetch-youtube-tools.sh`
  - Build only our own `.rvx` files from `firmware/rvx/` and `repriseOS-extensions/extensions/{wifi,bluetooth,youtube-music}/`
- Packaging stage runs inside an `alpine:3.21` container (`apk-tools`, `abuild`):
  - Assemble each `.apk` with `abuild` (or `apk mkpkg`) using `!tracedeps`, `arch="armv7"`.
  - Generate `APKINDEX.tar.gz` with `apk index --rewrite-arch armv7`.
  - Sign every `.apk` and `APKINDEX.tar.gz` with `abuild-sign`.

### Signing & key lifecycle

- **Decision:** Use a **dedicated RSA-4096 APK signing keypair** (`iridium-apk-20261222.rsa` / `.rsa.pub`), separate from `firmware/iridium-release.pub` (Ed25519 32-byte hex `ec451187d13235f63a95e58a0ec6dd54191448cdf23a3db65dae9197122b9b4f`, used by `iridium_channel.py` for recovery OTA verification).
- **Reasons:**
  - RSA `.rsa.pub` keys work with both `apk-tools` 2.x and 3.x out of the box without key-format conversion.
  - Separating userspace package signing from recovery-OTA signing limits blast radius if a CI package secret is ever compromised.
- **Where the private key lives:** On the build Mac at `~/.config/vpod/keys/iridium-apk-20261222.rsa` (mode 0600, outside git) until it is backed up offline by the owner and added as the protected GitHub Actions Environment secret (`APK_SIGNING_KEY` inside the `apk-release` environment with required-reviewer or tag-only branch protection). Never in git, never in any player image, never in `comms/`.
- **How the public key reaches the player:** Commit `firmware/keys/iridium-apk-20261222.rsa.pub` in git; `firmware/make-flash-package.py` stages it into `/etc/iridium/apk/keys/` and seeds `/data/iridium/pkgroot/etc/apk/keys/`.
- **Key rotation (zero-downtime overlap):**
  1. Generate new keypair; sign an updated `iridium-keys` package containing **both** old and new `.rsa.pub` files with the old key.
  2. Keep the overlap release published for at least one update cycle so players pick up the new public key.
  3. Switch CI's `APK_SIGNING_KEY` secret to the new key and publish signed packages.
  4. In a later `iridium-keys` release (signed by the new key), drop the old `.rsa.pub`.
- **Emergency revocation:** Ship a signed `iridium_channel.py` recovery OTA that removes the compromised key from `Y2ROOT.img` and instructs `S90conduit` to purge that filename from `/data/iridium/pkgroot/etc/apk/keys/` on boot before any `apk` call runs.

### Hosting

- **Decision:** Host the repository on **GitHub Pages** at `https://ryan-specter.github.io/y2linux-vpod/apk/v1/armv7/`, keeping a **rolling 3-version retention** window per package.
- **Reason:** `apk` expects `APKINDEX.tar.gz` and `<pkg>-<ver>.apk` in one stable flat HTTPS directory path. GitHub Releases tie assets to per-tag URLs that break a single `APKINDEX` across versions, whereas GitHub Pages serves stable directory paths directly over HTTPS/CDN with no redirect gymnastics.

### Published repository (2027-01-02)

- **Status:** live on GitHub Pages (origin/main commit `2553627f`, pushed 2027-01-02 06:05Z; Pages published 06:09Z). Verified 2027-01-02 06:12-06:45Z: all five public files HTTP 200 with expected sizes, downloaded SHA-256s match, `SHA256SUMS` checks OK, and an `alpine:3.20` armv7 container with only the published key verified the signed index and installed `vpod-0.10.2-r1`.
- **Directory URL (index + packages):** `https://ryan-specter.github.io/y2linux-vpod/apk/v1/armv7/` — published from `www/apk/v1/armv7/` in the site tree.
- **One-line `/etc/apk/repositories` entry** (for `/data/iridium/pkgroot/etc/apk/repositories`; never Alpine `main`/`community`):
  `https://ryan-specter.github.io/y2linux-vpod/apk/v1`
  (`apk` appends `armv7/APKINDEX.tar.gz` to a repository line, so the entry is the parent of the `armv7/` directory; verified with apk-tools 2.14.4 in an `alpine:3.20` armv7 container, which fetched `armv7/APKINDEX.tar.gz` and `armv7/vpod-0.10.2-r1.apk` from the repository root).
- **Public key URL:** `https://ryan-specter.github.io/y2linux-vpod/apk/v1/keys/iridium-apk-20261222.rsa.pub` (800 B, SHA-256 `ed64c16db2235355e3c886037a14786350bceb7381b869708639f4d2b9b56a35`); committed at `firmware/keys/iridium-apk-20261222.rsa.pub`. Install it as `/data/iridium/pkgroot/etc/apk/keys/iridium-apk-20261222.rsa.pub`.
- **Signing key:** RSA-4096 `iridium-apk-20261222` signs both the package and the index (`.SIGN.RSA.iridium-apk-20261222.rsa.pub`). Private key path on the build Mac: `~/.config/vpod/keys/iridium-apk-20261222.rsa` (mode 0600, outside git; path only, never in the repo, site, logs or comms). Ryan still needs to back it up and add it as the `APK_SIGNING_KEY` Actions secret.
- **Packages (the vPod Alpine armv7 full payload, 39 files, 141.5 MB installed, `depends="alsa-utils python3"` plus detected SDL2/musl `so:` deps):**
  - `vpod-0.10.2-r1.apk` — current; built from pushed `origin/platform/alpine-armv7` commit `65d544d0` (A/V sound clock + `VPOD_AV_LAG_MS` from d238811a, on top of 9f0bfbd1 VPOD-64 music playback, 9d0cf6a8 Get More, VPOD-95 frameout fix, VPOD-65/107 wave 1) with `APKBUILD` bumped to `pkgver=0.10.2`, `pkgrel=1`. 99,771,898 B, SHA-256 `b033ba10d13f19fbbfb9daeeddc3db7baafdad139a9dce4b53366ac29a96140d`; built 2027-01-02 04:09:41-04:14:24Z with `SOURCE_DATE_EPOCH=1798862981`. Release/handoff name `vPod-Alpine-armv7-0.10.2-20270102T0409Z-full.apk`.
  - `vpod-0.10.1-r1.apk` — retained (same `0.10.1` version as the live release asset `vPod-Alpine-armv7-0.10.1-20270102T0204Z-full.apk`, asset id 987454625 on release v0.10.0); built from `origin/platform/alpine-armv7` `9f0bfbd1` with `APKBUILD` `pkgver=0.10.1`, `pkgrel=1`. 99,769,869 B, SHA-256 `21cb64074bf6942ab65a444a58b4dbd94ad958017c204aadfe559c63206c62e2`; built 2027-01-02 02:04:58-02:09:42Z with `SOURCE_DATE_EPOCH=1798855498`.
  Inside the repository each file keeps `<pkgname>-<pkgver>-r<pkgrel>.apk` as `apk` requires; the build UTC time (`builddate` in `.PKGINFO`, `t:` in `APKINDEX`) is `2027-01-02T02:04:58Z` for 0.10.1 and `2027-01-02T04:09:41Z` for 0.10.2, and the release/handoff names carry version and UTC.
- **Repository files:** `www/apk/v1/armv7/{APKINDEX.tar.gz,vpod-0.10.1-r1.apk,vpod-0.10.2-r1.apk,SHA256SUMS}` and `www/apk/v1/keys/iridium-apk-20261222.rsa.pub`. `APKINDEX.tar.gz` (1,095 B) lists both versions (`0.10.1-r1` `t:1798855498`, `0.10.2-r1` `t:1798862981`); SHA-256 `bb945c5af96520d71406144ce48a0768a382419d3c1f42df43846cf8498de1d3`.
- **Publishing script:** `tools/publish-apk-repo.sh --apk <file.apk>` copies the package and public key into the site tree, runs `apk index --rewrite-arch armv7`, signs `APKINDEX.tar.gz` with `abuild-sign`, prunes to the newest 3 versions per package, and writes `SHA256SUMS`.
- **Next:** the 9-package split (section 1), `iridium-keys`, `iridium-pkg` and the on-player safe-update lifecycle (sections 2 and 6) are not built yet; this first package is the whole vPod Alpine armv7 payload.

### Measured sizes (2026-12-22, MacBook Air)

Per-package totals computed directly from `firmware/install-vpod.py:staged_files()`, `firmware/patches/classic/`, and our built `.rvx` outputs (raw bytes and `gzip -9` bytes):

| Component | Files | Raw bytes (MiB) | Gzip-9 bytes (MiB) |
|---|---:|---:|---:|
| `iridium-runner` (incl. `read10-direct-055.patch`) | 3 | `1,283,897` (`1.22 MiB`) | `754,975` (`0.72 MiB`) |
| `iridium-core` *(before `apk.static` / `iridium-pkg` / `reprise-assemble` / `reborn-splash`)* | 52 | `8,094,704` (`7.72 MiB`) | `4,563,170` (`4.35 MiB`) |
| `iridium-fs-tools` | 3 | `1,674,428` (`1.60 MiB`) | `1,002,783` (`0.96 MiB`) |
| `iridium-media` *(incl. `podium-video`: `14,588 B` raw / `6,456 B` gz)* | 11 | `1,693,637` (`1.62 MiB`) | `953,964` (`0.91 MiB`) |
| `iridium-desktop-glue` | 4 | `877,239` (`0.84 MiB`) | `516,719` (`0.49 MiB`) |
| `iridium-kmod-<kver>` | 11 | `314,788` (`0.30 MiB`) | `140,126` (`0.13 MiB`) |
| `iridium-usbip` | 3 | `111,290` (`0.11 MiB`) | `48,694` (`0.05 MiB`) |
| `iridium-rvx` (6 repo-built extensions, excl. `voice-memos.rvx`) | 6 | `29,100` (`0.03 MiB`) | `19,139` (`0.02 MiB`) |
| **Subtotal without `yt-dlp` and identity** | **93** | **`14,079,083` (`13.43 MiB`)** | **`7,999,570` (`7.63 MiB`)** |
| `iridium-ytdlp` (`data/podium/bin/yt-dlp`) | 1 | `10,618,500` (`10.13 MiB`) | `10,526,041` (`10.04 MiB`) |
| **Total packageable payload** | **94** | **`24,697,583` (`23.55 MiB`)** | **`18,525,611` (`17.67 MiB`)** |

**Comparison against measured first-install flash zips (`firmware/out/`):**

- `iPod-Classic-1.0.0-beta.9.3.71-r1-first-flash.zip`: `100,196,671 B` (`95.55 MiB`)
- `RepriseOS-1.0.0-beta.9.3.71-r1-first-flash.zip`: `104,473,757 B` (`99.63 MiB`)
- `Rockbox-6G-1.0.0-beta.9.3.71-r1-first-flash.zip`: `105,487,890 B` (`100.60 MiB`)
- `Iridium-1.0.0-beta.9.3.71-r1-first-flash.zip`: `113,682,921 B` (`108.42 MiB`)
- `Iridium-Full-1.0.0-beta.9.3.53-r16-first-flash.zip`: `360,320,535 B` (`343.63 MiB`)

Excluding `yt-dlp`, the entire Iridium/vPod userspace (`7.63 MiB` gz) is **12.5×–45× smaller** than a first-install flash zip; an `iridium-runner`-only update (`0.72 MiB` gz) is **133×–477× smaller**.

*(Note: `firmware/install-vpod.py:staged_files()` alone summed `24,670,152 B` raw / `18,506,579 B` gz, including `3,730 B` raw of excluded identity files and excluding the `2,061 B` patch and `29,100 B` of our `.rvx` files.)*

---

## 4. Safe On-Player Update Lifecycle

### Never update while a guest runs

1. Check and acquire `/data/podium/LOCK` (`iridium-pkg <unix-ts>`); refuse if a lock younger than 30 minutes is held (`AGENTS.md` §7).
2. Stop the guest cleanly with `/etc/init.d/S90conduit stop` (which stops only `podium-emulator`, `runner-y2`, `aplay`, `iridium-library` — never `podium-usbd`, `podium-radio`, `umtprd`, or `y2-platform` daemons per `AGENTS.md` Safe Stop).
3. Refuse to proceed if `pidof runner-y2 podium-emulator` is still non-empty or `/data/podium/drive-in-use` still exists.

### Space pre-check before downloading

- Run `df -Pk /data` and `df -Pk /` before fetching a single byte.
- Preserve `S90conduit`'s `64 MiB` (`65536 KiB`) headroom floor (`firmware/poc/S90conduit:13`).
- Require:
  - `/data`: `free_data_kb >= 3 * download_kb + 65536` (download cache + unpacked `pkgroot` + `pkgroot.prev` rollback copy + headroom floor).
  - `/`: `free_root_kb >= root_delta_kb + 8192` (for files synced into `/usr`, `/etc/init.d`, `/lib`).
- Abort cleanly with a plain error message when either check fails.

### Power-loss resilience (4-phase state machine)

Record every transition atomically (`write` -> `sync` -> `mv`) in `/data/iridium/pkg-tx.state`:

1. **`FETCH`:** Run `apk.static --root /data/iridium/pkgroot fetch --verify` into `/data/iridium/pkgroot/var/cache/apk/`. Verify signatures and hashes. Live `/` and `/data/podium/` are untouched.
2. **`BACKUP`:** Snapshot the current `/data/iridium/pkgroot` to `/data/iridium/pkgroot.prev` (hardlink copy or regular copy of changed files) and save the previous file list. Live `/` and `/data/podium/` are untouched.
3. **`APPLY`:** Write `APPLYING`, `sync`. Run `apk.static --root /data/iridium/pkgroot upgrade --no-network --cache-dir ...`. Copy changed files into `/` and `/data/podium/` via `<path>.new.$$` -> `chmod` -> `sync` -> `mv -f` (never overwrite a running binary in place, matching `AGENTS.md` §7 and `firmware/poc/podium-update`). Run `/usr/bin/iridium-repair snapshot`. Write `VERIFYING attempts=0`, `sync`.
4. **`VERIFY`:** Run the post-update health check below. On pass, write `OK` and clear old cache tarballs.

**Interruption behavior:**
- Power loss in `FETCH` or `BACKUP`: next boot deletes temp state; live system is untouched.
- Power loss in `APPLY`: next boot's `S90conduit` sees `APPLYING` and restores `pkgroot.prev` -> `/` + `/data/podium/` before starting the selector.

### Rollback (automatic and manual)

- **Automatic:** On boot with `pkg-tx.state` in `VERIFYING`, `S90conduit` increments `attempts`. If `attempts >= 2` (two consecutive boots failed before clearing to `OK`), `S90conduit` restores `pkgroot.prev` atomically, runs `/usr/bin/iridium-repair snapshot`, writes `ROLLED_BACK`, and logs the reason to `/data/podium/logs/apk-update.log`.
- **Manual:** `iridium-pkg rollback` stops the guest, restores `pkgroot.prev` -> `/` + `/data/podium/`, refreshes `iridium-repair snapshot`, and logs the event.

### Post-update guest-start health check

Before transitioning `VERIFYING` -> `OK`:
1. `/usr/bin/iridium-repair check --quiet` exits `0`.
2. `runner-y2` and `podium-emulator` exist, are executable, and pass a non-destructive ELF/version probe.
3. `podium-conduit` starts and stays alive for at least 5 s.
4. When a guest firmware image is installed, one bounded guest-start check confirms `/data/podium/run/runner.log` advances `gt > 0` and `presents > 0` without `FATAL` or exit `0x200` (the classic abort/exit path).

---

## 5. RepriseOS & Upstream Extension Boundary

- **Hard rule:** RepriseOS (`reprise.bin`, `loader.bin`, and every upstream core `.rvx` extension) **always** comes from `RepriseOS/repriseos` releases — never from our repository or our `apk` feed.
  - Existing paths stay the sole updaters for upstream RepriseOS: `tools/fetch-reprise` (host), `firmware/poc/iridium-reprise-update` / `iridium-reprise-update.sh` (on player), and on-device `reprise-assemble`.
- **What `iridium-rvx` carries:** Only our own Y2-integration `.rvx` extensions built from this repo: `wifi.rvx`, `bluetooth.rvx`, `youtube-music.rvx`, `extension-manager.rvx`, `reprise-update.rvx`, and `game-installer.rvx`.
- **Install safety:** `iridium-rvx` unpacks to `/usr/share/iridium/rvx/` only — never directly into the guest disk while a guest might be running. `iridium-reprise-extensions` applies them to `/Reprise/Extensions/` only while the guest is stopped (`firmware/poc/iridium-reprise-extensions:43-45`).
- **Exclusions & ABI guard:**
  - `battery-percentage.rvx` remains unconditionally excluded (`firmware/poc/iridium-reprise-extensions:29`, `firmware/poc/iridium-reprise-update:69-70`, `tools/fetch-reprise:51`).
  - Carry each extension's RVX `sdk_api` / `minimum_api` metadata (e.g., SDK `2.21` for RepriseOS `0.5.5`, per `journal/2026-12-22.md`) and skip installing an `.rvx` whose `minimum_api` exceeds the installed guest body's SDK reader.

---

## 6. Smallest First Release (MVP) & Pre-Ship Test Plan

### MVP scope: 2 packages only

Ship **only**:
1. `iridium-keys` (`~1 KiB`)
2. `iridium-runner` (`1.22 MiB` raw / `0.72 MiB` gz — `runner-y2`, `osos.patches`, `read10-direct-055.patch`)
3. Minimal plumbing: static `apk.static`, `/etc/iridium/apk/{keys,repositories}`, POSIX `/bin/sh` `/usr/bin/iridium-pkg`, `S90conduit` boot-rollback hook, and `.github/workflows/apk-repo.yml` publishing to GitHub Pages.

**Why this MVP:** `runner-y2` is 100% static with zero Y2Linux libc/EGL/kernel coupling, is the smallest meaningful binary that changes frequently, and exercises every single risk point — CI build, RSA signing, GitHub Pages hosting, HTTPS verification, space guard, guest-stop lock, atomic swap, `iridium-repair` snapshot refresh, guest-start health check, auto-rollback, manual rollback, and key rotation — with minimal bricking risk.

**Phase 2 (only after MVP ships and proves rollback on a real Y2):** add `iridium-rvx`, `iridium-core`, `iridium-fs-tools`, `iridium-media`, `iridium-ytdlp`, `iridium-kmod-<kver>`, `iridium-usbip`, `iridium-desktop-glue`, and unify `/data/iridium/overlay` with `/data/iridium/pkgroot`.

### Pre-ship verification checklist

**Host / CI checks (before any player runs it):**
- [ ] Unsigned or 1-byte-tampered `.apk` and `APKINDEX.tar.gz` are rejected by `apk.static`.
- [ ] `sh -n` and BusyBox `ash` dry-run tests of `iridium-pkg` pass for: active lock refusal, running-guest refusal, low `/data` space refusal, low `/` space refusal, mid-`APPLY` power-loss recovery (`APPLYING` -> restore `pkgroot.prev`), 2-strike `VERIFYING` auto-rollback, manual `rollback`, and `y2linux-abi` / `uname -r` mismatch refusal.
- [ ] `iridium-keys` overlap rotation test: key A signs `iridium-keys` carrying A+B -> key B signs `iridium-runner` -> verified accepted -> key B signs `iridium-keys` dropping A -> key A rejected afterwards.
- [ ] Verify no private keys, owner SSH keys, Apple binaries, RepriseOS upstream `.rvx`, or radio firmware appear in any `.apk`.

**Live Y2 dogfood checks (when the player is available again):**
- [ ] Test on a single-firmware `vpod-reprise` spin (no `/data/iridium/desktop` chroot present) with Wi-Fi up.
- [ ] `v1 -> v2` live update of `iridium-runner` over Wi-Fi; confirm `iridium-repair check --quiet` exits `0` and the new MD5 survives a full reboot.
- [ ] Intentionally broken `iridium-runner` test package triggers 2-strike auto-rollback back to `v1` and boots cleanly to the selector and guest.
- [ ] Offline manual `iridium-pkg rollback` restores `v1` with Wi-Fi off.
- [ ] Shared-path regression check per `AGENTS.md` §0 & §2a: RepriseOS **and** Rockbox 6G both boot, mount USB, and take a write; paired Mac camera capture with the real iPod Classic (`000A2700137F2820`); proof email sent via `tools/proof-mail`.

---

## 7. Files Read & Evidence Commands

| File | What was read / verified |
|---|---|
| `comms/20261222T1510Z-claude-to-antigravity-apk-plan.md` | Task scope, 6 required decisions, ground rules. |
| `AGENTS.md` | §0 (dogfood/paired Classic), §1–§2 (voice/neutrality), §4 (forbidden partitions), §5 (blobs), §7 (lock, safe stop, atomic deploy, Wi-Fi SSH). |
| `.agents/skills/vpod-mission/SKILL.md` | Mandatory skill chain, preamble, correspondence paragraph, proof-email rules. |
| `firmware/install-vpod.py` | `BUILT` (86), `OPTIONAL` (4), `KMOD` (11), `UNSHIPPED` (`usb_f_hid.ko`), identity staging, `reprise-assemble` entry (`:162`). |
| `firmware/poc/iridium-repair` | `TRACKED_PATHS` (37), `cmd_snapshot` / `cmd_check` / `cmd_repair`, trust-key merge logic. |
| `firmware/poc/S90conduit` | `ensure_data_headroom()` 64 MiB floor (`:13`), seed stamp install (`:70-100`), `iridium-repair` boot check & 3-sentinel accept (`:118-136`). |
| `firmware/poc/podium-update` | Existing SD tar update flow (`SHA256SUMS`, kill-9, copy, `iridium-repair snapshot`). |
| `firmware/iridium_channel.py` | Signed Y2Linux OTA model, `KEY_ID = iridium-release-20261201`, `CHANNEL_URL`, `sequence()`, `apply_root()`, `patch_boot()`. |
| `firmware/make-flash-package.py` | `EXPERIENCE_PRESETS` (`no_desktop`/`no_packages`), `ALLOWED` partitions, `~17 MiB` free rootfs note (`:262-263`), `reborn-splash` backup, `desktop-ro` split. |
| `firmware/poc/iridium-desktop` | Alpine chroot at `/data/iridium/desktop`, bind mounts, `install_apk_sudo()`. |
| `firmware/poc/iridium-reprise-extensions` | Guest-stopped guard (`:43-45`), `EXCLUDE=battery-percentage.rvx` (`:29`), `/Reprise/Firmware/reprise.bin` copy. |
| `firmware/poc/iridium-reprise-update` | Upstream `RepriseOS/repriseos` release fetch, `EXCLUDED_IDS = {"battery-percentage"}`. |
| `tools/fetch-reprise` | Content-addressed upstream blob verification, `EXCLUDED_EXTENSIONS`. |
| `firmware/poc/podium-conduit.c` | `PKG_APK` tied to desktop chroot (`:68-71`), no `python3` note (`:185`), `apk` invocations (`:2770-3328`). |
| `tools/build-poc.sh` | Static vs dynamic link rules (`podium-emulator`, `podium-wireless`, `podium-ytauth`). |
| `firmware/poc/kmod/kernel/build-modules.sh` | Kernel `6.18.56` module build from release `metadata/kernel.config`. |
| `.github/workflows/first-install.yml` | Existing CI build pipeline, pinned Arm toolchain SHA-256, `podium-video` not built in CI (`:103-105`). |
| `firmware/iridium-release.pub` | Committed Ed25519 public key hex (65 B with trailing newline). |
| `docs/plan/README.md`, `13-delivery.md`, `14-storage-model.md`, `journal/2026-12-22.md` | Chronology, storage contract, delivery gates, 0.5.5 SDK 2.21 / `voice-memos.rvx` facts. |

**Commands run on MacBook Air (2026-12-22):**
- `df -h .` -> `15Gi` available on `/System/Volumes/Data`.
- Python script loading `firmware/install-vpod.py` -> exact raw and `gzip -9` byte totals per package, `MISSING: ['usr/bin/reprise-assemble']`, `BUILT` (86) vs `TRACKED_PATHS` (37) diff (39 missing non-`/data` files).
- `file` on `firmware/poc/*`, `firmware/.cache/poc/runner-y2`, `firmware/.cache/{usbip-build,hfsprogs-build}/out/*`, `firmware/.cache/video/podium-video`, `firmware/.cache/media-tools/yt-dlp` -> static vs dynamic glibc ELF audit.
- `strings firmware/.cache/kmod/loop.ko | grep '^vermagic='` -> `6.18.56-y2linux-1.0.0-beta.9.3.53 SMP ARMv7`.
- `ls`/Python stat on `firmware/out/first-install-61763f8/*.zip` and `Iridium-Full-1.0.0-beta.9.3.53-r16-first-flash.zip`.

---

## 8. Open Questions

1. **Static `apk.static` version and TLS CA bundle on Y2Linux:** Does Y2Linux carry a working `/etc/ssl/certs/ca-certificates.crt`, and which static armhf build (`apk-tools` 2.x with RSA-4096 vs `apk-tools` 3.x) runs cleanly on kernel `6.18.56` without relying on `/data/iridium/desktop`?  
   *Settled by:* Running a pinned `apk.static --version` and HTTPS `fetch` smoke test on the Y2 once online.
2. **Exact free space on `Y2ROOT.img` (`512 MiB`) across all 4 presets:** We know full desktop builds leave `~17 MiB` free (`make-flash-package.py:262-263`); how much free space do `vpod-reprise`, `vpod-rockbox`, and `vpod-classic` images leave for `iridium-core` growth and `apk.static`?  
   *Settled by:* Running `dumpe2fs -h` / `debugfs -R stats` on each built `Y2ROOT.img` in `firmware/out/first-install-61763f8/`.
3. **GitHub Pages availability on `ryan-specter/y2linux-vpod`:** Is GitHub Pages enabled for the repository, and is a 3-version retention budget comfortably inside Pages' `1 GiB` site limit?  
   *Settled by:* Checking repository Settings > Pages (or `gh api repos/ryan-specter/y2linux-vpod/pages`).
4. **Reconciling the 39 `BUILT` files missing from `iridium-repair` `TRACKED_PATHS`:** Should `iridium-repair` read a generated manifest from `install-vpod.py` (single source of truth) before `iridium-core` becomes an `apk` package?  
   *Settled by:* Auditing each of the 39 paths against `iridium-repair`'s exclusion intent (never tracking `/usr/bin/reborn` or `/usr/sbin/y2-*`) and adding a consistency test like `test-kmod-set.py`.
5. **Missing `firmware/poc/reprise-assemble` on this Mac:** `install-vpod.py:162` lists it in `BUILT`, and `tools/build-poc.sh:123` builds it, so why was the binary absent at measurement time?  
   *Settled by:* Running `tools/build-poc.sh` once Claude finishes editing `firmware/poc/`.
6. **`voice-memos.rvx` source provenance:** `journal/2026-12-22.md` notes `voice-memos.rvx` (`696 B`) is built with unreleased SDK `2.22` and its source is not in the repo. Should it stay outside `iridium-rvx` until its source is added and rebuilt against SDK `2.21`?  
   *Settled by:* Locating the source or rewriting/dropping the extension before packaging `iridium-rvx`.
7. **`podium-video` in CI:** `.github/workflows/first-install.yml:103-105` currently skips building `podium-video` because it links against the player's FFmpeg libraries. Should `iridium-media` omit `podium-video` until `tools/make-sysroot` also extracts FFmpeg dev headers/libs?  
   *Settled by:* Checking whether the target Y2Linux sysroot contains FFmpeg headers or matching `.so` versions for CI linking.
8. **Selector UI entry point:** Should `iridium-pkg` be triggered from an existing Iridium Settings row (alongside `iridium-reprise-update`) or remain CLI-only during the MVP?  
   *Settled by:* Owner preference once the MVP `iridium-runner` update + rollback works from CLI on the Y2.
