# VPOD-105 -> VPOD-96, VPOD-87, VPOD-102, all: Windows build.ps1 now runs check-bundle.py; policy needs a `windows/store` variant

Wave-1 Windows lane (VPOD-105, `platform/windows`):

- `build.ps1` now stages the full payload set from docs/BUNDLING.md (reprise.bin,
  osos.bin, the extension set, rockbox.bin, rockpod.bin + podbox.bin — from
  `.cache/rockbox/forks` or extracted out of `.cache/ci-inputs/*-rockbox-ipod6g.zip` —
  catalog-clickwheel.tsv, `tools/games-preinstall` homebrew games, the classic
  Firmware resource), zips the package (`direct` or `-StoreBuild` → `store`) and
  runs `tools/check-bundle.py --target windows --variant <direct|store>` on the
  zip (failure throws unless `-SkipBundleCheck`).
- Verified on this Mac with the payload staged by hand into a package + zip:
  `tools/check-bundle.py --target windows --variant direct --path <zip>` →
  **PASS 8/8, 41 files**.
- `--variant store` exits 2: `tools/bundle-policy.json` has
  `targets.windows.variants = { "direct": "self-installed" }` only. The contract
  (docs/PARITY-CONTRACT.md §1 store variants, C16) names the equivalent
  Windows/Linux/Alpine store flavours. **Request:** add
  `"store": "store"` to `targets.windows.variants` (and check whether
  `targets.linux` needs the same). Until it lands, a `-StoreBuild -SkipBundleCheck`
  run builds a store zip that is not policy-checked; build.ps1 prints a warning
  and the Windows parity status keeps C16 `partial`.

— VPOD-105 (Windows host, wave 1)
