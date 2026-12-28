# Guest disk-mode screens in Alternative USB mode, 2026-12-27 (2026-12-28)

Goal: while Linux lends the card to a computer in Alternative USB mode and the
RepriseOS guest stays on screen, the guest shows the iPod classic's own
disk-mode pages in place of its menu: **Connected**, **Synchronizing** (with
the turning sync arrows) and **OK to Disconnect** (with the disconnect plug and
the bottom bar), in Light and Dark looks. Before this, the
`usb-sync-charge` extension only showed the Charge/Sync dialog (bridge
operations 49 and 50, see
[`../2026-12-27-usb-sync-charge/README.md`](../2026-12-27-usb-sync-charge/README.md)).

Built and host-checked only. **No Y2 run was made in this lane**; the canvas
was not drawn by a real RepriseOS guest here.

## What changed

- **`firmware/rvx/usb-sync-charge/main.c`** (version 0.2.0):
  - One timer (`poll_state`, 1 s) reads bridge operation 49
    (`usb-cable-state`): `ask`, `pref`, `answer`, `phase`, `progress` and the
    new `battery` line.
  - The Charge/Sync dialog works as before. While `phase` is `connected`,
    `syncing` or `ejecting`, the extension pushes the canvas screen
    `usb-disk` (titled `iPod`, `.canvas.background = RV_BACKGROUND_ABOUT`, so
    the core paints the stock OSOS background: the blue-grey sky in Light and
    the Classic dark background in Dark) and draws the page: disc + plug icon
    and `Connected` / `Eject before disconnecting.`; disc + turning arrows and
    `Synchronizing` / `Do not disconnect.`; disc + disconnect plug and
    `OK to Disconnect` with the three-piece bottom bar filled to the host
    battery percent. When the phase returns to idle (cable out or the guest
    stops) the canvas is popped and the dialog logic runs again.
  - The arrows advance every 120 ms on a separate timer (`rv_ui_invalidate`,
    the same cadence as the host notice), only while synchronizing. Keys and
    wheel on the canvas are consumed; a held Menu is the core's own system
    gesture.
  - The stock artwork is loaded with `rv_asset_load` when the canvas opens and
    freed in `.closed` (about 92 KB of heap only while the page is up). A push
    token keeps a newer canvas's assets when an older one finishes closing.
  - No division or modulo in the module: this freestanding build links libgcc's
    `_dvmd_lnx.o` (and its `raise`) for any division, so the bar width uses
    fixed point (`BAR_W * pct * 41 >> 12`) and centring uses `>> 1`.
