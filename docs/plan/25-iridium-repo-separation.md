# Iridium / vPod repo separation — concrete migration plan

**Status:** Plan for review — **no repository is created and no file moves
until Ryan approves the split.**
**Date:** 2026-12-31
**Scope:** What moves out of `ryan-specter/y2linux-vpod` into a separate
Iridium repository, what stays, the docs/website changes that define Iridium
and vPod as separate endeavours, and the migration checklist.
**Base:** `platform/iridium-y2/REPO-SPLIT.md` (branch `platform/iridium-y2`,
draft ready for review — that file is not edited here; this plan concretises
it and adds the release/docs/website work).

**Done criterion:** every moved path is named from the current tree, every
kept path is named, the checklist has an owner gate per public action, and
open questions are listed.

---

## 1. Boundary (one paragraph)

vPod is one cross-platform project: the shared Classic machine
(`firmware/runner/`), the frame stream, the hosts under `platform/*`, guest
assets and packaging for every platform. Iridium is Ryan's Y2 Linux
distribution and front end. The split gives Iridium its own repository on top
of upstream Y2Linux so the two can move and release independently; vPod must
never require Iridium, and Iridium may pin or bundle vPod.

## 2. What moves to the Iridium repo (from the current tree)

| Area | Current paths | Notes |
|---|---|---|
| Iridium desktop/menu layer | `firmware/poc/podium-conduit*`, `podium-emulator*`, `podium-usbd`, `podium-usb`, `podium-msc`, `podium-drive`, `podium-radio*`, `podium-reborn*`, `iridium-*` (ctld, keychain, library, split, splash, panel, ipsw*, reprise-update*, tweaks, vncd, youtube*, desktop*, sd-readme, time-sync, repair, profile, rbroot, rbupdate, fatmove, fatlabel, format-vpod) | The front end and its daemons |
| Desktop overlay | `firmware/poc/desktop-overlay/` | Ships only on desktop presets |
| Y2 OS host glue | `firmware/poc/S90conduit`, `S02iridium-split`, `S85user-debug`, `S91usbip`, `iridium-repair`, overlay snapshot | Boot/restore logic |
| Distro build + OTA | `firmware/iridium-build.py`, `iridium-build-gui.py`, `iridium_channel.py`, `iridium-release.pub` | Signed OTA channel |
| Branding/assets | logos, battery/preboot/splash assets referenced by the above | Moves with the front end |
| Y2Linux/Reborn patches carried by our packages | `firmware/patches/` entries that patch the Y2Linux base | Rebased onto the Iridium fork's `iridium/main` |

## 3. What stays in the vPod repo

| Area | Paths |
|---|---|
| The Classic machine | `firmware/runner/` (single source of truth, never forked per target) |
| Hosts | `platform/{macos,windows,linux,ios,android,alpine-armv7,y2reborn-sdk}` |
| Iridium hardware contract | `platform/iridium-y2/` stays as the **contract** (`README.md`, `host-capabilities.json`, `test-iridium-contract.sh`) until the Iridium repo builds an equivalent image |
| Guest assets, extensions, games | `firmware/guest/`, `repriseOS-extensions/`, `games/`, `firmware/rvx/` |
| Package + release automation (for now) | `firmware/make-flash-package.py`, `firmware/install-vpod.py`, `tools/fetch-first-install-inputs`, `tools/push-public` — release automation stays in one place until the split is proven (REPO-SPLIT risk 3) |
| Branches | `main`, all `platform/*`, `y1` (norocoral's; never rewritten) |

Firmware flavour repositories (one repository per firmware, e.g. the Y1 forks)
stay exactly as they are.

## 4. Repository shape (when approved)

- New repo: fork of upstream Y2Linux under ryan-specter, working name
  `iridium-linux-src` (REPO-SPLIT §Execution 1). Note: `ryan-specter/Y2Linux`
  now exists for the **vPod-as-Reborn-app** purpose (see
  `24-y2reborn-vpod-integration.md` §5). Two options for the Iridium repo:
  (a) its own fork as REPO-SPLIT planned, or (b) a branch family on the same
  fork. **Recommend (a)** — different release cadence and audience; Ryan picks.
- Branches: `upstream-main` (fast-forward mirror), `iridium/main` (pinned
  upstream tag + Iridium overlay), `iridium/rebuild` (integration), release
  tags `iridium-vX.Y.Z` naming the upstream tag in notes.
- Iridium consumes vPod as a versioned artifact (runner binary + guest assets
  + manifest), recording the vPod commit in every image manifest.

## 5. Docs / website changes (separate endeavours)

- `www/`: separate vPod and Iridium sections/pages, each linking the other as
  a related project; the Y2 page describes both paths (Iridium firmware vs
  vPod-as-Reborn-app on stock Y2Linux).
- `docs/CREDITS.md` and `www/credits/`: Ryan Specter named as developer of
  Iridium **and** vPod (already required); keep one table, link both.
- `README.md` of `ryan-specter/y2linux-vpod`: describe vPod, name Iridium as a
  separate endeavour with its own repo/releases (doc change only).
- `VPOD-FORK.md` in `ryan-specter/Y2Linux` already states the separation.
- Release notes: Iridium releases name their upstream Y2Linux tag and the vPod
  artifact they bundle; vPod releases stop implying they flash firmware.

## 6. Migration checklist (owner gates in bold)

1. **Ryan approves this split plan** (and picks §4 option a or b). Gate for
   everything below.
2. Tag the vPod runner artifact contract (binary + `IPF1`/`IPE1` +
   `VPOD_RADIO_CTL`) and CI it on every host platform (REPO-SPLIT §4.3).
3. **Create the Iridium repository** (public GitHub write — owner word).
4. Import the §2 paths onto `iridium/main` preserving upstream history; do
   not move runner files; record the upstream tag.
5. Switch the Iridium build to consume the vPod artifact; keep
   `platform/iridium-y2` as the contract; delete nothing from vPod branches
   until the Iridium repo builds an equivalent image (REPO-SPLIT §Execution 4).
6. Move `iridium_channel.py` OTA hosting/manifest URLs with the repo; keep the
   Ed25519 key id (`iridium-release-20261201`) and sequence rules intact;
   rotate nothing silently.
7. Split CI: `first-install.yml` stays with whoever owns
   `make-flash-package.py`; new `apk-repo.yml` (see
   `27-alpine-package-repo.md`) lands in the repo that hosts the packages.
8. Apply the §5 docs/website changes; run `tools/site-check` and
   `tools/progress.py --test`.
9. Tell norocoral the `y1` branch is untouched (project's usual channel).
10. Only after a full Iridium image builds and boots from the new repo: mark
    the moved paths deleted in the vPod repo, in one named commit per area.

## 7. Risks / open questions

- Release pairing (platform-parity hard rule: every release ships matching
  builds) must survive the split — the single release manifest (REPO-SPLIT
  risk 3) is the guard; decide where it lives at step 7.
- The APK GitHub-Pages URL is today planned under `y2linux-vpod`; if packages
  move to the Iridium repo, publish the new URL early and keep a redirect
  path (ties to `27-alpine-package-repo.md`).
- Reborn modularisation upstream (Beta 10 session platform) may move desktop/
  power-menu code the overlay patches — re-check at each upstream bump.
