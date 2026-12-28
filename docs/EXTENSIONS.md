# RepriseOS extensions, Linux components and Rockbox add-ons

This is the developer guide for the parts of Iridium and vPod that live beside the firmware: our own RepriseOS extensions, the Linux programs and scripts that travel inside those extensions, and the Rockbox add-ons that work with every Rockbox fork.

The short version: our packaged extension repository lives in `repriseOS-extensions/packages/` in `ryan-specter/y2linux-vpod`. Every first-install zip carries a copy at `/data/podium/own-extensions/`, and the device also fetches it from the repository. Official RepriseOS extensions, homebrew apps and games come from the same catalogs the RepriseOS Installer desktop application reads. **Get More > Update Extensions** refreshes all installed RepriseOS and Iridium/vPod extensions and all our Rockbox add-ons.

## What comes from where

| Kind | Source | Notes |
| --- | --- | --- |
| Official RepriseOS extensions | `https://raw.githubusercontent.com/RepriseOS/extensions/catalog/catalog-v2.json` | The catalog branch and file the RepriseOS Installer desktop app reads. Packages are downloaded by the relative URL in each release and checked by SHA-256. |
| Official homebrew games and apps | `https://raw.githubusercontent.com/RepriseOS/homebrew/catalog/catalog-v1.json` | The same catalog file the desktop installer reads. |
| Click-wheel games | `games/clickwheel-games/` in `ryan-specter/y2linux-vpod` | Downloaded from our repository. The tools also try its older address, `y1-community/y2linux-vpod`, which leads to the same repository: a second way in, not a second copy. The zip catalog is `firmware/poc/games/catalog-clickwheel.tsv`. |
| Our own extensions | `https://raw.githubusercontent.com/ryan-specter/y2linux-vpod/main/repriseOS-extensions/packages/catalog-v1.json` | Packaged in this repository under `repriseOS-extensions/packages/`. Our ids take precedence over the official catalog. |
| Our Linux payloads | Relative `linux.url` inside an own extension release | A tar.gz of rootfs files (`usr/bin/...`, etc.) that `iridium-install` installs beside the `.rvx`. |
| Our Rockbox add-ons | `repriseOS-extensions/packages/rockbox/catalog-v1.tsv` and `*.rock` | Installed into every `.rockbox` and `.rockbox-*` directory, so any Rockbox fork receives them. |
| The copy inside the image | `/data/podium/own-extensions/` | Packed into every first-install zip so a new card works without Wi-Fi. |

The last live own catalog is cached at `/data/iridium/own-catalog.json` and the Rockbox catalog at `/data/iridium/rockbox-catalog.tsv`. A cached catalog is refreshed after five minutes or when it is missing. If the network is down, the last cache is used, then the copy in the image.

## Our repository folder

`repriseOS-extensions/packages/` is the complete download root:

```
repriseOS-extensions/packages/
  catalog-v1.json                 own extensions, RepriseOS schema_version 2
  bluetooth.rvx
  credits.rvx
  ext-diag.rvx
  extension-manager.rvx           Get More... (0.5.0 adds Update Extensions)
  power-off.rvx
  report-bug.rvx
  reprise-update.rvx
  voice-memos.rvx
  wifi.rvx
  y2-radio.rvx
  youtube-music.rvx
  linux/youtube-music.tar.gz      rootfs payload for the youtube-music release
  rockbox/catalog-v1.tsv
  rockbox/better_keyboard.rock
  rockbox/bluetooth.rock
  rockbox/credits.rock
  rockbox/fm_radio.rock
  rockbox/power_off.rock
  rockbox/report_bug.rock
  rockbox/wi-fi.rock
  rockbox/youtube_music.rock
  README.md
```

The catalog has the same shape as the official RepriseOS extension catalog:

