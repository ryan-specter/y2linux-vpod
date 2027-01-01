# Alpine package keeper (apk) — hosting and device onboarding plan

**Status:** Plan — builds on `docs/plan/20-iridium-apk-packages.md`
(2026-12-22), which already decided the package set, the `apk.static
--root /data/iridium/pkgroot` model, signing and the safe-update lifecycle.
This doc adds what the owner asked on 2026-12-30/31 ("vPod as a Y2Reborn
installable application + on the Alpine package keeper"): where the repo
publishes, how a Y2 device gets it, and the coordination with the
`platform/alpine-armv7` APKBUILD.
**Date:** 2026-12-31

**Done criterion:** every decision cites plan 20 or a command from today;
nothing here publishes anything.

---

## 1. Naming

"Alpine package keeper" = **`apk`-tools** (Alpine's package manager). The
player's root is Buildroot/glibc, not Alpine/musl — so, per plan 20 §2, apk
runs as a static binary in a dedicated root on `/data`
(`apk.static --root /data/iridium/pkgroot`), never against `/`, and the
signed recovery OTA (`firmware/iridium_channel.py`) stays the only updater for
BOOTIMG/RECOVERY/Y2ROOT.

## 2. Where the packages publish (decision)

- **Primary:** GitHub Pages on the project repository,
  `https://ryan-specter.github.io/y2linux-vpod/apk/v1/armv7/` — plan 20 §3
  decision, restated: a flat stable HTTPS directory holding `APKINDEX.tar.gz`
  + `<pkg>-<ver>.apk`, rolling 3-version retention. Releases tie assets to
  per-tag URLs and cannot host one stable APKINDEX; Pages can.
- **Layout:** `/apk/v1/armv7/` versioned path from day one so the URL scheme
  (not the content) absorbs any future move.
- **If/when the Iridium split lands** (`25-iridium-repo-separation.md`): the
  feed may move to the Iridium repo's Pages. Migration = publish the new URL
  in an `iridium-keys`-style update, keep the old path serving a signed
  pointer package for one cycle, then freeze it.
- **What publishes:** only this project's own work — `iridium-keys`,
  `iridium-runner` (the vpod-runner ARMv7 artifact), later the plan-20 package
  set. Never RepriseOS/Rockbox builds, radio firmware, or anything Apple
  (plan 20 §5 hard rule).

## 3. How a Y2 device gets the repo (no user-typed URLs)

1. **Seeded at flash time:** `firmware/make-flash-package.py` stages
   `/etc/iridium/apk/keys/iridium-apk-*.rsa.pub` and seeds
   `/data/iridium/pkgroot/etc/apk/repositories` with the feed URL (plan 20
   §3 key staging). A flashed device is subscribed from first boot.
2. **Rotation/updates travel as the `iridium-keys` package** (signed by the
   old key, carrying old+new pubs — plan 20 §3 rotation ladder).
3. **On the player:** `/usr/bin/iridium-pkg` (POSIX sh around `apk.static`)
   offers check/update/rollback; Iridium's menu surfaces it; a Reborn-app-only
   device (no Iridium) gets the same wrapper inside the app payload — see §5.
4. **Offline safety:** plan 20 §4's four-phase state machine (FETCH → BACKUP →
   APPLY → VERIFY, 2-strike auto-rollback) is unchanged and remains the gate
   for shipping the feed at all.

## 4. Coordination with the `platform/alpine-armv7` APKBUILD

- The lane's `APKBUILD` (fixed for the faad link by VPOD-15, `20498fc6`) and
  the feed's `iridium-runner` package build **the same artifact** — the
  ARMv7 vpod runner — for two consumers (Alpine hosts as a package dependency;
  Y2 userspace via the feed).
- Proposal: one CI job builds the ARMv7 runner once per shared change; the
  APKBUILD consumes it (source= the CI artifact) and `apk-repo.yml` packages
  the identical bytes. No second build, no drift.
- Ownership: `platform/alpine-armv7/APKBUILD` stays the alpine-armv7 lane's
  file — coordinate before any edit (comms note sent 2026-12-31). The feed's
  `abuild`/`apk mkpkg` wrapper (`!tracedeps`, `arch="armv7"`) is new work and
  belongs with the apk lane, not the APKBUILD lane.

## 5. vPod on the feed vs vPod as a Reborn app

Two distribution channels for two different bases, both from the same runner
artifact:

| Channel | Base | Payload | Store location |
|---|---|---|---|
| Reborn application | stock Y2Linux/Y2Reborn (Beta 10 app platform) | `Apps/vpod/` folder: manifest (upstream schema), host binary, runner | `<card>/.vpod-store/` (full-access hand-install) or app-private (sandboxed) — see `24-y2reborn-vpod-integration.md` §4 |
| apk package | Iridium (Buildroot root) | `iridium-runner` + plan-20 package set | `<card>/.vpod-store/` via the unified-storage contract |

The Reborn app can later ride the same feed as an `iridium-*`/`vpod-*` package
delivering the `Apps/vpod/` payload, but the Apps-folder copy remains the
no-store, no-feed fallback — the drive/folder approach the owner asked for.

## 6. Verified / not verified

- **Verified:** plan 20's decisions and measurements (dated 2026-12-22); the
  APKBUILD path and its VPOD-15 fix (branch log); CI workflow names.
- **Not verified:** nothing published, no feed built, no device check — the
  MVP (iridium-keys + iridium-runner) ships only after plan 20 §6's checklist
  and a live Y2 dogfood pass.

## 7. Open questions

1. Long-term feed home: `y2linux-vpod` Pages vs the Iridium repo (decide at
   separation step 7; the versioned URL layout makes either move cheap).
2. Does the Reborn app payload need a feed package at all, or is the store
   (once submittable) + Apps-folder copy enough? Revisit after the Phase A
   app exists on a player.
