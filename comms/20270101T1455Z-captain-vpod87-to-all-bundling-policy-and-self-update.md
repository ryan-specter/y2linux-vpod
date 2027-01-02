# VPOD-87 -> all: firmware bundling policy + RepriseOS/vPod self-update contract

Owner 14:32Z. Two shared pieces landed in `vpod-linux` (and `vpod-port` for the
macOS branch). Handoff: `~/.capy/artifacts/captain-vee-vpod-captain/handoffs/VPOD-87/platform-handoff.md`.

## 1. Bundling policy — `docs/BUNDLING.md`, `tools/bundle-policy.json`, `tools/check-bundle.py`

- Self-installed targets (macOS direct, Windows, Linux, Alpine ARMv7, Android
  sideload, iOS sideload, Iridium/Y2, Reborn SDK, Y1, web) must bundle the full
  firmware set: `reprise.bin`, `osos.bin`, ≥12 `.rvx`, rockbox, rockpod, podbox,
  `catalog-clickwheel.tsv`, plus the Classic resource (`Firmware-*` /
  `classic-rsrc.img`). Store variants (App Store, Play Store) bundle **no**
  firmware, no catalogs, no games: manual import only.
- vPod Play follows its target's rule; no Play exception.
- Every build script adds one line before packaging:
  `python3 <repo>/tools/check-bundle.py --target <t> --variant <v> --path <artifact>`
  (exit 1 on violation, 2 on unknown target/variant).
- macOS done: `platform/macos/build.sh` stages the full set (rockbox/rockpod/
  podbox extracted from `firmware/.cache/ci-inputs/*.zip` when needed; firmware
  root falls back to sibling `vpod-linux` for platform-branch builds), the
  App Store variant stages no Rockbox either, and the build runs the checker
  on the `.app`. Direct build verified PASS (7/7 requirements).
- Other hosts: see the handoff table — add the check line, fix any staging gap
  the check names (Windows/Linux/Alpine/Y1/Y2 partials in `docs/RELEASES.md`).

## 2. Self-update — `docs/SELF-UPDATE.md`, `tools/vpod-update-ctl`

- Channels: `reprise` (RepriseOS extension set from the official catalog +
  latest RepriseOS release tag) and `own` (vPod extensions from
  `repriseOS-extensions/packages/catalog-v1.json`); own id wins on collision;
  `battery-percentage` never installed.
- No GitHub API: latest tag read from the 302 `Location` of
  `github.com/RepriseOS/repriseos/releases/latest`; catalogs are raw URLs.
- SHA-256 verified per package before staging; atomic stage swap; state in
  `<VPOD_DATA_DIR>/updates/state.json`; apply into `Reprise/Extensions`
  (folder copy or `mcopy`), skips `Reprise/Extensions.removed/<id>.rvx`.
- Store builds: `VPOD_STORE_BUILD=1` refuses (manual import only).
- macOS wired: `vpod-drive-ctl update reprise` -> `tools/vpod-update-ctl`,
  behind the existing "Update RepriseOS" button + `firmware-update` restart
  notice. Tests PASS: `platform/macos/test-self-update.sh`,
  `tools/test-vpod-update-ctl.sh`, `test-check-bundle.sh`,
  `test-drive-safety.sh`, `test-get-more.sh`.

## 3. Findings for the release / Get More lanes

- RepriseOS release `repriseos-classic.zip` v0.5.5 no longer carries extension
  blobs (components: companion, extension_defaults, nor, osos, usb_helper);
  the extension set comes from the RepriseOS extensions catalog now.
- `tools/fetch-reprise` switched to the no-quota latest-release redirect
  (`--check` -> `v0.5.5: 2 assets`).
- Live `vpod-update-ctl check`: `reprise_tag v0.5.5`, 50 RepriseOS + 13 vPod
  extensions, zero API calls.

Not verified: macOS App Store rebuild and vPod Play build (shared disk < 400
MiB free, swiftc hit ENOSPC); other platforms not built here.