```json
{
  "schema_version": 2,
  "name": "vPod and Iridium RepriseOS extensions",
  "repository": "https://github.com/ryan-specter/y2linux-vpod",
  "extensions": [
    {
      "id": "youtube-music",
      "name": "YouTube Music",
      "description": "Search YouTube Music and download songs to this iPod.",
      "author": "vPod contributors",
      "repository": "https://github.com/ryan-specter/y2linux-vpod",
      "releases": [
        {
          "version": "0.3.0",
          "api": "2.12",
          "firmware_id": "660eb6ff",
          "requires": [],
          "prerelease": false,
          "changelog": "Current vPod and Iridium build.",
          "package": {
            "url": "youtube-music.rvx",
            "sha256": "<64 hex digits>",
            "size": 17656
          },
          "linux": {
            "url": "linux/youtube-music.tar.gz",
            "sha256": "<64 hex digits>",
            "size": 12345
          }
        }
      ]
    }
  ]
}
```

Rules enforced when the device reads the catalog:

- Only `firmware_id` `660eb6ff` (RepriseOS 2.0.5) is used.
- The newest stable release (`prerelease` false) is chosen.
- Package and Linux URLs are relative, use safe path characters, and may not contain `..`.
- Every package and Linux archive is verified against its SHA-256 and size as reported by the catalog; a damaged download is refused.
- `requires` is followed before the package that needs it (for example Equalizer needs `dsp`).
- An own id overrides the official entry with the same id, so shipping a fixed version here is enough to replace the official one on devices.

The folder is rebuilt deterministically by `tools/pack-own-extensions`. Do not edit the generated `.rvx`, `.rock` or `catalog-v1.json` files by hand.

## Linux components inside an extension

A RepriseOS extension is normally a screen and some logic in a `.rvx`. Some extensions also need a program, script or shared dependency in the Linux rootfs. The optional `linux` object in a release names a gzipped tar of root files:

- Paths are relative to `/` (`usr/bin/podium-youtube`, `usr/lib/...`, `etc/...`). Absolute paths, `..`, symlinks, devices and other special entries are refused before anything is written.
- On `--stage`, `iridium-install` downloads the `.rvx` and the Linux archive, checks both hashes, and keeps them in `/data/iridium/staged/extension/<id>.pkg` and `<id>.linux`.
- On `--apply`, with the guest stopped, the archive is unpacked into `/data/iridium/extensions/<id>/root/`. Each file is copied into the rootfs. The previous rootfs file is saved once in `/data/iridium/extensions/<id>/backup/`.
- The file list is stored in `/data/iridium/extensions/<id>/files.list` and the archive hash in `linux.sha`. A new `.rvx` with an unchanged package but a changed `linux.sha` is still treated as an update.
- Removing the extension restores the saved rootfs files and deletes the extension's working folder. Removing a file that the payload added and did not replace simply removes it.
- At boot, `S90conduit` calls `/usr/bin/iridium-install --restore-linux`. After a rootfs update has replaced binaries, this copies the payload files back from the stored root snapshot. The extension therefore self-stages and survives system updates.
- Extension payloads are ARMv7 hard-float programs or POSIX shell scripts. If they need a library or helper, include it in the tar or point at a helper already shipped by the image; there is no per-extension APK install yet. Distributing Iridium updates through Alpine Package Keeper is the long-term plan, not a current dependency of this mechanism.

The YouTube Music extension is the first real payload: `linux/youtube-music.tar.gz` carries `usr/bin/iridium-youtube-ctl`, `usr/bin/podium-youtube` and `usr/bin/podium-ytauth`. The extension calls them through the Linux bridge.

### Adding a Linux program or script

1. Build the ARM program with `tools/build-poc.sh` or put the shell script in the tree.
2. Add its files to `LINUX_PAYLOADS` in `tools/pack-own-extensions`:

```python
LINUX_PAYLOADS = {
    "youtube-music": [
        ("usr/bin/iridium-youtube-ctl", POC / "iridium-youtube-ctl"),
        ("usr/bin/podium-youtube", POC / "podium-youtube"),
        ("usr/bin/podium-ytauth", POC / "podium-ytauth"),
    ],
    "my-extension": [
        ("usr/bin/my-helper", POC / "my-helper"),
        ("usr/lib/my-helper/data.txt", POC / "my-helper-data.txt"),
    ],
}
```

