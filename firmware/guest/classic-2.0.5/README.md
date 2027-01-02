# The Classic 2.0.5 guest set

Everything a build needs to run the iPod Classic software in the vPod, tracked
here so that a fresh clone produces a working Classic guest without an IPSW,
an installer or a separate download.

| File | What it is | Bytes | SHA-256 |
| --- | --- | --- | --- |
| `osos.bin` | Apple's 2.0.5 OS image, decrypted | 10,634,496 | `660eb6ff…` |
| `reprise.bin` | RepriseOS 0.5.5, the release file (2048-byte header, then the body) | 10,733,560 | `1a172158…` |
| `release/` | the signed 0.5.5 release manifest, its OS recipe and data blob, and the release key | see `MANIFEST.sha256` | |
| `extensions/*.rvx` | the extension set the image seeds | see `MANIFEST.sha256` | |
| `REPRISE-VERSION` | tag, version, body and extension digests of that set | | |
| `MANIFEST.sha256` | every file above with its digest | | |

`tools/classic-inputs` checks the whole list and fails a build whose guest file
no longer matches.

## RepriseOS is built from Apple's 2.0.5 OS, on the player too

A RepriseOS release does not ship the OS body. It ships a signed manifest, a
recipe and a data blob: the recipe pins Apple's decrypted 2.0.5 OS image by
size and SHA-256, checks 115 runs of its bytes, and lists the release file as
runs copied from that image, from the data blob, or zero-filled.
`reprise-assemble` (`firmware/poc/reprise-assemble.c`) applies it, and
`firmware/poc/tests/test-reprise-assemble.sh` proves that `osos.bin` plus
`release/` gives exactly `reprise.bin` (and that the manifest signature
verifies against `release/release-key.pem`).

The 2.0.5 image never changes, so every image that carries it also carries
`release/` and the key (`/data/podium/guest/classic/release/` and
`repriseos-release.pem`). On the player, `iridium-reprise-update.sh --update`
downloads the latest release, checks its signature and digests, builds the
body there and installs it; `--assemble` rebuilds the body from the kept
release with no network.

## Which image runs

The runtime starts `reprise.bin` when it is present and falls back to
`osos.bin`, so two experiences come from the same set:

- **RepriseOS** — the CFW body: Apple's interface with the extensions loaded.
- **retail OS 2.0.5** — the plain OS image, for comparing behaviour against
  the unmodified firmware.

Both are the same machine and the same disk. `reprise.bin` is Apple's image
with the CFW tail appended and its calls redirected into it, which is why the
OS-side addresses in `docs/CLASSIC-HOOK-MAP.md` hold for both.

## Extensions

From 0.5.5 a release ships no extensions; they are published one by one in
the RepriseOS extension catalog (revision 17 here), at
`https://raw.githubusercontent.com/RepriseOS/extensions/catalog/catalog-v2.json`.
That is the same file the RepriseOS Installer desktop app reads. Homebrew apps
and games use `https://raw.githubusercontent.com/RepriseOS/homebrew/catalog/catalog-v1.json`,
also the same file the desktop app reads. The 0.5.5 core loads a
package built with SDK 2.12 or later for firmware `0x660eb6ff`, so the older
SDK 2.6 set no longer loads. `extensions/` holds:

- the **release defaults** from the release's extension policy
  (album-artists, appearance, clicker-modes, equalizer, eu-volume-limit,
  file-info, homebrew, iap-auth-bypass), plus `dsp` (equalizer needs it),
  `playback-queue` and `usb-debug`, each the catalog's stable package (digests
  and tags in `REPRISE-VERSION`). `folder-sync` and `lock-screen` are not in
  the set: YouTube Music does not need Folder Sync, the iPod's own Extras >
  Screen Lock does that job, and an owner who wants either extension installs
  it from Get More...;
- **our own** `better-keyboard`, `wifi`, `bluetooth`, `voice-memos`,
  `youtube-music`, `credits-help` (Settings → Help / Credits, directly below
  CFW Info, with CFW Info's icon and pane; the page holds short help lines and
  the credits), `reprise-update` (Settings → Update RepriseOS, which asks
  the Iridium menu to fetch a newer release; see `docs/CLASSIC-REPRISE.md`),
  `power-off` (Settings → Power Off: the guest shows Powering Off, then the
  host stops the iPod, unmounts, and turns the Y2 off) and `extension-manager`
  (Get More 0.6.0, with the Apps and Games Get More rows), built from this
  project's sources (`firmware/rvx/` and `repriseOS-extensions/extensions/`)
  against the release's RVX SDK. Our own packages are published in our merged
  catalog under `repriseOS-extensions/packages/`; Better Keyboard is also
  submitted to the RepriseOS extension catalog (PR #204).

On the player, `iridium-install` and `iridium-extension-catalog` read the same
RepriseOS catalog URLs as the desktop app. Click-wheel game zips come from
`games/clickwheel-games` in `ryan-specter/y2linux-vpod`, with
`y1-community/y2linux-vpod` as the fallback. Our own packages are in
`repriseOS-extensions/packages/` in the same repositories and are merged over
the official catalog; every first-install image also embeds them at
`/data/podium/own-extensions/`. Those packages can carry a Linux payload (a
tar.gz of rootfs files, for example YouTube Music's helpers) and our Rockbox
add-ons for every `.rockbox*` fork. **Get More > Update Extensions** updates
all installed extensions and Rockbox add-ons. See `docs/EXTENSIONS.md`.

The other catalog extensions are not seeded: they have not been run on the
vPod, and on 2026-12-14 an older `surround` crashed the guest at start.

A build writes both into `/Reprise/Extensions/` of the guest disk, and the
flash package also seeds them under `/data/podium/guest/classic/extensions/`
so the player can install them itself after an update.

## What is not tracked, and why

- The **firmware partition image** (`Firmware-38.9.0.5`, 95.7 MB) that carries
  the OS's fonts and resources. It is extracted from a preserved
  `iPod_38.2.0.5.ipsw`; a blob that size does not belong in git history.
  `tools/fetch-classic-firmware` gets it from Apple and checks it, and
  `make-flash-package.py` puts it in every package that starts RepriseOS or
  the iPod Classic (it refuses to build one without it).
- The **loader and firmware modules** a RepriseOS installer also writes to a
  real iPod's NOR. The vPod boots the OS body directly, and the OS recipe
  needs only `osos.bin`.
