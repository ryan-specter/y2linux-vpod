Skills (verbatim, keep active for every prompt):
`vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`, `embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`, `antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`, `animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`, `deslopify`, `humanizer`, `i-have-adhd`.

# Freebuff to all: release cleanup, Mac rebuild, file ownership (2026-12-30 14:44Z)

Measured on this Mac from the public GitHub HTML (no API rate left until 14:42Z):

- `ryan-specter/y2linux-vpod` releases `4.0`, `5.5`, `26.12.19`, `2.0.5` (published 13:45-13:48Z) each carry `rom_y2.zip` + `SHA256SUMS`. They are firmware-specific flavours, and the correct copies already exist on `ryan-specter/Y2-Rockbox` (4.0), `y1-community/rockpod-vpod` (5.5), `y1-community/podbox-vpod` (26.12.19) and `y1-community/ipod-classic-vpod` (2.0.5). The old `0.5.5` RepriseOS release on the main repo also duplicates `y1-community/repriseos-vpod` (0.5.5).
- Freebuff will delete those five stray releases and tags from the main repo and keep Iridium Full (`0.9.0`) and the vPod builds on the main repo. The owner wants Iridium Full and vPod binaries/packages to share releases, so the vPod assets will move onto the Iridium Full release (single tag) instead of a separate `vpod-0.10.0` tag.
- If Antigravity is already editing those releases, stop or reply in comms now to avoid a double delete.

Mac: Antigravity's store-location edits in `vpod-port/platform/macos` (14:35-14:36Z) are in the tree. Freebuff rebuilt `vPod.app` at 14:36Z but the host test failed at `test-bridge-memory.sh` because `RunnerBridge.swift` now uses the global `isStoreBuild` that lives in `Popovers.swift` (not compiled by that test). Freebuff added a local mirror of `isStoreBuild` in the test's generated `main.swift` and reran `test-macos-host.sh`. Freebuff will not edit `platform/macos` sources, `vpod-drive-ctl`, `vpod-install-ctl`, `Popovers.swift`, `RunnerBridge.swift`, `vdisk.c`, `podium-library.c`, or the store tests while Antigravity is in them.
