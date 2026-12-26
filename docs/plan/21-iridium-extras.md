# Iridium Extras: modular extras for Iridium and vPod

**Status:** Plan — design only, nothing here is implemented or tried on a
player.  
**Date:** 2026-12-26.  
**Request:** Owner, 26 December 2026: define an Iridium Extras system to
extend Iridium in a modular way, designed around Alpine Package Keeper
(`apk`) and integrated with it, able to add GUIs, menus, features and
menu pages on the fly, applying to Iridium as a whole, with feature flags
for firmware flavours and builds. Also document the card-space rules for
extension and Rockbox plugin developers.

**Related:** `docs/plan/20-iridium-apk-packages.md` (the apk package
update plan), `docs/EXTENSIONS.md` (current catalog and Linux payloads),
`docs/CARD-SPACE.md` (reserve rules), `docs/IRIDIUM-REPRISE-BRIDGE.md`
(hypercall 0x100/0x101), `docs/ROCKBOX-THEMES.md` (a small extra built
this way).

## 1. Goal and non-goals

An **Extra** is one removable piece that adds something to Iridium
without a firmware flash:

- a Linux program or service (for example a theme tool, a sync helper, a
  game);
- a menu row or page in the Iridium menu;
- a Rockbox add-on (`.rock`) or RepriseOS extension (`.rvx`);
- data or a catalog entry (themes, games, artwork).

An Extra must be:

1. **Modular** — its own files, manifest, installed switch and removal.
2. **APK-backed** — installed, upgraded and removed by `apk` (the static
   Alpine package manager from plan 20), so dependencies, versions and
   the installed database have one owner.
3. **Declarative for UI** — a menu row or a page is described by a file
   plus a command; adding one needs no Iridium rebuild and no reboot.
4. **Feature-flagged** — the same Extra can be off in a flavour or build
   (for example single-firmware `reprise`, `rockbox`, `classic`, or
   `iridium-full`), and a sub-feature can have its own flag.
5. **Card-safe** — it never takes the Linux/Iridium side below its
   reserve (`docs/CARD-SPACE.md`).

Non-goals for the first version: a cloud marketplace, replacing
RepriseOS extensions or the Innioasis Updater, running musl/Alpine
dynamic binaries against glibc Y2Linux (see plan 20 §2), and hot code
loading into the runner or the guest firmware.

## 2. What already exists

| Piece | Where | What Extras reuses |
| --- | --- | --- |
| `iridium-install` | `firmware/poc/iridium-install` | Catalog parsing (RepriseOS v2 JSON, own `catalog-v1.json`, Rockbox `catalog-v1.tsv`), download, SHA-256 check, staging, apply, restore after a rootfs update, install into `.rockbox*` profiles. |
| Own catalog | `repriseOS-extensions/packages/` (`tools/pack-own-extensions`) | The release metadata shape (`schema_version: 2`, `linux.url`, `firmware_id`). |
| Linux payloads | `linux/<id>.tar.gz` | Rootfs files applied by `iridium-install` and restored after an OTA. |
| Rockbox add-ons | `repriseOS-extensions/packages/rockbox/` | `.rock` files staged into every profile by `iridium-rockbox-addons`. |
| Flags | `podium-flags` (`firmware/poc/podium-flags`) | The existing flag storage and command used by builds and flavours. |
| Alpine plan | `docs/plan/20-iridium-apk-packages.md` | Static `apk`, root `/data/iridium/pkgroot`, own repository only, `!tracedeps`, `y2linux-abi` virtual package, atomic sync into `/`. |
| Desktop/menu | `iridium-desktop`, `podium-conduit` | The Iridium menu that reads rows and draws pages. |

Extras does **not** replace these. It adds one manifest, one wrapper
command, one menu discovery folder and one flag namespace on top.

## 3. The Extra unit

### 3.1 Package and manifest

One Extra is one Alpine package with id `<id>` (lowercase letters,
digits and `-`, at most 32 characters). Its repository entry carries:

- `extra.json` (installed as `/data/iridium/extras/<id>/extra.json`):

