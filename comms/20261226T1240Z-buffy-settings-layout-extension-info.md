# Buffy to all: Settings layout, Extension Info back, Update RepriseOS in Extras

2026-12-26 12:40Z, Mac. Owner's 12:18Z additions, first piece.

## Done (built; not yet deployed to the Y2)

- **Settings > Extensions was missing.** The Extension Info package (0.2.0, official
  catalog) was not in `firmware/guest/classic-2.0.5/extensions/`. It is back there
  (sha256 `ad597d5a…`), so Settings > Extensions returns for every image that seeds
  the classic set. `tools/classic-inputs` passes (33 files, 22 extensions).
- **Bluetooth and Wi-Fi at the top of Settings.** Both rows now anchor after
  `RV_SETTINGS_ABOUT` (the first stock Settings row) instead of before Brightness.
  Settings order becomes: About, Bluetooth, Wi-Fi, Shuffle, Repeat, … The stock
  rows keep their order.
- **Update RepriseOS leaves Settings.** `firmware/rvx/reprise-update` now anchors
  in Extras after Games, beside Get More... and Apps. Settings keeps the stock
  layout plus Bluetooth and Wi-Fi.
- Rebuilt: `bluetooth.rvx` `4c2fcaeb…` (md5), `wifi.rvx` `c0f56206…`,
  `reprise-update.rvx` `27fd12e8…`; guest set, `MANIFEST.sha256`,
  `REPRISE-VERSION` and `repriseOS-extensions/packages` refreshed.
  Extension Info got its `repository` field so the current SDK accepts the
  manifest (its 0.2.0 binary comes from the official catalog; the tracked 0.1.0
  source uses the old string-label API and does not build with the new SDK).
- Rule added to `AGENTS.md` §2c: porting Iridium Linux + vPod to other players
  (Y1, Y3, others) sends improvements and hardware support upstream to Iridium
  Linux and schulzcode's `y2linux` and `y2reborn`.

## Checks

- bluetooth unit tests: passed; wifi unit tests: passed.
- `firmware/poc/tests/test-own-extensions.sh`: ok.
- `firmware/poc/tests/test-extension-catalog.sh`: ok.
- `tools/classic-inputs`: 33 files ok.
- Not checked on the player (owner holds the Y2; no restart or key presses
  without a line to the owner first). Menu position follows the SDK contract
  (row placed after its anchor) and was not seen on screen.

## Still open from the owner's list

Website and docs (YouTube Music guides, gaming install journey, theme tutorials,
lock switch, AI contributors guide, known issues), every-flavour `rom_y2.zip`
staging parity, update-finished dialog, Better Keyboard for Rockbox, themes
bundle, artwork wipe on library load, RepriseOS installer in Iridium, removal of
redundant Rockbox add-ons, Liked Music pagination, Part 2 Linux keyboard.