3. Bump the extension version in its RVX manifest and add it to `OWN` if it is new.
4. Run `python3 tools/pack-own-extensions`. It creates the tar.gz, writes its SHA-256 and size into `catalog-v1.json`, and copies the `.rvx` packages next to it.
5. Publish the updated `repriseOS-extensions/packages/` folder to `ryan-specter/y2linux-vpod` (a pull request, like any other change). On a device, the next Get More refresh shows Update; **Update Extensions** stages the new package and Linux archive and the next apply or restart installs them.

You can test the self-staging and restore path without a Y2: `sh firmware/poc/tests/test-own-extensions.sh` covers own-copy precedence, Linux stage/apply/restore/remove, path-traversal rejection, update-all, Rockbox forks and the offline image copy.

## Own extensions and Update Extensions

The seeded own extensions are:

| Id | Name | What it adds |
| --- | --- | --- |
| `wifi` | Wi-Fi | Scan, join and manage saved networks from Settings. |
| `bluetooth` | Bluetooth | Pair, connect and switch Bluetooth audio from Settings. |
| `youtube-music` | YouTube Music | Search and download music to the iPod; carries its Linux payload. |
| `credits` | Credits | Donors, donated projects and the projects Iridium and vPod are built with. |
| `power-off` | Power Off | Settings row that asks the host to stop the iPod, unmount and power off the Y2. |
| `report-bug` | Report a Bug | Settings row with a QR code for the issue tracker and a second page for Discord, with the firmware's name and version; nothing is sent and it also works on a real iPod Classic. |
| `reprise-update` | Update RepriseOS | Asks Iridium to install the latest RepriseOS from Wi-Fi. |
| `extension-manager` | Get More... | Games, apps and extensions in one place; version 0.5.0 adds Update Extensions. |
| `ext-diag` | ExtDiag | Shows why an installed extension did or did not start. |
| `voice-memos` | Voice Memos | Shows the stock Voice Memos screen; microphone capture is not supported yet. |
| `y2-radio` | Y2 Radio | Opens Apple's own iPod Classic Radio screen and drives the Y2 FM tuner from its controls while FM mode is Alt and a 3.5 mm plug is in the jack. The runner answers the screen's model and tuner hooks with `podium-radio-ctl`; it falls back to `fm-open` when the native screen is unavailable. It replaces the older `fm-radio` extension. |

There are three places where a person can start the same operation:

- **RepriseOS Get More... > Update Extensions** (fifth row). The extension sends job op `40` (`JOB_OP_UPDATE` in `repriseOS-extensions/extensions/shared/job.h`). The runner maps op 40 to `iridium-install --update-all` in the table in `firmware/runner/s5l8702.c`. The result page then restarts the guest into the normal staged-apply path.
- **Iridium Get More > Update Extensions**. The front-end page runs `/usr/bin/iridium-install --update-all` followed by `--apply` while the guest is stopped, then shows a result page.
- **Quick Menu > Get More > Update Extensions**. The radio front end runs `iridium-install --update-all` with a progress screen and asks for Wi-Fi when there is no network. Restarting the iPod applies the staged items.

Backend behaviour of `--update-all`:

1. Refreshes the installed-state cache from the vPod drive (or uses the cached state if a guest is running).
2. Walks every extension in the merged catalog (own entries overriding official ones). For each extension that is installed, it stages the newest release, including its `requires` dependencies and Linux payload when its SHA-256 or Linux hash changed.
3. Walks the Rockbox add-on catalog and stages every add-on.
4. Prints `ok\tUpdates are ready` when anything is staged, or `ok\tEverything is up to date` when nothing needs staging.

