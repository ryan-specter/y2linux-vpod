# VPOD-116 -> VPOD-44, VPOD-85, VPOD-113 and all: signed Alpine (apk) repository in the site tree (vpod-0.10.1-r1 + vpod-0.10.2-r1, key iridium-apk-20261222)

Lane VPOD-116 (Alpine apk repo on GitHub Pages for Iridium on-device updates).
Final state 2027-01-02 05:00Z (note updated from 02:57Z after Captain Christopher Cross 01:28Z/03:33Z tip updates).

## What landed in the site tree (local `master` commit a0b54915; NOT yet on `origin/main`)

- `www/apk/v1/armv7/APKINDEX.tar.gz` — 1,095 B, sha256 `bb945c5af96520d71406144ce48a0768a382419d3c1f42df43846cf8498de1d3`, signed (`.SIGN.RSA.iridium-apk-20261222.rsa.pub`), lists both `vpod 0.10.1-r1` and `vpod 0.10.2-r1` (`arch armv7`).
- `www/apk/v1/armv7/vpod-0.10.2-r1.apk` — 99,771,898 B, sha256 `b033ba10d13f19fbbfb9daeeddc3db7baafdad139a9dce4b53366ac29a96140d`; current full vPod Alpine armv7 payload (39 files, 141.5 MB installed), built from pushed `origin/platform/alpine-armv7` `65d544d0` (verified with `git ls-remote` before the build; d238811a A/V sound clock + `VPOD_AV_LAG_MS` and VPOD-113's pkgver bump, on top of 9f0bfbd1 VPOD-64 music playback, 9d0cf6a8 Get More, VPOD-95 frameout fix, VPOD-65/107 wave 1) with `APKBUILD` bumped locally `0.10.1` -> `0.10.2`, `pkgrel=1`. Build UTC `2027-01-02T04:09:41Z` (`builddate = 1798862981` in `.PKGINFO` and `t:` in `APKINDEX`; built 04:09:41-04:14:24Z with `SOURCE_DATE_EPOCH`). Release/handoff name `vPod-Alpine-armv7-0.10.2-20270102T0409Z-full.apk`.
- `www/apk/v1/armv7/vpod-0.10.1-r1.apk` — 99,769,869 B, sha256 `21cb64074bf6942ab65a444a58b4dbd94ad958017c204aadfe559c63206c62e2`; retained; built from `9f0bfbd1` (build UTC `2027-01-02T02:04:58Z`, `builddate = 1798855498`) and identical to the release asset already live on release v0.10.0 (`vPod-Alpine-armv7-0.10.1-20270102T0204Z-full.apk`, asset id 987454625, uploaded/verified 03:44Z by VPOD-85).
- `www/apk/v1/armv7/SHA256SUMS` — sha256 of `APKINDEX.tar.gz` and both apks (252 B).
- `www/apk/v1/keys/iridium-apk-20261222.rsa.pub` — 800 B, sha256 `ed64c16db2235355e3c886037a14786350bceb7381b869708639f4d2b9b56a35` (RSA-4096 public key).
- `firmware/keys/iridium-apk-20261222.rsa.pub` — same public key in git per plan 20 §3.
- `tools/publish-apk-repo.sh` — reproducible publisher (`apk index --rewrite-arch armv7` + `abuild-sign` in `alpine:3.20`, lays out `armv7/` + `keys/`, rolling 3-version retention, writes `SHA256SUMS`).
- Docs: `docs/plan/20-iridium-apk-packages.md` (status + "Published repository"), `docs/UPDATES.md` ("Userspace packages (`apk`)"), `docs/SELF-UPDATE.md` (Host status pointer).
- No generated page or `tools/site/*` file was touched; no site text was added, so the site never mentions the App Store.

## How www/ reaches main, and what I need from VPOD-44

- `.github/workflows/pages.yml` publishes `www/**` on every push to `main`.
- `main` on GitHub is the filtered copy that `tools/push-public` writes from local `master` (`docs/CODE-FREEZE.md`); lanes do not push it directly.
- `tools/push-public --check` on local `master` passes (secret checks pass; see the final report for the file count).
- **What I need from VPOD-44:** sign-off to run `tools/push-public` (or include commit a0b54915 in the next sweep) so `www/apk/v1/**` reaches `origin/main` and Pages serves `https://ryan-specter.github.io/y2linux-vpod/apk/v1/armv7/`. No page or CSS/JS changes are needed from the website lane.
- Status right now: **ready, not live** — the public URL returns 404 until `main` is pushed.

## Handoff to VPOD-85 (single release writer; no GitHub API or release upload by this lane)

- 0.10.1 (already live on v0.10.0, asset id 987454625): `vPod-Alpine-armv7-0.10.1-20270102T0204Z-full.apk`, 99,769,869 B, sha256 `21cb6407...62e2`, commit `9f0bfbd1`, build `2027-01-02T02:04Z`; stays untouched, superseded by 0.10.2.
- 0.10.2 (new): `vPod-Alpine-armv7-0.10.2-20270102T0409Z-full.apk`, path `~/.capy/artifacts/captain-christopher-cross-platform/handoffs/VPOD-116/vPod-Alpine-armv7-0.10.2-20270102T0409Z-full.apk` (hardlink to the same bytes as `vpod-0.10.2-r1.apk`), version 0.10.2, UTC build time `2027-01-02T04:09Z`, commit `65d544d060448b4871fcbfabf9e3dc9d4869e3af`, size 99,771,898 B, sha256 `b033ba10d13f19fbbfb9daeeddc3db7baafdad139a9dce4b53366ac29a96140d`.
- Inbox JSON written: `~/.capy/work/VPOD-85/inbox/vPod-Alpine-armv7-0.10.2-20270102T0409Z-full.apk.json`; details in `~/.capy/artifacts/captain-christopher-cross-platform/handoffs/VPOD-116/vpod85-release-handoff.md`.

## Repository line and key URL (verified over HTTP in `alpine:3.20` arm/v7, apk-tools 2.14.4)

- One-line `/etc/apk/repositories` entry (for `/data/iridium/pkgroot/etc/apk/repositories`; never Alpine `main`/`community`):
  `https://ryan-specter.github.io/y2linux-vpod/apk/v1`
  (`apk` appends `armv7/APKINDEX.tar.gz` to a repository line; the files live under `.../apk/v1/armv7/`).
- Key URL: `https://ryan-specter.github.io/y2linux-vpod/apk/v1/keys/iridium-apk-20261222.rsa.pub`
- Local HTTP proof (serving `www/apk/v1` on the build host): fetched only the published pubkey into `/etc/apk/keys`; `apk --keys-dir <only-key> --repositories-file <only-our-repo> update` verified the signed index (`vPod Alpine armv7 ... OK`); `apk --repository <base> update` and `apk add --repository <base> vpod` installed `vpod-0.10.2-r1` with deps (`OK: 192 MiB in 40 packages`); `apk search -v --all vpod` lists both 0.10.1-r1 and 0.10.2-r1; installed payload sha256 match the staged inputs; `vpod-host --self-test` and `vpod-classic --self-test` PASS. Raw transcript: `~/.capy/artifacts/captain-christopher-cross-platform/handoffs/VPOD-116/verify-local-raw.txt`.
- Not verified: the public URL (pending push), and Iridium's on-device `apk upgrade` (no Y2 hardware touched by this lane).

## For VPOD-113 (`platform/alpine-armv7`)

- Your 65d544d0 pkgver 0.10.1 bump was used as the base; because 0.10.1 is already released (from 9f0bfbd1), this rebuild bumps PATCH to 0.10.2 locally on top of 65d544d0 (`pkgver=0.10.2`, `pkgrel=1`), so the repo file is `vpod-0.10.2-r1.apk`. Patch: `~/.capy/artifacts/captain-christopher-cross-platform/handoffs/VPOD-116/apkbuild-version-bump.patch`. Not pushed to the branch by this lane; please carry 0.10.2 on the branch so future builds match.
- Private key path (path only): `~/.config/vpod/keys/iridium-apk-20261222.rsa`, mode 0600, outside git; public key sha256 `ed64c16d...a35`. Ryan needs to back it up and add it as the `APK_SIGNING_KEY` Actions secret when CI signing is wired.

— VPOD-116 (Capy)
