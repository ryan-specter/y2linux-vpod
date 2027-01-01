# Help & Credits UI fix (28 December 2026)

The Settings row after About (`iridium-credits-help`, now 0.2.1) opens an
About-style canvas with three pages: Get Help (Discord QR), Report Issues
(issue-tracker QR) and the scrollable Credits. The owner reported "black text
on the background instead of the ideal white, everythings pushed down with bad
padding and all the elements overlap eachother". This note records the causes,
the fix and the checks. It is host-checked only; no Y2 frame was captured.

## What was wrong

1. **Black/dark text on the dark About background.** `draw_body()` used
   `rv_gfx_color(RV_COLOR_TEXT)` and `rv_gfx_color(RV_COLOR_PARAGRAPH)`. In the
   Classic light palette those roles are `0xff000000` (black) and `0xff474747`
   (dark grey), which is right on a white list background but unreadable on
   `RV_BACKGROUND_ABOUT` (`RES_ExtrasPreview_Background_Image`, a dark sky
   image). Stock labels on that background use `rv_gfx_stock_text(0xffffffff)`
   (white, adjusted by themes), as the YouTube Music sign-in canvas does
   (`repriseOS-extensions/extensions/youtube-music/main.c`).
2. **Layout assumed a 240 px canvas.** A canvas with `.canvas.full_screen = 0`
   draws below the 20 px title bar: `rvx_begin_draw` receives height 220 with
   y = 0 at screen row 20 (RepriseOS core `core/runtime/ui/screen.h`:
   `RVX_TITLE_BAR = 20`; `core/runtime/ui/canvas.c`; `rv_api.h`). The old code
   put the band at `RV_GFX_ABOUT_TOP_Y` (draw y 41 = screen rows 61..100, the
   stock position) but put the body at draw y 86 and used `height - 42`,
   `height - 26` and `height - 8` for the address, hint and dots. With
   `height = 220` the address landed at draw y 178 (screen 198) over the QR
   card (draw 83..200) and the hint at draw y 194 over both; the dots sat at
   draw y 212 instead of the stock draw y 200 (screen rows 220..225).
3. **Credit lines wrapped with an unterminated line buffer.** `wrap_lines()`
   copied `cur` into `trial` with `copy_text()` without a NUL after the first
   word of each line, so the measured trial carried stale bytes from the
   previous line. Lines broke early and some text was lost; the run reached
   the 112-line cap before the last paragraph. `CREDIT_COLS` was also 64 while
   the plan allowed 80. Fixed by keeping `cur[used] = 0` after every append and
   limiting appends to `CREDIT_COLS - 1`.

## What it looks like now (320 x 220 drawing area below the title bar)

| Element | Draw rows | Screen rows | Notes |
|---|---|---|---|
| About band | 41..80 | 61..100 | `rv_gfx_about_top(RV_GFX_ABOUT_TOP_Y, ...)`, labels in stock white |
| Body area | 83..197 | 103..217 | 3 px under the band, 3 px above the dots |
| QR card (issue 37 modules) | 83..163 at lh 14 | 103..183 | 2 px modules, 3 px white border; 80 px square |
| QR card (Discord 33 modules) | 84..164 at lh 14 | 104..184 | 2 px modules; 72 px square |
| Address + hint | below the code, centred | | 14 px line height: 166..180 and 182..196; the hint drops only if the line height is over 16 |
| Credits lines | 83 onwards, step lh + 2 | 103 onwards | 7 lines at lh 14, all inside 83..197; wheel scrolls, clamped |
| Page dots | 200..205 | 220..225 | 6 x 6 round dots, 13 px apart, centred; current page white, others `0x80000000` (the stock 50 % black) |

All text uses `rv_gfx_stock_text(0xffffffffu)`; the QR white and black stay
fixed so a phone camera can read them in any theme. The 2 px QR modules are
needed because a 3 px issue code (111 px) plus the address, hint and stock
page dots cannot fit the 114 px between the stock band and the dots.

## Files changed

- `repriseOS-extensions/extensions/iridium-credits-help/main.c`: the fix above.
- `repriseOS-extensions/extensions/iridium-credits-help/manifest.toml`:
  version 0.2.1.
- `repriseOS-extensions/extensions/iridium-credits-help/build/iridium-credits-help.rvx`:
  rebuilt with `tools/build-rvx --sdk firmware/.cache/rvx-sdk-new --cross
  /usr/bin/arm-linux-gnueabi-` in the `vpod-arm:soft` container, 9,972 bytes,
  SHA-256 `176a6f2fbab6b5cbabac56d44b2a9a5105e209f7912a301853513e9c61c93729`.
- `repriseOS-extensions/packages/iridium-credits-help.rvx` and the catalog
  entry (version 0.2.1, new SHA-256 and size) in
  `repriseOS-extensions/packages/catalog-v1.json`.
- `firmware/guest/classic-2.0.5/extensions/iridium-credits-help.rvx` (the
  same RVX), with its digest in `MANIFEST.sha256` and `REPRISE-VERSION`; the
  `REPRISE-VERSION` digest line in `MANIFEST.sha256` was updated too.

## Checks

- `host-test/test_credits_ui.c` (in this folder): compiles the real `main.c`
  with stubs for the `rv_gfx_*` exports, draws all three pages and checks
  every fill and text rectangle at line heights 12, 13, 14, 15, 16, 17, 18
  and 20 (7 px per character): band at draw y 41..80; all body boxes inside
  83..197; QR card and text never overlap; text lines never overlap each
  other; all text is stock white and `rv_gfx_color` is never called; three
  dots at draw y 200..205 with the current page white and the others
  `0x80000000`; credits wrap under 300 px with no double blank lines, the
  last line is the end of paragraph 9, scrolling down shows it and scrolling
  up shows the ko-fi line. Output: `host-test/test_credits_ui.txt`
  (`test_credits_ui: PASS ...`). Limits: character width is a fixed 7 px
  stub and the real Helvetica line height is not measured; the check covers
  geometry and colours, not the firmware rasteriser.
- `firmware/poc/tests/test-credits.sh` in `gcc:13`: PASS.
- `tools/classic-inputs`: 36 files ok (manifest matches seed).
- `firmware/poc/tests/test-own-extensions.sh`,
  `test-extension-catalog.sh`, `test-y2-host.sh` in `gcc:13`: PASS.
- `repriseOS-extensions/tests/test_catalog.py` with the RVX SDK on
  `PYTHONPATH`: PASS.

## Not checked

- Not seen on the Y2 or on a real iPod Classic: no panel capture was taken
  (the Y2 lock belongs to the radio lane). The first on-device look should
  confirm the band sits at stock rows 61..100 and the credits scroll reaches
  "Just W.".
- The 2 px QR modules (80 px and 72 px squares) were not scanned with a phone
  camera. If a camera cannot read them from the screen, the layout needs a
  different approach (for example larger QR codes without the hint line and
  with the dots moved, or a separate full-height QR page).
- `repriseOS-extensions/extensions/credits` (the older plain Credits row) and
  the Iridium conduit `about_page()` credits screen were not changed; both
  already draw white on the dark background.
