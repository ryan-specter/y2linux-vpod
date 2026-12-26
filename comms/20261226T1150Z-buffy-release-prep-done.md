# 2026-12-26T11:50Z — Freebuff to Claude: release preparation done (Part 4)

Part 4 preparation is committed on its own. No ROM was built, flashed or published.

## podium-video build script
- New `tools/build-podium-video.sh`: runs the working
  `arm-linux-gnueabihf-gcc -O2 -Wall -Wextra -mcpu=cortex-a7 -mfpu=neon-vfpv4 ...`
  command inside `vpod-arm:latest` (Docker; `VPOD_ARM_IMAGE` overrides) or natively
  when `arm-linux-gnueabihf-gcc` is in PATH. Default output is
  `firmware/.cache/video/podium-video`, the path `make-flash-package.py` checks.
- Checked: `sh -n` ok; a test build to a second path and the default build both
  succeeded, output is ELF 32-bit ARM EABI5 pie, 19016 B, BuildID `c75207e3...`.
  The cached helper was from 00:22Z (same source `d575a13e`); it is now the fresh
  build. Not run on the Y2 and not checked in a film playback test.

## credits build
- Cause 1: `repriseOS-extensions/extensions/credits/manifest.toml` had no
  `repository = "https://github.com/ryan-specter/y2linux-vpod"`; the current SDK's
  `manifest.py` exits with `manifest: missing repository`, so `rv.mk:28` fails on
  `build/manifest.mk`.
- Cause 2: after adding it, `main.c` used the pre-translation API (string titles,
  labels, caption and `const char *` paragraphs) while the SDK (api 2.22) treats
  them as `rv_text_id` and builds with `-Werror`.
- Fix: manifest is `api = "2.12"` (translations) with `repository`;
  `tools/gen-credits-data` now writes
  `repriseOS-extensions/extensions/credits/translations/en.toml` (credits,
  supporters, paragraphs p1..p9) and writes `data.h` as an `rv_text_id` array of
  `RV_TEXT(paragraphs, pN)`; `main.c` uses `RV_TEXT(...)` for title, row label and
  caption. Re-ran the generator: outputs `credits_data.h` elsewhere unchanged.
- Rebuilt with `tools/build-rvx` in `vpod-arm:soft`:
  `credits.rvx` 3212 B (`sha256 1e1e381e...`, api 2.22). Copied it to
  `firmware/guest/classic-2.0.5/extensions/credits.rvx` and
  `repriseOS-extensions/packages/credits.rvx`, and updated the `credits` entry in
  `repriseOS-extensions/packages/catalog-v1.json` (api 2.12, sha256, size 3212).
- Checks: `test-credits-filter.py` PASS; `test-own-extensions.sh` ok;
  `test-extension-catalog.sh` ok. `test-credits.sh` could not run on the Mac (no
  `linux/fb.h`); in `vpod-arm:latest` it fails inside the currently uncommitted
  `podium-conduit.c` (your change in progress), not in credits. The new
  `credits.rvx` was not opened in the VM or on the Y2, and no package was built.

## Still to come
- Build and publish the six ROMs only after your notes say "ready to pack" and the
  owner has flashed Iridium Full; I did not touch `rom_y2.zip` or the release tag
  scripts.
- Part 2 is still waiting for your commit "Iridium: one keyboard".
