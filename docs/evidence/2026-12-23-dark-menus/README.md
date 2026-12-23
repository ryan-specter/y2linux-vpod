# Dark menus: replace light bitmaps on dark pages

Date: 2026-12-23
Checked with: `RENDER_OUT=/tmp/ir-{before,after} sh firmware/poc/tests/test-iridium-240p.sh` inside Docker `uitest`, plus `podium-radio` (`quick`, `wifi`, `bluetooth`, `wifi-setup`) and `iridium-youtube` rendered with `IRIDIUM_THEME=dark`.

## Light pictures found on dark pages and replacements

| Element | Before (light asset on dark page) | After (dark-set asset) | Files changed |
|---|---|---|---|
| Title bar | `StatusBarWhite_Background_Image` multiplied by 22% | `repriseos-main/themes/dark/status-bar-background.png` (`IR_OSOS_TITLE_DARK`, 320x20) | `make-iridium-osos-art.py`, `iridium-osos.h`, `iridium-list.h` |
| Battery gauge (levels 0..22) | `StatusBarWhite_Battery_Image_0..22` ad-hoc tinted (`(c+40)*0.8`) | `repriseos-main/themes/dark/status-bar-battery-0..22.png` (`IR_OSOS_BATT_DARK_LEVELS`) | `make-iridium-osos-art.py`, `iridium-osos.h` |
| Battery Bolt / Plug marks | `StatusBarWhite_Battery_Image_{Charge,Plug}` drawn over dark gauge | `StatusBarBlack_Battery_Image_{Charge,Plug}` from `osos.bin` (`IR_OSOS_BATT_DARK_{CHARGE,PLUG}`) | `make-iridium-osos-art.py`, `iridium-osos.h` |
| Right-pane sky backdrop | `Background_LightBlue_Image` multiplied by 26% | `repriseos-main/themes/dark/background-dark-image.png` (`IR_OSOS_PANE_DARK`, 11x25 grid) | `make-iridium-osos-art.py`, `iridium-osos.h` |
| Dialog bar (confirm / onboarding / erase) | `Lozenge_{Left,Middle,Right}_White_Image` (glaring white pill on `#181818`) | `System_Overlay_{Left,Middle,Right}_Image` dark glossy 3-slice (`ir_dialog`) | `iridium-sky.h` |
| Dialog choice well / active thumb | `OptionBar_White_{Well,Thumb}_*` | `OptionBar_Black_{Well,Thumb}_*` via `ir_osos_option_themed(..., dark)` (kept `ir_osos_option()` compatible) | `iridium-osos.h`, `iridium-sky.h` |
| Search magnifier row tile | `Media_SearchProxy_Image` (bright white/blue square) | `repriseos-main/themes/dark/media-search-proxy.png` (`IR_OSOS_SEARCH_DARK`, 55x55) | `make-iridium-osos-art.py`, `iridium-entry.h` |
| List scrollbar assets extracted | Flat procedural alpha rectangle (drawn in Piece 3) | Extracted Light `System_Scrollbar{Top,Center,Bottom}_Image` and Dark `repriseos-main/themes/dark/system-scrollbar-{top,center,bottom}.png` | `make-iridium-osos-art.py` |

## Before / After captures

- `before-conduit-home.png` / `after-conduit-home.png`
- `before-conduit-confirm.png` / `after-conduit-confirm.png`
- `before-conduit-onboarding.png` / `after-conduit-onboarding.png`
- `before-conduit-erase.png` / `after-conduit-erase.png`
- `before-conduit-general.png` / `after-conduit-general.png`
- `before-youtube-search.png` / `after-youtube-search.png`
- `before-quick-menu.png` / `after-quick-menu.png`
- `before-panel-vnc.png` / `after-panel-vnc.png`

## Verification

- `PYTHONPATH=repriseOS-extensions/themes /opt/homebrew/bin/python3.12 firmware/poc/make-iridium-osos-art.py`: generated `iridium-osos-art.h` (854,049 B) and `iridium-sky-art.h` (1,197,982 B).
- `test-iridium-240p: PASS (33 frames, 320x240 through shared scaler)` inside Docker `uitest`.
- `podium-radio.c` and `iridium-youtube.c` compiled cleanly with `-Wall -Wextra -Werror`.
- All 8 before/after pairs visually inspected: no white lozenge halo on dark dialogs, no bright search magnifier square on dark Search, real dark status bar & battery gauge.

## Not verified / still open

- Live Y2 deploy & camera capture (Freebuff owns the player until 03:30Z).
- Paired real iPod Classic capture (`not tested on real hardware`).
- Minor pre-existing dark-mode item outside our headers: `ir_osos_titlebar`/`ir_title_bar` clips `bar_w` slightly at the far right edge of the battery icon in `conduit-general.png` / `conduit-home.png` (pre-existing 1 px dark stub on both light and dark, worth fixing in the screen-walk pass). Also `ir_entry_screen` uses `System_Input_Field_*` (white text box) inside the glossy black overlay, matching the iPod's own Search tray.