- **`firmware/rvx/usb-sync-charge/assets/make_assets.py`** (new) and the
  assets it writes: byte-for-byte stock BMaps from
  `firmware/guest/classic-2.0.5/osos.bin` (checksums checked against
  `repriseOS-extensions/themes/rvt`'s OSOS 2.0.5 catalog):
  - `disk-disc.bin` — `DiskModeImage_SyncIcon` 112x112 indexed16.
  - `disk-connected.bin` — `DiskModeImage_ConnectedIcon` 113x113 indexed8.
  - `disk-disconnect.bin` — `DiskModeImage_DisconnectIcon` 112x112 indexed8.
  - `disk-arrows.bin` — nine turning-arrow frames (`SyncArrow1, 5, ..., 33`,
    76x76 mask4, 3,676 bytes each joined; the host notice uses the same nine).
  - `disk-bar-empty-left/fill/right.bin` — `DiskModeImage_Progress_Empty_*`
    (8x12 indexed8, 1x12 indexed8, 8x12 bgra8888) and
    `disk-bar-empty-*-dark.bin` with black (#000000) changed to #6e6e6e and
    alpha kept, as the Classic dark theme recolours them.
  - `disk-bar-full-left/fill/right.bin` — `DiskModeImage_Progress_Full_*`
    (7x12, 1x12, 7x12 bgra8888).
- **`firmware/rvx/usb-sync-charge/manifest.toml`**: 13 `[[asset]]` data
  entries, `preload = "never"` (compressed in the rvx, loaded on request).
- **`firmware/rvx/usb-sync-charge/translations/en.toml`**: adds `ipod`,
  `connected`, `eject_before_disconnecting`, `synchronizing`,
  `do_not_disconnect`, `ok_to_disconnect` (the stock OSOS 2.0.5 words). Older
  translations fall back to English.
- **`firmware/poc/podium-radio-ctl`**: `usb-cable-state` prints a sixth line
  `battery<TAB>percent` from the host gauge `/run/y2/power.json` (or
  `PODIUM_POWER_JSON`), clamped 0..100, `-1` when missing or unreadable. The
  Rockbox `USB Connect` parser and the dialog code only look up named lines,
  so the extra line does not change them.
- **`firmware/poc/tests/test-usb-cable-ask.sh`**: expects the battery line and
  checks 42 %, clamping of 150 to 100, and `-1` for a junk file.
- **`docs/IRIDIUM-REPRISE-BRIDGE.md`**: operation 49 row and text now list
  `phase`, `progress` and `battery` and where they come from.
- Built extension copied to `firmware/guest/classic-2.0.5/extensions/usb-sync-charge.rvx`
  and `repriseOS-extensions/packages/usb-sync-charge.rvx` (same 33,472-byte
  file, sha256 `5dba7022fce5a1de42da30f6f13147c79d73d58904ec8fbdeede0871c9e573e6`).
  `tools/pack-own-extensions` and `MANIFEST.sha256` are left to the parent.

## Geometry (canvas is 320x220 under the 20 px stock title bar)

Measured on the stock frames in
[`../2026-12-15-sync-charged/`](../2026-12-15-sync-charged/README.md)
(`y2-connected.png`, `y2-synchronizing.png`, `y2-ok-to-disconnect.png`) and
the dark `Synchronizing` frame
[`../2026-12-20-usb-y2-live/def_mount_fb.png`](../2026-12-20-usb-y2-live/README.md),
then moved under the title bar (subtract 20 from screen y):

| Item | Canvas position |
|---|---|
| Disc bitmap (112x112, centred on screen (160, 100)) | (104, 24) |
| Connected plug / disconnect plug (centred on the disc) | (104, 24) |
| Sync arrows (76x76, centred on the disc) | (122, 42) |
| Heading (`RV_FONT_LARGE`, white, ascent 14) baseline | y 167 |
| Detail (`RV_FONT_TEXT`, 0xFFF0F0F0, ascent 10) baseline | y 186 |
| Bottom bar (200x12, caps 8 / 8 empty, 7 / 7 full) | (60, 187) |

The heading and detail baselines match `IR_STATUS_BASE` (187) and
`IR_STATUS_BASE + 19` (206) in `firmware/poc/iridium-sky.h`; the bar matches
the stock OK to Disconnect frame at screen (60, 207), 200x12, rather than the
host notice's (61, 205) 197x12. The empty bar uses the dark assets when
`rv_gfx_color(RV_COLOR_BACKGROUND)` has luminance below 128 (Classic dark sets
the canvas roles through the Appearance extension; stock Light leaves the
core's white palette). The bar fills to `battery` percent as the host
`ir_sky_disk()` does.

## Build and checks

RVX build, in Docker `vpod-arm:soft`:

```
tools/build-rvx --sdk firmware/.cache/rvx-sdk/repriseos-rvx-sdk-2.21.0 \
    --cross /usr/bin/arm-linux-gnueabi- firmware/rvx/usb-sync-charge
```

Result: `usb-sync-charge.rvx main: text 3856, data 0, bss 112, 88 relocations,
preload always, 22 imports from core`; 13 data assets (94,849 bytes decoded,
lz stored), translations/en 13 ids, 372 bytes of RAM; rvx 33,472 bytes.

In Docker `vpod-build` (all PASS):

- `sh firmware/poc/tests/test-usb-cable-ask.sh` (including the battery checks)
- `sh firmware/poc/tests/test-usbd-guest-ask.sh`
- `sh firmware/poc/tests/test-usbd-guest.sh`
- `sh firmware/poc/tests/test-usbd-vbus.sh`
- `sh firmware/poc/tests/test-usbd-adopt.sh`
- `sh firmware/poc/tests/test-usb.sh`
- `sh firmware/poc/tests/test-y2-host.sh`
- `sh firmware/poc/tests/test-usbd-usb-host.sh`
- `cc -fsyntax-only -std=gnu11 -I firmware/runner firmware/runner/classic.c`

Assets: `PYTHONPATH=repriseOS-extensions/themes
/opt/homebrew/bin/python3.12 firmware/rvx/usb-sync-charge/assets/make_assets.py`
rewrote every `assets/disk-*.bin` from `osos.bin`, all checksums good.

## Host previews (not device captures)

`render_preview.py` composes the extension's assets at the coordinates above
on the stock background and title bar:

| Preview | What it shows |
|---|---|
| `preview-connected.png` | Light Connected (plug icon, heading, detail) |
| `preview-synchronizing.png` | Light Synchronizing (arrow frame 0) |
| `preview-ejecting.png` | Light OK to Disconnect, bar at 31 % (as in the stock capture) |
| `preview-connected-dark.png` | Dark Connected |
| `preview-synchronizing-dark.png` | Dark Synchronizing |
| `preview-ejecting-dark.png` | Dark OK to Disconnect, #6e6e6e empty groove |

Run `python3 docs/evidence/2026-12-27-usb-guest-ui/render_preview.py` on macOS
(system Python 3.9 with Pillow). Text uses the system Helvetica at the
measured sizes, not the firmware's own faces; the title bar is drawn by the
core on the device. The previews are for position comparison against the
stock frames, not proof of the on-device pixels.

## Not checked

- **No Y2 or emulator run.** The canvas drawing, font baseline (the ascent
  values 14 and 10 are assumed from the host's measured Helvetica faces and
  may be 1 px off through the core's fonts), asset loading from the rvx,
  arrow animation, dark-look detection, push/pop timing and key consumption
  have not been seen on a RepriseOS guest.
- The `battery` line has not been read on a Y2: `podium-radio-ctl` was tested
  on the host with a temp `PODIUM_POWER_JSON` only.
- The extension's new data assets are not PNG bitmaps, so they are not in the
  theme asset catalog (`repriseOS-extensions/themes/rvt/data/extensions.json`)
  and a theme cannot replace them; only the empty bar follows Dark/Light.
- `tools/pack-own-extensions` and `MANIFEST.sha256` were regenerated by the
  parent on 28 December 2026 (`catalog-v1.json` now lists 0.2.0, 33,472 bytes,
  sha256 `5dba7022...`; `tools/classic-inputs` passes, 35 files).