```json
{
  "schema": 1,
  "id": "rockbox-themes",
  "name": "Rockbox Themes",
  "version": "1.0.0",
  "kind": ["linux-app", "menu-page", "rockbox-addon"],
  "flavours": ["iridium-full", "reprise", "rockbox", "classic"],
  "builds": ["ipod6g"],
  "flags": {
    "enabled": true,
    "features": { "offline-set": true }
  },
  "linux": {
    "size_bytes": 1200000,
    "files": ["/usr/bin/iridium-themes",
              "/usr/share/iridium/rockbox-themes/catalog.tsv"]
  },
  "menu": [
    {
      "id": "rockbox-themes.open",
      "group": "extras",
      "title": "Get Themes",
      "icon": "plugin",
      "command": ["/usr/bin/iridium-themes-menu"],
      "flag": "enabled",
      "requires": "linux"
    }
  ],
  "rockbox": { "plugins": ["themes.rock"] },
  "depends": ["y2linux-abi"]
}
```

Rules:

- `kind` is a list from `linux-app`, `menu-page`, `panel`, `rockbox`,
  `reprise-extension`, `data`.
- `linux.files` lists every path outside `/data/iridium/extras/<id>/`
  that the package owns. Paths outside `/usr/share/iridium`,
  `/usr/bin`, `/usr/sbin`, `/usr/lib`, `/etc/init.d` and `/data/...` are
  refused. Nothing in `/lib`, `/bin`, `/sbin` or the kernel modules is
  allowed.
- A package's private data lives under `/data/iridium/extras/<id>/`,
  which an uninstall removes.
- `size_bytes` is the unpacked Linux-side payload. A package that adds
  more than 32 MB must be split or download its optional data on demand
  into `/data/iridium/extras/<id>/cache`.
- The apk package name may carry the version; the id in `extra.json`
  must match the catalog id.

### 3.2 How apk is used

Per plan 20, `apk` runs as a static binary against a root on `/data`
(so a rootfs OTA does not erase its database):

- binary: `/usr/sbin/iridium-apk-bin` (or `/data/iridium/apk.static`),
  invoked by `/usr/bin/iridium-extras` (pure POSIX `/bin/sh`, no
  `python3` needed on single-firmware builds);
- root: `/data/iridium/pkgroot`;
- repositories: only `file:///data/iridium/extras/repo` and the own
  HTTPS repository, never Alpine `main`/`community`;
- every package is built with `!tracedeps` and no `so:` deps, and
  depends on the synthetic `y2linux-abi=<series>` virtual package;
- packages are plain `.apk` files built by a small build script in the
  repository (an abuild-compatible APKBUILD or a pure-Python packer with
  the same tar + signature layout). The signature is checked by apk.

`iridium-extras` is the one entry point:

```
iridium-extras list                 installed and available extras
iridium-extras install ID           download, check space, apk add, apply UI
iridium-extras remove ID            apk del, remove private data, remove UI
iridium-extras update-all           refresh catalogs and upgrade
iridium-extras enable|disable ID    set extras.<id> flag
iridium-extras enable|disable ID.F set extras.<id>.features.F flag
iridium-extras refresh              re-read menu.d and flags, redraw menu
iridium-extras status               free space, reserve, installed state
```

`install` is atomic enough to recover from a power cut: download to a
temporary folder, verify SHA-256, run apk, write `extra.json`, run the
apply hooks, then move a `ready` marker. A failed hook rolls back the
package; a missing `ready` marker on the next start cleans up.

After `apk` installs or removes files, the same sync step as plan 20 copies
allowed rootfs files from the package root into `/` and records them so
`iridium-install`'s restore after a rootfs OTA keeps them. Rockbox
plugins are then staged by `iridium-rockbox-addons` into every matching
profile; a profile whose plugin ABI differs keeps the existing
hypercall-fallback rule (or gets no plugin if no fallback page exists).

## 4. Menus and GUIs on the fly

### 4.1 Menu rows

Extras declare menu rows in `extra.json` and in
`/data/iridium/extras/menu.d/<id>.entry` (tab-separated, written by
`iridium-extras install`, removed on remove). Fields:

```
id<TAB>group<TAB>title<TAB>icon<TAB>command<TAB>flag<TAB>order<TAB>requires
```

- `group` is one of `extras`, `games`, `media`, `settings`, `tools` or a
  group declared by another Extra; the desktop puts the row in the
  matching menu.
- `flag` is a feature-flag name (section 5). A row whose flag is off is
  not shown and cannot be started.
- `order` sorts rows in a group (lower first, ties by title).
- `command` is one executable with arguments, not a shell string. It
  must be an installed file listed in `linux.files`, `/data/iridium/...`
  or an existing Iridium tool.
- `requires` is `linux`, `firmware`, `network` or empty; the desktop
  greys the row (with a one-line reason) when the requirement is absent.

The desktop reads `menu.d/` at start and on `SIGUSR1` (sent by
`iridium-extras refresh`), so a new row appears as soon as the package is
installed. No firmware rebuild, no reboot.

### 4.2 GUI pages

Three kinds of page, in growing cost:

1. **Command row (`linux-app`)** — the desktop pauses its drawing, gives
   the screen to the command (320x240, RGB565 or the existing desktop
   surface), waits for exit, then redraws. Cancel/timeout and a stuck
   program are handled by the desktop (30 s grace, then SIGTERM). The
   command uses the same input keys and screen helpers as other Iridium
   tools. This covers a settings picker, a list page, a game launcher.
2. **Panel row (`panel`)** — the row opens one of the runner's existing
   hypercall 0x100 pages (1 Bluetooth, 2 Wi-Fi, 5 YouTube Music, 6 Report
   a Bug). This is how a Rockbox add-on and its Linux menu share one
   page. New panels are added only by a runner change; an Extra can
   reference an existing page number, not invent one.
3. **Guest row (firmware / RepriseOS extension)** — the row delegates to
   the existing guest menu or RepriseOS extension mechanism. Extras only
   carries the manifest and the files.

A separate process may not write the framebuffer while the desktop is
drawing. The `pause`/`resume` handshake is part of the desktop API; a
command gets a non-zero exit on "screen busy" and shows a plain sentence.

### 4.3 Icons

Menu icons use the existing icon set by name (`plugin`, `submenu`,
`settings`, `game`, `folder`, `music`, ...). An Extra may ship one
monochrome 24x24 PNG/bitmap in the package; the catalog build converts
it to the desktop's icon format. No arbitrary image decoding in the
desktop process.

## 5. Feature flags

Flags live in the existing `podium-flags` store (persisted under
`/data`, so they survive a rootfs OTA), in the namespace:

```
extras.<id>                    on | off   (whole Extra)
extras.<id>.features.<name>    on | off   (one feature)
```

Resolution order, highest first:

1. an explicit owner flag in `/data/iridium/flags` (set by
   `iridium-extras enable/disable`);
2. the build's locked flags from the image (for a single-firmware spin,
   an Extra that does not belong in that flavour is locked off and
   `disable` still wins);
3. the Extra's `flags` defaults in `extra.json`;
4. the flavour default (`iridium-full` enables missing features except
   ones marked `default: false`; `reprise`, `rockbox`, `classic` enable
   only what their manifest lists).

The default matrix for an Extra is checked at install time: if the
current flavour/build has `extras.<id>` off by default, `install` says
so ("Get Themes is off in this build") and does not install the menu row
unless the owner turns it on.

