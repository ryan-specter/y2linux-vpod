# Iridium screen walk (Light & Dark, 320x240 through shared scaler)

Date: 2026-12-23
Reviewed: all rendered frames from `test-iridium-240p.sh` (Light, Dark, Full) plus Dark `podium-radio` (`quick`, `wifi`, `bluetooth`, `wifi-setup`) and `iridium-youtube` (`000`–`006`), inspected visually as a new owner.

## Summary of screens inspected

| Screen | Light | Dark | Finding |
|---|---|---|---|
| Home (`conduit-home`) | Good | Fixed in Piece 2 + Piece 5 | Real dark title bar, dark battery gauge, dark sky backdrop; fixed dark bolt/plug contrast (`0xE8E8E8` tint on `StatusBarBlack_Battery_Image_{Charge,Plug}` alpha mask). |
| Settings (`conduit-settings`) | Good | Good | Matches iPod Classic split list, chevron on selected row only. |
| General (`conduit-general`) | Minor copy | Minor copy | Copy inconsistency in Freebuff's `podium-conduit.c`: `Time Zone` says `"Set in vPod"`, while `Click` and `Brightness` say `"Set in your vPod"`. |
| Drive (`conduit-drive`) | Good | Good | Clean dark ground and header. |
| Confirm / Onboarding / Erase | Good | Fixed in Piece 2 | Replaced glaring white `Lozenge_*_White_Image` pill on `#181818` with `System_Overlay_*` dark glossy bar + `OptionBar_Black_*` buttons. |
| Text Entry (`conduit-entry`) | Good | Good | Uses iPod's glossy search tray (`System_Overlay`, `System_Input_Field`, `System_NormalButton`, `System_ActiveButton`). |
| YouTube Search (`youtube/002`) | Good | Fixed in Piece 2 | Replaced bright `Media_SearchProxy_Image` square with dark `media-search-proxy.png`. |
| YouTube Home (`youtube/000`) | Good | Good | Clean split menu and film-strip pane icon. |
| Quick Menu (`quick/000`) | Good | Fixed in Piece 3 | Scrollbar now uses real 3-part OSOS bitmap (Light/Dark) and hides unless a finger rests on the wheel (`ir_list_scrollbar_finger`). |
| Wi-Fi (`wifi/000`) | Good | Good | Clean dark menu and Wi-Fi icon tile. |
| Bluetooth (`bluetooth/001`) | Good | Good | Clean dark menu and Bluetooth icon tile. |
| Remote VNC (`panel-320/{light,dark}`) | Good | Good | Clean dark/light bar, theme ground, volume slider. |
| Boot Splash (`conduit-boot`) | Good | N/A | Authentic sky + Apple logo + white caption. |
| About / Versions / Update / Credits | Good | N/A | Authentic sky + black status bar + white battery + page dots. |
| Progress / Busy / SSH Login | Good | N/A | Authentic orange sync disc, turning arrows, white progress/facts layout. |
| Space (`conduit-space`) | Good | Minor | Uses `CapacityView_Detailed_Audio*` bar (light blue/white) on the dark sky, matching stock About capacity bar. |

## Minor fix made in this pass

- `firmware/poc/iridium-osos.h`: tinted the `StatusBarBlack_Battery_Image_{Charge,Plug}` alpha masks to `0xE8E8E8` when `dark != 0` inside `ir_osos_battery()`, because the raw `StatusBarBlack` bolt/plug glyphs are black (`0x000000`/`0x252525`) and nearly vanished on the dark battery bar. Evidence: `dark-home-bolt-fix.png`, `light-general-plug.png`.

## Caller-side follow-ups for Freebuff (`podium-conduit.c`, not edited here)

1. Unify General rows copy: `"Set in vPod"` (Time Zone) vs `"Set in your vPod"` (Click, Brightness).
2. Wire `ir_wheel_finger_set(finger_down)` from capacitive touch events so the OSOS 3-part scrollbar appears only while a finger rests on the wheel.
3. Wire `ir_slide_composite()` with `IR_SLIDE_FRAMES = 8`, `IR_SLIDE_MS = 250`, and `ir_slide_ease_q16()` on menu push/pop.
4. Implement `iridium-lock.h` using the verified RE spec in `docs/evidence/2026-12-23-screen-lock-re/README.md` (note: check `0x08275590..0x082755b0` quirk where initial confirm writes old `this+0x74` before copying new code).

## Open / not verified

- Paired real iPod Classic capture (`not tested on real hardware`).
- Live Y2 deployment and camera check of these header changes (Freebuff holds the player until 03:30Z).
- `ir_title_bar` 1 px faint dot right of the battery cap on scaled `conduit-home.png` comes from the source `StatusBarWhite/Black` 26x13 battery terminal nub pixels being slightly resampled by the 1.5× Catmull-Rom scaler (unscaled `panel-320/light.ppm` is clean).
