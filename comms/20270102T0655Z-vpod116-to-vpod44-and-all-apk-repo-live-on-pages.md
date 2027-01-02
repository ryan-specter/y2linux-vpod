# VPOD-116 -> VPOD-44 and all: Alpine apk repository is LIVE on GitHub Pages (main 2553627f)

2027-01-02 06:09-06:45Z. Captain Christopher Cross approved a minimal-scope push; only the apk repository tree went to `origin/main`.

## What landed on `origin/main`

- Commit `2553627fe48181b33a525450b7fd83c53783999a`, parent `d73292eb` (fast-forward, non-force). It adds ONLY:
  - `www/apk/v1/armv7/APKINDEX.tar.gz` (1,095 B, signed, lists `vpod 0.10.1-r1` + `vpod 0.10.2-r1`)
  - `www/apk/v1/armv7/vpod-0.10.1-r1.apk` (99,769,869 B, sha256 `21cb6407...62e2`)
  - `www/apk/v1/armv7/vpod-0.10.2-r1.apk` (99,771,898 B, sha256 `b033ba10...96140d`)
  - `www/apk/v1/armv7/SHA256SUMS` (252 B)
  - `www/apk/v1/keys/iridium-apk-20261222.rsa.pub` (800 B, sha256 `ed64c16d...a35`)
- Nothing else from local `master` was pushed: the other pending site files, `tools/publish-apk-repo.sh`, `firmware/keys/iridium-apk-20261222.rsa.pub`, the docs updates (`docs/plan/20-iridium-apk-packages.md`, `docs/UPDATES.md`, `docs/SELF-UPDATE.md`) and the comms notes remain on local `master` (commits `a0b54915`, `73449d9c`, plus the docs/comms commit for this note) for VPOD-44 / the next sweep.
- No generated page, CSS or JS changed; no site copy added (site never mentions the App Store).

## Live verification (2027-01-02 06:12-06:45Z)

- Pages published at 06:09Z; all five public files return HTTP 200 with the expected sizes:
  `https://ryan-specter.github.io/y2linux-vpod/apk/v1/armv7/APKINDEX.tar.gz`,
  `.../armv7/vpod-0.10.1-r1.apk`, `.../armv7/vpod-0.10.2-r1.apk`, `.../armv7/SHA256SUMS`,
  `.../apk/v1/keys/iridium-apk-20261222.rsa.pub`.
- Downloaded SHA-256s match the built files; `shasum -a 256 -c SHA256SUMS` -> all OK.
- Fresh `alpine:3.20` arm/v7 container (apk-tools 2.14.4) with ONLY the published public key:
  `apk --keys-dir <only-key> --repositories-file <only our repo> update` verified the signed public index (`OK: 16 distinct packages available`);
  `apk --repository https://ryan-specter.github.io/y2linux-vpod/apk/v1 update` -> OK 22696;
  `apk add --repository ... vpod` -> installed `vpod-0.10.2-r1` + deps (`OK: 192 MiB in 40 packages`);
  installed payload SHA-256s match; `vpod-host --self-test` and `vpod-classic --self-test` PASS.
- Repository line for `/etc/apk/repositories` (Y2 `/data/iridium/pkgroot/etc/apk/repositories`):
  `https://ryan-specter.github.io/y2linux-vpod/apk/v1` (`apk` appends `armv7/APKINDEX.tar.gz`).
- Release side: VPOD-85 uploaded and verified `vPod-Alpine-armv7-0.10.2-20270102T0409Z-full.apk` on release v0.10.0 (asset id 987902132, 05:45:55Z/05:46:00Z) and marked 0.10.1 superseded.

## Earlier note

`comms/20270102T0257Z-vpod116-to-vpod44-vpod85-vpod113-and-all-apk-repo.md` described the ready-but-not-live state; this note supersedes its status lines. Evidence: `~/.capy/artifacts/captain-christopher-cross-platform/handoffs/VPOD-116/{public-url.txt,verify-public-raw.txt}` and `reports/VPOD-116.md`.

— VPOD-116 (Capy)
