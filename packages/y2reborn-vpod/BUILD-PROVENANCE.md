# Build provenance — this package copy

Built 2027-01-01 on Ryan's MacBook Air (macOS arm64, Docker). Host-built and
policy-checked; nothing here has run on Y2 hardware yet.

| Piece | Source | Check |
|---|---|---|
| `runner/runner-y2`, `tools/podium-library` | master `b558caba` (tree 2027-01-01 ~18:05Z; carries the frameout late-reader fix `2023f96a` (VPOD-95) and the VPOD-53 video parity + VPOD-54 wheel contract work the platform branches landed earlier today) | `tools/build-poc.sh` in `vpod-arm:latest` (Debian 12, `arm-linux-gnueabihf-gcc` 12.2.0, `-O3 -mcpu=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard`); `file` says ELF 32-bit ARM EABI5, statically linked, stripped |
| `vpod-y2reborn-launch`, `vpod-y2reborn-usb-hook`, `vpod-y2reborn-input` | `origin/platform/y2reborn-sdk` tip `041ae6f1` (VPOD-78 recipe pin rides on `349acb08`, the Freebuff sync that added the input mapper and the shared video parity) | `sh -n` clean; the branch self-tests run clean on the same sources (below) |
| `firmware/guest/classic-2.0.5/reprise.bin`, `osos.bin`, `extensions/*.rvx` (25) | the tree at `b558caba` (`firmware/guest/classic-2.0.5/`, MANIFEST.sha256 covers them) | tracked backup copies, same bytes the r16-era packages stage |
| `rockbox/rockbox.bin` | `firmware/.cache/rockbox/ipod6g/rockbox.bin` (Rockbox 4.0, iPod classic 6G) | the build the fetch tool pins |
| `rockbox/rockpod.bin` | `firmware/.cache/rockbox/forks/rockpod-6g/rockbox.bin` | built 2026-12-22 from the fork tree |
| `rockbox/podbox.bin` | `.rockbox/rockbox.ipod` extracted from `firmware/.cache/ci-inputs/podbox-rockbox-ipod6g.zip` | the zip's own published build |
| `games-reprise/*.zip` (7), `catalog-clickwheel.tsv` | `games/reprise/`, `firmware/poc/games/` at `b558caba` | the set the bundling policy requires |
| `icon.png` | `installer-main/src-tauri/icons/icon.icns` rendered to 256x256 PNG | 256 px, 38 KB (SDK limit 80-512 px, 256 KB) |
| `manifest.json`, `vpod-app` | written for this package per docs/plan/24-y2reborn-vpod-integration.md §2 (schema-1 gap table applied) | schema-1 fields only; `id: vpod`; `exec` inside the folder |

Checks run for this copy:

- `python3 tools/check-bundle.py --target y2reborn-sdk --variant direct --path <this package>` — PASS (see the report for the per-requirement counts; policy schema 3).
- `sh test-y2reborn-sdk.sh` and `sh test-y2reborn-wheel.sh` (branch tip copies) — PASS.
- `sh -n` on every shell file in `Apps/vpod/`; `vpod-app --print-env` smoke run in a fake root (no runner started).

Not verified (named honestly):

- Nothing ran on a Y2 or in a Y2Reborn/Y2Linux Beta 10 session: no player was
  touched (the player is never flashed, stopped or rebooted from a lane like
  this one).
- The frame presenter (see README "What is not in this package yet") is not
  built; a real app start ends at Reborn's own surface until the SDK lane's
  adapter lands.
- The full-access ask on install (whether a hand-installed non-store app gets
  it, or only home-role programs do) is plan 24 §8 open question 2 — it needs
  a player to settle.
