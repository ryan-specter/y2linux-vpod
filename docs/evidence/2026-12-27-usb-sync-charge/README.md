# USB Sync or Charge prompt inside the guest, 2026-12-27

Owner request: when a computer is connected and Alternative USB mode is the
preferred mode, the running guest asks Charge or Sync with the same option-bar
screen the host shows at the selector; a Rockbox plugin is a bonus with
Connect in place of Sync.

Later on 2026-12-28 the extension (version 0.2.0) also draws the guest
disk-mode pages (Connected, Synchronizing, OK to Disconnect) while Linux lends
the card to the computer; see
[`../2026-12-27-usb-guest-ui/README.md`](../2026-12-27-usb-guest-ui/README.md).

## The screen it matches

`usb_cable_ask()` in `firmware/poc/podium-conduit.c` draws the host prompt:
title `USB`, text `Charge only, or sync this iPod with the computer?`, buttons
`Charge` (first, lit) and `Sync` in the OSOS-style option bar
(`ir_dialog_at()`, sliding highlight pill). The RepriseOS extension uses the
SDK's `RV_SCREEN_DIALOG`, which is the stock EU Volume Limit dialog and option
bar, with the same title, question, button order and initial button.

## What was added

- **RepriseOS extension `usb-sync-charge`** (`firmware/rvx/usb-sync-charge/`):
  an always-loaded module. One second after load (through the SDK's
  `setting_changed(RV_SETTING_KEY_ALL)` hook on the UI task) it starts a
  one-second timer that calls bridge operation 49 (`usb-cable-state`). When
  `ask=1` and `pref=linux` and no answer is present, it tells the host the
  dialog is on screen (`shown`, operation 50) and pushes the stock dialog.
  Charge (first button) sends `charge`; Sync sends `sync`; closing the dialog
  with Menu answers `charge`, like the host's first button. When the cable
  leaves (`ask=0`), the timer closes the dialog.
  Translations: `translations/en.toml` (`usb`, `question`, `charge`, `sync`).
  Built with RVX SDK 2.21.0 (`repriseos-rvx-sdk-2.21.0`) using the ARMv5
  soft-float cross compiler (see build result below). The packed copy is
  `firmware/guest/classic-2.0.5/extensions/usb-sync-charge.rvx`.
- **Bridge and control surface**:
  - `firmware/runner/classic.c`: operations 49 (`usb-cable-state`) and 50
    (`usb-cable-answer`) pass to `podium-radio-ctl`.
  - `firmware/poc/podium-radio-ctl`: new verbs `usb-cable-state` (prints `ask`,
    `pref`, `answer` lines, with `PODIUM_USB_CABLE_ASK`, `..._ANSWER`,
    `..._SHOWN`, `PODIUM_USB_PREF_FILE` overrides for tests) and
    `usb-cable-answer` (`shown` writes the marker, `charge` and `sync` write
    the answer atomically, anything else fails).
  - `repriseOS-extensions/extensions/shared/radio.h` and
    `firmware/rockbox-plugins/rb_radio.h`: operation constants 49 and 50.
  - `docs/IRIDIUM-REPRISE-BRIDGE.md`: rows for operations 49 and 50.
- **Host marker and packaging**:
  - `tools/make-firmware-disk.py` and `firmware/poc/iridium-reprise-sync`
    add `usb-sync-charge` to the extensions that get the `.y2` host marker, so
    the extension only polls on a Y2.
    `firmware/poc/iridium-reprise-extensions` adds it to its host list too.
  - `tools/pack-own-extensions`: `usb-sync-charge` added to the own RepriseOS
    extensions and `usb_connect` to the Rockbox add-ons. Running the packer
    regenerated `repriseOS-extensions/packages/catalog-v1.json`,
    `.../packages/rockbox/catalog-v1.tsv`, `.../usb-sync-charge.rvx` and
    `.../rockbox/usb_connect.rock` (12 extensions, 9 Rockbox add-ons).
  - `firmware/install-vpod.py`: `usb_connect.rock` added to the native Rockbox
    add-ons installed into Rockbox folders.
- **Rockbox plugin `USB Connect`** (`firmware/rockbox-plugins/usb_connect.c`,
  `usb_model.c/h`, test `tests/test_usb_connect.c`): Plugins > Applications.
  Draws the same question in Rockbox's own LCD colours with two option
  buttons, `Charge` (first) and `Connect`; `Connect` sends the host word
  `sync`. Wheel/Previous and Next move between them, Select answers, Menu
  answers Charge. The screen polls operation 49 every half second while it
  is open, so opening it before connecting the cable shows the prompt when
  the ask arrives; if the host's fallback timer expires first (about five
  seconds after the plug-in edge), the host does the old behaviour (enters
  disk mode) and the plugin returns to its waiting screen. Rockbox has no
  mechanism to launch a plugin automatically on a cable event, so this
  plugin is opened by the owner, not auto-started.

