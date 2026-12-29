# Y2 Radio: native OSOS Radio item presentation in On mode

- **What:** Reverse-engineered OSOS 2.0.5's own Radio item presentation and made
  FM mode On use it. `podium-radio-ctl` now keeps the emulated Radio Remote
  attached while mode is On, the tuner exists and a plug is in the 3.5 mm jack
  (`fm_mode_reconcile` on `fm-mode` and `fm-state`). `dock_jack()` falls back
  to `/run/podium/headphones` when `h2w` sysfs is absent so the runner sees the
  jack on Y2. `y2-radio` no longer shows its own row, pane or
  `indicator-radio` status asset in On mode; it keeps only the two tuner
  provider hooks and drives Apple's Radio screen. Alt keeps the extension row.
- **Native presentation found:** Main menu row table `0x08a815f0` (Radio title
  `0x0dad00de`, visibility byte `+0x10`), applied by `FUN_082851cc`
  (`0x082851cc`). Right pane `RadioIcon_Template` (`0x0dad079a`):
  `Radio_Icon_Image` (SORC `0x64d`, 146x110 at x=174,y=61), frequency text
  bound to `0x6280`/`0x6281` (white Helvetica x=226,y=202), and static
  `Radio_Signal_Indicator_Dark_Image` badge (SORC `0x64f`, 20x16 left of the
  text). Shared status bar image binding `0x6287` comes from
  `0x08110924` only while `TRadioCntlr+0x2c == 0`; `0x08111228` is standby
  (`+0x2c = 2`, provider power 0, property notifications).
- **Extension fix:** `menu_controller` is tracked from idle polls, and the
  pushed Radio controller is whichever top controller is not the menu under
  it, so a slow/early push cannot be mistaken for a screen exit (the earlier
  crash came from the fragile power-time capture). On exit/unplug the host
  tuner and relay stop, OSOS standby runs, and a short delayed standby plus
  `rv_ui_redraw` clears the shared status bar signal icon without another key.
  Row visibility changes call `FUN_082851cc` and redraw.
- **Live on Y2 (03:50–04:15Z, FM mode On, jack 1):**
  - Main menu shows one native Radio row and the native right pane (Radio
    picture, badge, white `87.5`); no top-bar radio symbol before use.
  - Opening Radio draws the native Radio screen (`87.5 MHz`), `powered 1`,
    `arecord` running. Play/Pause gives `powered 1 → 0 → 1`.
  - Menu exit: `powered 0`, `arecord` gone, and the signal icon is gone after
    about 2.2 s with no extra key press; no crash.
  - Simulated unplug while Radio is open (jack 1→0): relay off, `powered 0`,
    `arecord` gone, icon gone, screen stays on Radio. Replug restores the
    native row and idle pane.
  - Alt: one extension Radio row, no status indicator. Off: no Radio row and
    no symbol.
- **Checks:** `tools/classic-inputs`: 36 files ok. `test-present.sh` passed the
  FM broker/default-On sections; its last host-build step failed on this Mac
  because `linux/fb.h` is not installed (unrelated to this change).
- **Committed:** `45732603` ships the rebuilt seed RVX 0.4.0 (29216 B, md5
  `fa9beef3…`, sha256 `ea6bc258…`) in seed and package, with aligned
  `MANIFEST.sha256`, `REPRISE-VERSION` and `catalog-v1.json`.
- **Source WIP (not committed):** `repriseOS-extensions/extensions/y2-radio/main.c`,
  `manifest.toml`, assets, `firmware/poc/podium-radio-ctl`,
  `firmware/poc/tests/test-present.sh` and `firmware/runner/dock.c` hold
  another worker's uncommitted work; my hunks are in those files (native On
  mode, hook/menu/standby logic, `fm-mode` reconcile, jack fallback).
- **Not verified:** physical 3.5 mm unplug; crash report for the discarded
  build (7A0AEE36 was not found on the host).
- **Y2 state:** final RVX deployed on `/data/podium/own-extensions` and guest
  extension dir; mode on, jack file 1, `usb-present` restored to `computer`,
  `podium-usbd` restarted, `LOCK` released, temp files removed.