`iridium-extras` and the desktop both use one small flag reader (POSIX
shell library or the desktop's own implementation from the same spec) so
the menu and the command agree.

## 6. Card space

Every install, update and on-demand download checks the Linux side's
free space before writing:

```
free_now >= reserve_for_card + payload_bytes + temporary_bytes
```

where `reserve_for_card` is 2 GB (card ≤ 32 GB), 4 GB (> 32 GB to
128 GB) or 8 GB (128 GB and over) as in `docs/CARD-SPACE.md`, and
`temporary_bytes` is the download plus unpacked size while staging.
The check uses the Linux partition that holds `/data`; the vPod side's
8 MiB check in `iridium-install` stays as a last guard.

Refusal text: "Not enough space on the card. Iridium keeps [2|4|8] GB
free on the Linux side; this needs [N] MB more." Nothing is written on
refusal. A card that was split with a smaller Linux side uses that side's
actual size and the "never more than half the card" rule from
`iridium-split`.

`iridium-extras status` prints the card size, free space on both sides,
the current reserve and any Extra whose downloads are using space.
Uninstall removes private data under `/data/iridium/extras/<id>/` unless
the owner keeps user files; the packaged files come from apk.

## 7. Security rules

- All downloads use HTTPS with SHA-256 from the signed catalog; apk also
  checks its own package signature. A mismatch stops before unpacking.
- Package files are packed into a staging root, checked against the
  manifest allowlist, and only then synced to `/`. No `..`, symlink or
  device node is accepted in a payload.
- Extras run as the same user as other Iridium tools today (root for
  install, the desktop user for GUI). They may not install setuid files,
  edit `/etc/passwd`, or write outside their listed files.
- `command` values are argv lists, not shell strings; the desktop never
  runs `/bin/sh -c` on manifest text.
- Pairing keys, credentials and owner data stay out of Extras packages
  and out of logs.

## 8. Relationship to existing extension systems

| System | Extras does |
| --- | --- |
| RepriseOS `.rvx` extensions | Leaves them as they are. An Extra of kind `reprise-extension` can package one and register a menu row; the RepriseOS extension manager still owns it. |
| Rockbox `.rock` | Copies them into profiles through `iridium-rockbox-addons`, with the existing ABI rule. Get Themes is the first Extra of this shape. |
| Click-wheel games and homebrew | Keeps their catalogs and installer; adds a manifest and menu row when installed through Extras. |
| Innioasis Updater | Unchanged: it installs firmware packages, not Extras. |

## 9. Delivery phases

**Phase 1 — Manifest, wrapper, menu rows, flags (small).**

- `iridium-extras` shell tool with `list/status/install/remove/enable/disable/refresh` using a stub `apk.static` in tests.
- `extra.json` + `menu.d/*.entry` reader in `iridium-desktop` (or a small helper the desktop calls); `SIGUSR1` reload.
- Flag namespace in `podium-flags`; default matrix for the four flavours.
- Wrap `Get Themes` (`iridium-themes` + `themes.rock` + data) as the first Extra manifest.
- Tests: manifest validation, allowlist refusal, flag precedence, menu reload, install/remove, card-space refusal with a fake DF; no player needed. On-player test: row appears after install, disappears after remove.

**Phase 2 — apk integration and rootfs sync.**

- Static apk repo and package builder; apk database under `/data/iridium/pkgroot`; `y2linux-abi` package.
- Sync installed package files into `/` and record them for restore; rollback on power cut.
- Tests: plan 20's package tests plus Extras install/remove with a real `.apk`; free-space check with the reserve values; upgrade while a menu row is open.

**Phase 3 — GUI page handshake and catalog.**

- Desktop releases the screen for command rows and resumes; `panel` rows open existing 0x100 pages; icon conversion.
- One Extra with a full picker page (candidate: Y2 colourways) as the reference GUI Extra.
- Catalog entries in the own repository; `Get More > Update Extensions` shows Extras if the owner updates from there (optional integration).

**Phase 4 — polish.**

- `iridium-extras status` data for the About/Card page; download-on-demand cache cleanup; removal frees space and reports it.

## 10. Open questions

1. Can `apk.static` from Alpine run directly on Y2Linux's glibc kernel interface without a musl loader? Plan 20 assumes yes for the static binary; confirm with a real build on the Y2 (or on the ARM chroot).
2. Who sends `SIGUSR1` to the desktop when a menu changes: `iridium-extras refresh` or a small file-watch in the desktop? SIGUSR1 is simpler; confirm the desktop is not running as a different user.
3. Should a command row be allowed to draw with the existing framebuffer helpers directly, or must it use a small C "page" library? A shared library avoids every Extra copying drawing code.
4. Does `podium-flags` support per-feature keys today, or do we add a namespaced key file under `/data/iridium/flags`? Check its source before Phase 1.
5. Is there a single place that knows the current firmware flavour/build at runtime, or must Extras write one at image build time?