`--apply` is the only command that mounts the vPod volume for writing. It installs staged `.rvx` files into `/Reprise/Extensions/<id>.rvx` (and the seed copy when present), applies Linux payloads, and installs every staged Rockbox add-on. It is called by the Iridium menus, by the RepriseOS staged-apply/restart path (op 102), and by the boot flow.

Install state is cached in `/run/iridium-install/installed-state.tsv` (override with `IRIDIUM_INSTALL_STATE`) so the Get More list can show Installed, Update and Staged while RepriseOS owns the disk. Staging downloads live in `/data/iridium/staged/<kind>/<id>.{meta,pkg,linux}` and are written atomically; a missing `.meta` means an incomplete stage is ignored.

## Rockbox add-ons for every fork

Our Rockbox additions are ordinary `.rock` plugins in `firmware/rockbox-plugins/`. `tools/pack-own-extensions` copies the built files into `packages/rockbox/` and writes a TSV catalog:

```
id<TAB>name<TAB>version<TAB>sha256<TAB>size<TAB>filename
credits<TAB>Credits<TAB>1.0.0<TAB><sha256><TAB>1234<TAB>credits.rock
```

`--stage rockbox <id>` downloads the file from `rockbox/<filename>` in our packages folder (or takes the copy in the image when there is no network). `--apply` calls `apply_rockbox_addon` for each staged add-on:

- It stages the plugin through the ABI-aware helper for every `.rockbox` and `.rockbox-*` profile on the mounted vPod drive and in the internal disk copy at `/data/podium/disk/`.
- Where the build's plugin header matches Rockbox 4.0, it installs the native add-on.
- Where the build has a plugin loader but a different ABI, it generates a tiny hypercall plugin carrying that build's own header for the same host page.
- A fork without a plugin loader, including PodBox 26.12.19, cannot load `.rock` plugins; its host Quick Menu remains available with Menu/Back + Select/OK.
- `report_bug.rock` draws its QR code with the LCD calls in the theme's foreground and background and its current font; the pages need no Linux call. On a fork with a plugin loader but a different ABI, `iridium-rockbox-addons` generates an opener for host page 6.
- `fm_radio.rock` is the Rockbox FM Radio GUI add-on. It draws in the current Rockbox theme's colours and font and tunes the Y2 tuner directly through op 46 (state), 51 (power), 52 (tune), 53 (seek), 56 (host audio) and 57 (RDS) while Rockbox keeps running. Stock Rockbox 4.0 for `ipod6g` has no native Radio screen, so this plugin is the radio GUI on Rockbox forks; it falls back to `fm-open` on an older host.

`better_keyboard.rock` is the Rockbox Better Keyboard add-on: the same sets (abc, ABC, 123) as the RepriseOS extension, compiled from the same `sets.c`, drawn in the theme's foreground and background colours with its font, and a `More` key that opens Rockbox's own full keyboard. `wi-fi.rock` and `youtube_music.rock` use the same tray through `bk_input()` for passphrases and searches. It has no host page, so a Rockbox build with a different plugin ABI gets no copy (it is native-only, like Credits and Power Off; Get Themes is shelved since 26 December 2026, see `docs/ROCKBOX-THEMES.md`). `bk_input()` in `firmware/rockbox-plugins/better_keyboard.h` takes the same arguments as `kbd_input()`. The core keyboard patches in `firmware/rockbox-patches/` give Rockbox's own `kbd_input()` the same tray when applied.
- The Bluetooth and Wi-Fi add-ons are a work in progress. Bluetooth, Wi-Fi and Audio Output settings are always available at any time on any firmware from the host Quick Menu with Menu/Back + Select/OK.

Rockbox add-ons update in place and are not removed by `--remove`; the next `--update-all` stages them again. Path-like or `..` ids and filenames are rejected when the catalog is read and again before copying.

## Rebuilding our packages and first-install zips