## Host wiring (in tree 2026-12-27)

- `firmware/poc/podium-usbd`: adds `CABLE_SHOWN=/run/podium/usb-cable-shown`
  and marked `cable-ask` helpers. In Alternative USB mode a new plug-in (or
  Connect now) opens `/run/podium/usb-cable-ask` for a running guest that can
  show the prompt (RepriseOS `reprise` or Rockbox; other guests keep the old
  immediate disk-mode path). The guest keeps running while the question is
  pending; the prompt must report `shown` within the five-second grace, or the
  daemon falls back to the old disk mode. `sync` (Rockbox: Connect) enters
  disk mode; `charge` makes the port charge-only with `podium-usb charge on`
  and waits for the cable to leave, then restores a data port. A guest
  start/stop/mode change or cable-out clears the question; the selector's own
  Charge or Sync question is unchanged.
- `firmware/runner/s5l8702.c`: operations 49 and 50 are in `radio_cmd()`'s
  table as well as in `firmware/runner/classic.c`; `runner-y2` must be rebuilt
  for the guest prompt to answer. The parent added the two table rows on
  2026-12-27 and removed the stale `host-wiring.patch`; `podium-usbd` carries
  the expanded `cable-ask` block (`cable_clean`, `guest_can_ask`,
  `cable_ask_begin`, `cable_ask_action`).
- `firmware/guest/classic-2.0.5/MANIFEST.sha256` lists the new
  `extensions/usb-sync-charge.rvx`, and `test-y2-host.sh` covers its `.y2`
  host marker. `firmware/poc/iridium-install` writes the same marker when the
  extension is installed or updated through Get More.
- Tests: `sh firmware/poc/tests/test-usbd-guest-ask.sh` -> ok;
  `test-usb-cable-ask.sh`, `test-usbd-eject-stay.sh`, `test-usbd-guest.sh`,
  `test-usbd-vbus.sh`, `test-usbd-adopt.sh`, `test-usb.sh` and
  `test-y2-host.sh` -> ok; `tools/classic-inputs` -> 35 files ok;
  `test-own-extensions.sh` -> ok; the Rockbox `test_usb_connect` host test ->
  ok.

## Build and checks (host, no Y2)

- RVX build: `tools/build-rvx --sdk firmware/.cache/rvx-sdk/repriseos-rvx-sdk-2.21.0 --cross /usr/bin/arm-linux-gnueabi- firmware/rvx/usb-sync-charge`
  inside the `vpod-arm:soft` container (the host's x86_64 toolchain and the
  hard-float v7 cross compiler both failed the ARMv5 check; the soft-float
  `arm-linux-gnueabi` compiler passed): `usb-sync-charge.rvx main: text 2028,
  data 0, bss 28, 53 relocations, preload always, 6 imports from core`;
  `translations/en: 7 ids, 204 bytes of RAM`.
- Rockbox ARM build in `vpod-arm:soft`: `make build/usb_connect.rock` produces
  a 4028-byte `.rock`; the 28-byte header matches Rockbox 4.0 ipod6g (target
  71, plugin API 273, load address `0x0bdfc000`, `sizeof(plugin_api)` 0x66c).
- Rockbox host test: `make build/test_usb_connect && ./build/test_usb_connect`
  -> `test_usb_connect: ok` (state parsing, button order, answer words,
  operations 49/50 and the request text through `rb_radio_call`).
- Control-script test: `sh firmware/poc/tests/test-usb-cable-ask.sh` -> seven
  PASS lines, `test-usb-cable-ask: ok`, no stderr output.
- `cc -fsyntax-only -std=gnu11 -I firmware/runner firmware/runner/classic.c` ->
  exit 0.
- `tools/pack-own-extensions` -> `packed 12 extensions and 9 Rockbox add-ons`.

## Not checked

- No Y2 run: the guest dialog, the shown/answer handshake, and the host
  fallback have not been tried on the player. The screen look comes from the
  stock OSOS dialog template in the SDK, and the Rockbox layout has not been
  seen on a Rockbox screen.
- The full software build (`tools/build-poc.sh`, `runner-y2` rebuild) and a
  fresh flash package were not made in this pass.
- Docs and website copy now mention the RepriseOS prompt and the Rockbox `USB Connect` plugin, with progress rows marked "Not checked on the Y2 yet".
