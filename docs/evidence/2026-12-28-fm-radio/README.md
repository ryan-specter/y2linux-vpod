# FM radio packaging, Rockbox add-on and Y2 status (28 December 2026)

Lane: fm-package. Machine: MacBook Air, Colima Docker, Y2 at `192.168.1.168`
over Wi-Fi SSH (key `~/.ssh/y2_ed25519`).

## What this lane did

- Rebuilt and verified the RepriseOS **Y2 Radio** extension with the RVX SDK
  2.21.0 and Debian's ARMv5 compiler in Colima (`vpod-arm:soft`):

  ```sh
  docker run --rm -v "$PWD":/src -w /src vpod-arm:soft sh -c \
    'tools/build-rvx --sdk /src/firmware/.cache/rvx-sdk/repriseos-rvx-sdk-2.21.0 \
     --cross /usr/bin/arm-linux-gnueabi- \
     /src/repriseOS-extensions/extensions/y2-radio'
  ```

  The original `da118fcd` source reproduces 11,832 B, SHA-256
  `3ff8f37ac42ed49bf45c13f6441e41c19039b9108c8ff2a03a4b3ed49c118101`.
  Its manifest addresses (`0x089899f8` and `0x089afd88`, `8c`, `a8`, `b4`,
  `b8`) are the correct OSOS 2.0.5 Radio vtable slots.

- Found the source/package mismatch behind the "corrected vtable" round:
  commit `5fafc9c6...` had been packed with `0x0898a1f8` / `0x089b0568`
  addresses, and `d6772fcc` copied those wrong slots into the source. The
  `fm-radio-live` check (`comms/20261228T1343Z-fm-radio-live-vtable-correction.md`)
  showed those addresses belong to a different table; the 5faf build falls
  back to `fm-open` instead of opening Apple's Radio screen. The working-tree
  fix restores the original addresses and pushes the native screen through
  `rv_controller_push(ctx->controller, controller)` (`rv_media.h`, the same
  path cover-grid and album-artists use). It builds in `vpod-arm:soft` to
  11,828 B, SHA-256
  `571f3b3168002364475465de6d50e1d4ae56aae71043c846941c803b5fd62504`.
  **Do not ship `5fafc9c6...`; the seed/own package must carry the new hash
  once `fm-radio-live` commits it.**

- Rebuilt all Rockbox plug-ins in `vpod-arm` (`make -B -C
  firmware/rockbox-plugins rocks verify`). All ten `.rock` headers match
  Rockbox 4.0 `ipod6g` API 273. `fm_radio.rock` is 8,276 B, SHA-256
  `c282f2181d426d742ffa75c9d2616d2661e658a04df360b2b911eec626b307ad`.
  The packed copy in `repriseOS-extensions/packages/rockbox/fm_radio.rock`,
  its catalog line, and the add-on count (nine) are consistent.

- Packed the own catalog with `python3 tools/pack-own-extensions` (12 RVX,
  one Linux payload, 9 Rockbox add-ons) and checked every package SHA-256 and
  size in `catalog-v1.json` and `rockbox/catalog-v1.tsv`.

- Committed the remaining FM docs/site changes (`6d1e67ad`): extension
  packaging docs, own-package README, Rockbox plugin README, developer site
  page and regenerated `www/developers/index.html`. The wrong source commit
  `d6772fcc` is superseded by the working-tree fix described above.

## Checks run

Colima (Docker):