Prerequisites on Linux, Docker or Colima on macOS: Python 3.11 or later, `git`, `curl`, `unzip`, GNU `make`, e2fsprogs (`debugfs`, `e2fsck`, `mke2fs`) and an ARM cross toolchain (`arm-linux-gnueabihf-gcc`, `arm-linux-gnueabihf-objcopy`, `arm-linux-gnueabihf-nm`). The RVX SDK needs a version that supports translations and `repository`, such as `firmware/.cache/rvx-sdk/repriseos-rvx-sdk-2.21.0` after `tools/fetch-first-install-inputs baseline-326`.

```sh
# 1. Inputs and ARM tools (Linux or an armv7 Linux container)
tools/fetch-first-install-inputs baseline-326
CROSS=arm-linux-gnueabihf- tools/build-poc.sh

# 2. RVX extension and Rockbox plugin builds
tools/build-rvx --sdk firmware/.cache/rvx-sdk/repriseos-rvx-sdk-2.21.0 \
  firmware/rvx/extension-manager
make -C firmware/rockbox-plugins rocks

# 3. Pack our own extension catalog, Linux payloads and Rockbox add-ons
python3 tools/pack-own-extensions

# 4. Check the guest inputs that the builder embeds
tools/classic-inputs

# 5. Build a first-install zip (repeat for each experience)
python3 firmware/make-flash-package.py --experience vpod-reprise \
  --release firmware/.cache/ci-inputs/y2linux/Y2Linux-1.0.0-beta.9.3.73-first-install \
  --radio-firmware firmware/.cache/ci-inputs/radiofw \
  --classic-reprise firmware/guest/classic-2.0.5/reprise.bin \
  --classic-osos firmware/guest/classic-2.0.5/osos.bin \
  --classic-rvx firmware/guest/classic-2.0.5/extensions \
  --no-owner-key --out firmware/out
```

Experiences are `iridium`, `vpod-reprise`, `vpod-rockbox`, `vpod-podbox`, `vpod-rockpod` and `vpod-classic`. Every flavour ships the same host tools, runner, RVX extensions, own packages, Linux payloads and Rockbox add-ons; only the curated guest firmware and its inputs differ. `firmware/install-vpod.py` stages `repriseOS-extensions/packages/**` into `/data/podium/own-extensions/` in every image, so the zips work offline and on first boot. The builder does not write the preloader, boot loader, NVRAM or calibration partitions. Use SP Flash Tool in **Download Only** mode. See `docs/EXPERIENCES.md`, `docs/CLASSIC-REPRISE.md` and `docs/PREVIEW.md` for the full builder options.

When you change an extension that is also seeded in the Classic guest set:

1. Bump the version in its manifest (`firmware/rvx/<id>/manifest.toml` or `repriseOS-extensions/extensions/<id>/manifest.toml`).
2. Rebuild the `.rvx`, copy it into `firmware/guest/classic-2.0.5/extensions/<id>.rvx`, and update the matching lines in `firmware/guest/classic-2.0.5/MANIFEST.sha256` and `REPRISE-VERSION` (including the `REPRISE-VERSION` digest in `MANIFEST.sha256`).
3. Run `tools/classic-inputs` and `python3 tools/pack-own-extensions`.
4. Run `firmware/poc/tests/test-own-extensions.sh`, `test-iridium-install.sh`, `test-extension-catalog.sh`, `test-get-more-menu.sh`, `test-onboarding-offline.sh` and `tools/build-poc.sh`.
5. Rebuild and re-release the six first-install zips so the image copy matches the published catalog.

## Extending and testing without a player

The `iridium-install` environment variables make a complete fake device possible on a workstation:

| Variable | Default | Purpose |
| --- | --- | --- |
| `IRIDIUM_VPOD` | `/usr/bin/iridium-vpod` | Mount helper stub. |
| `IRIDIUM_FETCH` | `/usr/bin/iridium-fetch` | HTTP/file downloader stub. |
| `IRIDIUM_STAGED` | `/data/iridium/staged` | Staging area. |
| `IRIDIUM_DATA` | `/data/iridium` | Data root for Linux payloads and caches. |
| `IRIDIUM_ROOT` | empty | Alternate rootfs for `apply_linux` and `--restore-linux` tests. |
| `IRIDIUM_LINUX_DIR` | `$IRIDIUM_DATA/extensions` | Linux payload working/backup root. |
| `IRIDIUM_RB_DISK` | `/data/podium/disk` | Internal Rockbox profile copy. |
| `IRIDIUM_INSTALL_STATE` | `/run/iridium-install/installed-state.tsv` | Cached installed-state file. |
| `IRIDIUM_OWN_PACKAGES` | GitHub raw packages folder | Own package URL base. |
| `IRIDIUM_OWN_CATALOG` | `$OWN_PACKAGES/catalog-v1.json` | Own catalog URL. |
| `IRIDIUM_OWN_SHIPPED` | `/data/podium/own-extensions` | Shipped copy fallback. |
| `IRIDIUM_OWN_CACHE` | `/data/iridium/own-catalog.json` | Live own catalog cache. |
| `IRIDIUM_ROCKBOX_CATALOG` | `$OWN_PACKAGES/rockbox/catalog-v1.tsv` | Rockbox catalog URL. |
| `IRIDIUM_ROCKBOX_CACHE` | `/data/iridium/rockbox-catalog.tsv` | Rockbox catalog cache. |
| `IRIDIUM_EXTENSION_CATALOG` | RepriseOS extensions raw URL | Official extension catalog base. |
| `IRIDIUM_HOMEBREW_CATALOG` | RepriseOS homebrew raw URL | Official homebrew catalog. |

Useful commands:

```sh
sh firmware/poc/tests/test-own-extensions.sh       # own catalog, Linux payloads, Rockbox, update-all
sh firmware/poc/tests/test-iridium-install.sh      # install/info/stage/apply/remove/update
sh firmware/poc/tests/test-extension-catalog.sh    # official catalog listing and fallback
sh firmware/poc/tests/test-get-more-menu.sh        # menu labels, Erase wording, Update Extensions
sh firmware/poc/tests/test-onboarding-offline.sh   # offline onboarding and fallback copy
tools/classic-inputs                               # guest digest list
python3 tools/site/gen.py && tools/site-check      # website and no-dash/link checks
```

The on-device behaviour of the current preview zips was not checked on the Y2 at the time of writing; these tests cover the Linux tools and the pinned guest inputs.

## Adding a new own extension

How an extension asks Linux for something, with every call and answer, is in
[IRIDIUM-REPRISE-BRIDGE.md](IRIDIUM-REPRISE-BRIDGE.md).

1. Start from an existing extension under `firmware/rvx/` or `repriseOS-extensions/extensions/`; keep the shared helpers (`job.c`, `working.c`, `online.c`, `radio.c`) in `repriseOS-extensions/extensions/shared/`.
   For the look of the iPod's own pages there are three more: `ipod_page.c` (the silver title bar, the two bold types, one step of the wheel for one row, and letters for names that come from outside), `tall_list.c` (rows with a picture, a title and a line, as in Music > Search) and `keyboard.c` (the letter tray). Their measures are the iPod's, to the pixel: `docs/evidence/2026-12-26-search-page/`.
   Text is typed on the iPod's own keyboard, the strip of letters in Search. The Better Keyboard extension gives every such strip capitals, digits and signs (Play/Pause changes the set) and offers a table of functions to other extensions: `better_keyboard.h`. Ask for it each time your page opens a keyboard; without it, the strip has the iPod's 26 letters and still works. A letter that the iPod's menus and music do not contain is blank until `page_letters()` has asked for it.
