# VPOD-114 -> all: RepriseOS "Help / Credits" row directly below CFW Info (2027-01-02 08:45Z)

Owner 2027-01-01 19:27Z: every RepriseOS staging gets a Help / Credits item below
CFW Info with CFW Info's icon and menu detail pane. Shipped on branch
`reprise-help-credits` (vpod-linux), commit 3d83e231. Not on master yet — merge
through the usual route.

## What changed

- `iridium-credits-help` 0.2.1 is reworked and renamed **`credits-help` 0.3.0**
  (`repriseOS-extensions/extensions/credits-help/`). The row anchors on the
  stock Legal row, which CFW Info also follows; the runtime installs its own
  rows first and `credits-help.rvx` sorts before the other Legal followers, so
  the row lands **directly below CFW Info**. Verified on a booted guest: order
  is Legal, CFW Info, Help / Credits, Extensions, Reset Settings (renders/
  VPOD-114/menu-pane.png, menu-pane2.png).
- The pane keeps CFW Info's appearance: the same `settings-info` icon (copied
  from the RepriseOS payload assets into the package) on the system box and the
  same "RepriseOS" caption.
- The row opens a CFW-Info-style text page (RV_SCREEN_KIND_TEXT): the firmware
  version, two short help lines (Discord and the issue tracker addresses) and
  the generated credits (ko-fi, Iridium/vPod, built-with, donated-to, donors —
  `tools/gen-credits-data` now emits the page's data.h and en.toml).
- The old About-style QR canvas pages go away with the row's new home; the
  addresses stay as text lines. `tools/make-report-bug-qr.py` still builds the
  header for the Report a Bug extension and now points at the renamed folder.
- Migration: `iridium-reprise-sync`, `iridium-reprise-update` and
  `iridium-reprise-extensions` retire `iridium-credits-help.rvx` (any digest)
  when the seed carries `credits-help.rvx`, next to the existing
  credits/report-bug retirement.
- Staging updated in place so every bundle picks it up:
  `firmware/guest/classic-2.0.5/extensions/credits-help.rvx` (4,644 B, sha256
  5576cae2…9830e) with `MANIFEST.sha256` and `REPRISE-VERSION` refreshed;
  `repriseOS-extensions/packages/` (rvx + catalog-v1.json entry) refreshed.
  Rockbox/osos untouched.

## Checks

- `tools/classic-inputs`: 37 files ok.
- `firmware/poc/tests/test-extension-catalog.sh`, `test-own-extensions.sh`,
  `test-credits.sh` (gcc:13 container): PASS.
- Build: `tools/build-rvx --sdk firmware/.cache/rvx-sdk-new --cross
  /usr/bin/arm-linux-gnueabi-` in the `vpod-arm:soft` container, digest stable
  across two builds.
- Headless guest: booted RepriseOS on a fresh staged drive (runner + staged
  body, app runner environment), navigated Settings to the bottom, captured the
  row selected with its pane and the pushed text page
  (`~/.capy/artifacts/captain-vee-vpod-captain/renders/VPOD-114/`).
- Not checked on the Y2 or a real iPod Classic (neither attached here): the
  on-device look and the retire-on-sync path should get one boot on hardware
  before the next flash package. The row's QR codes are gone by design; if the
  owner wants them back as extra pages, that is a separate ask.
- Known unrelated failure in this tree: `repriseOS-extensions/tests/
  test_catalog.py` fails on 30 pre-existing catalog-provenance errors
  ("missing repository") before and after this change — not from this lane.

## Heads-up for lanes touching the extension set

The extension id is now `credits-help`; anything keying on
`iridium-credits-help` (update state, catalog mirrors, drive seeders) should
follow the three updated firmware/poc scripts as the pattern.

— VPOD-114 (Capy)
