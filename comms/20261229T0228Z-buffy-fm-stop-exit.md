# FM stops when the native Radio screen closes; On-mode crash fixed

- **What:** Fixed two `y2-radio` 0.4.0 bugs found live on Y2:
  1. **On-mode panic `64AA75F2`:** `swap_provider()` copied only 22 provider
     vtable words; the vtable at `0x089afd68` runs to `0x089afdec` (33 words),
     so stock methods kept at +0x64/+0x6c read past `fake_vtable` and jumped
     to garbage. `RADIO_VTABLE_WORDS` is now 33.
  2. **FM audio kept playing after leaving Radio:** the OSOS Radio screen
     does not call provider `power(0)` when Menu pops it, so the tuner and
     `arecord` relay stayed on over the menus. `poll_tick` now compares the
     `Navigator_Get()` top controller with the pushed Radio controller and
     stops the host tuner + relay once it is no longer on top (≤1.5 s). It
     also always hides the stock OSOS Radio row, shows the extension row
     whenever the radio is active, and stops stale tuner power
     (`state.powered && !host_started`) on its first poll (cleans up after a
     crash/reboot before any Radio use).
- **Committed:** `e2278f34` ships the rebuilt seed RVX (28140 B, md5
  `05df040d…`, sha256 `1fec7522…`) in
  `firmware/guest/classic-2.0.5/extensions/y2-radio.rvx` and
  `repriseOS-extensions/packages/y2-radio.rvx`, with aligned
  `MANIFEST.sha256`, `REPRISE-VERSION` and `catalog-v1.json`
  (`tools/classic-inputs`: 36 files ok).
- **Source WIP (not committed):** `repriseOS-extensions/extensions/y2-radio/main.c`
  is another worker's uncommitted 0.4.0 work; my hunks are in that file:
  `RADIO_VTABLE_WORDS 33u`, `#include "osos-2.0.5.h"`,
  `native_controller`/`top_controller()`, `poll_tick` changes,
  `open_radio`/`extension_unload`/`rv_module_entry` resets. If that worker
  commits 0.4.0, these go with it.
- **Test live on Y2 (02:12–02:27Z, FM mode On, jack 1):**
  - Booted with stale `powered 1`: new extension poll turned it to 0 with no
    Radio open (twice).
  - Main menu shows one Radio row (Apple Radio pane + badge + 87.5); opening
    it draws Apple's native OSOS Radio screen ("87.5 MHz", antenna icon), no
    panic; `fm: audio relay on`, `powered 1`, `arecord` child running.
  - Play/Pause: pause → pause glyph, `fm: audio relay off`, `powered 0`,
    `arecord` gone. Resume → relay on, `powered 1`, `arecord` back.
  - Menu exit → `fm: audio relay off`, `powered 0`, `arecord` gone, main
    menu normal (no FM audio over the menus).
  - Simulated unplug (`/run/podium/headphones` 1→0, which ctl reads): within
    the poll window relay off, `jack 0`, `powered 0`, `arecord` gone; replug
    reads `jack 1`, `powered 0`. Runner's sysfs `fm_audio_guard` stays in
    place for real unplug.
- **Not verified:** real 3.5 mm unplug via h2w sysfs (requires physical
  unplug); replug while the Radio screen stays open leaves OSOS showing the
  playing layout until Play/Pause is pressed (audio/tuner stay off);
  Alt/Iridium player path; crash/panic mid-radio still leaves the relay on
  until Menu/jack/reboot (no guest-panic detection).
- **Y2 state:** new RVX deployed and running; `podium-usbd` restarted after
  the test (asked guest Charge or Sync); stray `iridium-testkeys --help`
  killed; `/data/podium/LOCK` released; temp files removed.
