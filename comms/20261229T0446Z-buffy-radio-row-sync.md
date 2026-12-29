# Y2 Radio: keep the native Radio row and pane live

- **What:** Fixed the On-mode native OSOS Radio row going missing and the pane
  going stale when the jack or host state changes. `y2-radio` now sets the
  Main Menu row visibility and its parallel Music Menu row, applies the
  native ITEM visibility (`0x0827e3a8`) and live list entry (`0x08167f40`),
  refreshes the Main Menu view (`0x0817dde4` UI getter, view resource
  `0x0826c594`, view refresh `0x08265628`) and sends the native Radio frequency notification
  (`OSOS_RADIO_SET_FREQUENCY`, property `0x6281`) when the host frequency
  changes. It no longer relies on `SettingsModel_ToggleMainMenuItem`, which
  returns early before the Main Menu view exists and leaves the row table
  changed while the menu still omits the row.
- **Why:** Owner: the Radio row was missing on the Y2 even with the jack
  plugged in and FM mode On, and the row and pane did not follow jack or host
  state changes.
- **Live on Y2 (04:35–04:45Z, FM mode On, `usb-present=computer`, jack 1):**
  - Boot with FM On and jack 1: native Radio row appears in the Main Menu.
  - Unplug (`/run/podium/headphones` 1→0, `podium-radio-ctl fm-mode on`):
    native Radio row disappears without a key or wheel event; replug brings it
    back without a key or wheel event, in the original row order.
  - Select Radio: native Radio pane shows the Radio picture, badge and
    `91.3`. Host `fm-tune 101100`: pane frequency updates to `101.1` without
    a key event. `OSOS_RADIO_SET_FREQUENCY`/property `0x6281` drives the pane.
  - Unplug while Radio row is selected: row hides and selection resets to
    Music; replug shows the row again at Music selected.
  - Open Radio (`Cc`): native Radio screen shows `101.1 MHz`. Menu exit returns
    to the Main Menu with Radio selected, status-bar radio icon cleared, no
    crash.
- **Checks:** `tools/classic-inputs`: 36 files ok. Screenshots captured from
  Y2 `/dev/fb0` before/after each state change.
- **Committed:** `d2e01091` ships the rebuilt seed RVX (29428 B, md5
  `b30d8abf…`, sha256 `9bf092b7…`) in seed and package, with aligned
  `MANIFEST.sha256`, `REPRISE-VERSION` and `catalog-v1.json`.
- **Source WIP (not committed):** `repriseOS-extensions/extensions/y2-radio/main.c`
  still holds the other worker's uncommitted changes plus these hunks; only
  the seed/package RVX and hashes are committed.
- **Not verified:** physical 3.5 mm unplug; Alt/Off paths after this change
  (unchanged code paths; earlier verified in `45732603`).