2. Give `manifest.toml` a unique lowercase `id`, a `version`, a valid `repository` URL, `firmware_id = "660eb6ff"`, and as `api` the lowest version that has what you call (ours say 2.4 to 2.12; RepriseOS 0.5.5 offers 2.21). The SDK rejects unknown keys and requires `repository` in this version.
3. Build it with `tools/build-rvx --sdk <sdk> <source-dir>`, and with a compiler whose helper library is ARMv5 (Debian: `gcc-arm-linux-gnueabi`). The iPod's processor ends at a division helper made for ARMv7; `build-rvx` refuses such a build.
4. Add `("<id>", path-to-rvx)` to `OWN` in `tools/pack-own-extensions`; add `LINUX_PAYLOADS` when it carries Linux files.
5. Run `python3 tools/pack-own-extensions`. The new `.rvx` appears in `packages/`, the catalog entry appears, and the next first-install zip embeds it under `/data/podium/own-extensions/`.
6. Publish the packages folder in `ryan-specter/y2linux-vpod`. Existing devices see the new version on their next catalog refresh; Update Extensions or installing from Get More stages it.

Do not rename existing ids unless you also handle removals on devices: updates match by id, and an old install that disappears from the catalog is simply left in place.

## Preview releases and where to report issues

Each flavour has a GitHub repository with its own release notes and build instructions, and a small documentation site:

| Firmware | Preview tag | Repository | Documentation |
| --- | --- | --- | --- |
| Iridium Full | `0.9.0` | `https://github.com/ryan-specter/y2linux-vpod` | Main site and this document |
| RepriseOS | `0.5.5` | `https://github.com/y1-community/repriseos-vpod` | Repository README and mini-site |
| Rockbox | `4.0` | `https://github.com/ryan-specter/Y2-Rockbox` | Repository README and mini-site |
| PodBox | `26.12.19` | `https://github.com/y1-community/podbox-vpod` | Repository README and mini-site |
| RockPod | `5.5` | `https://github.com/y1-community/rockpod-vpod` | Repository README and mini-site |
| iPod classic | `2.0.5` | `https://github.com/y1-community/ipod-classic-vpod` | Repository README and mini-site |

Each release publishes `rom_y2.zip` for Innioasis Updater CE and the documentation sites are published from `docs/` in those repositories. The repository READMEs contain the dependencies, the exact `make-flash-package.py` command for that firmware and the upstream policy. Every preview release note says that the user is testing a brand new emulator and gives the GitHub issue link and the Discord invite. `tools/publish-flavour-roms.sh` refuses notes that leave these out.

Improvements belong upstream in `ryan-specter/y2linux-vpod`, not in a flavour repository. A firmware-specific adaptation belongs in that firmware's own project or in an ordinary extension/addon written against the documented bridge, with the same best practices used by the existing extensions. Flavour repositories carry only their release asset, site and README; they do not fork the runner or host tools.

What counts as an improvement, how it is kept firmware-agnostic, and the regression checks
that block a PR are in `AGENTS.md` rule 2c and `docs/DEVELOPERS.md`. Every extension,
add-on and downloader follows the catalog, `iridium-install` staging, SHA-256 and
`Update Extensions` pipeline above; do not add a second downloader or updater. The
`y2-firmware-extensions` skill is the agent checklist.

## Development paths and publishing

`docs/DEVELOPERS.md` describes the three ways to make custom firmware for the
Innioasis Y2: an Android base firmware, a Linux base (fork Y2Linux or Iridium), or an
iPod Classic firmware in Iridium + vPod. It also indexes the developer skills
(`y2-ipod-firmware`, `y2-iridium-lab`, `y2-firmware-extensions`,
`y2-firmware-release`). Publishing a single-firmware `rom_y2.zip` and requesting the
optional, recommended Innioasis Updater listing follows the process documented at
<https://innioasis.app/developers.html>; keep this repository's developer docs and
that page aligned.

## Card space for extensions

The Linux/Iridium side of the card keeps a minimum free amount: 2 GB on
cards up to 32 GB, 4 GB on cards over 32 GB up to 128 GB, 8 GB on cards
of 128 GB and over. The smallest card Iridium sets up is 8 GB. Extensions
with a Linux payload must declare its size, check free space before
copying, and leave the reserve free. See [CARD-SPACE.md](CARD-SPACE.md)
and the Iridium Extras plan in
[plan/21-iridium-extras.md](plan/21-iridium-extras.md).