| Check | Result |
| --- | --- |
| `make -C firmware/rockbox-plugins clean && make test` (`gcc:13`) | PASS; `test_fm_radio: ok (70 checks)`, all nine other plug-in tests pass |
| `make -C firmware/rockbox-plugins rocks verify` (`vpod-arm`) | PASS; 10 rocks, ABI 273 / `0x66c`, `fm_radio.rock` c282f218 |
| Y2 Radio host state tests (`test_fm_state`, `test_radio_state`) | PASS |
| `firmware/poc/tests/test-own-extensions.sh` | PASS |
| `firmware/poc/tests/test-extension-catalog.sh` | PASS (needs `curl`; run in `gcc:13`, `vpod-build` has no curl) |
| `firmware/poc/tests/test-iridium-install.sh` | PASS |
| `firmware/poc/tests/test-get-more-menu.sh` | PASS |
| `firmware/poc/tests/test-onboarding-offline.sh` | PASS |
| `firmware/poc/tests/test-y2-host.sh` | PASS (includes `y2-radio` in host extension lists) |
| `tools/classic-inputs` | 35 files ok |
| `python3 tools/site/gen.py && tools/site-check` | 31 pages, 21 menu links each |
| own catalog hash/size audit (12 RVX, linux payload, 9 rocks) | 0 bad |

Mac host: `make -C firmware/rockbox-plugins test` also passed (same 70 FM
checks) before the clean Colima run.

## Y2 live status (honest)

- `fm-mode` is `alt`, the 3.5 mm jack has a plug (`jack=1`), and the tuner is
  available (`podium-radio-ctl fm-state`: `available=1`, `powered=0`,
  `khz=87500`).
- With the **wrong 5faf build** installed on the Y2 (`13:40-13:45Z`), the
  **Radio** row appears in the RepriseOS main menu (`y2-main-menu-radio-row-1340.png`),
  but selecting it opens the fallback "FM Radio / Switch to Alt mode?" prompt
  (`y2-radio-fallback-alt-prompt-1345.png`) instead of Apple's native Radio
  screen. That fallback is the expected result of the wrong vtable addresses
  and confirms those addresses must not ship.
- The Y2 still had the old 5faf RVX at 13:48Z (`/data/podium/guest/classic/extensions/y2-radio.rvx`).
  The new `571f3b31...` RVX has not yet been installed/verified live; the Y2
  lock (`fm-buffy native-radio verify 1798464648`, then the USB restore) was
  held throughout this lane. Direct live proof of the native Radio screen,
  tuning/power host operations, macOS microphone capture of FM audio, and the
  Rockbox plugin GUI is **not yet captured** here. The `fm-radio-live` lane
  owns the corrected-vtable build/test handoff.

## Evidence files

- `y2-main-menu-radio-row-1340.png` — Y2 480x360 panel, RepriseOS main menu
  with **Radio** visible between Voice Memos and Settings (13:40Z, 5faf build).
- `y2-radio-fallback-alt-prompt-1345.png` — Y2 panel after choosing Radio on
  the wrong 5faf build: the previous fallback prompt ("Switch to Alt mode?").
- `pre-fix/` — earlier captures from this directory, kept for the record. They
  do **not** prove FM: `y2-mode-on.png` is blank, `y2-mode-on-panel.png`,
  `y2-after-menu.png`, `y2-after-restart2.png` show the USB **Connected**
  screen, `y2-live-now.png` shows **Charging**, and `cam-y2-mode-on.png` /
  `cam-y2-small.png` are Mac camera frames of the desk and keyboard, not the
  Y2.
- Newer Radio-row/fallback captures from the earlier attempt are in
  `docs/evidence/2026-12-28-y2-radio/` (`panel-menu-radio-selected*.png`,
  `panel-y2-radio-open.png`, `panel-y2-radio-active.png`).

## Gaps

- No live proof yet of Apple's native Radio GUI rendering or of its power,
  tune and seek controls calling host operations 51/52/53/56.
- No microphone recording of FM audio; the 3.5 mm plug is the FM antenna, but
  no station/audio test was run in this lane.
- No live screenshot of `fm_radio.rock` (Rockbox theme GUI) on a Rockbox
  flavour; host unit tests and ABI verification only.
- No real iPod Classic attached and no camera frame showing the Y2 panel
  (camera shows desk/keyboard).
