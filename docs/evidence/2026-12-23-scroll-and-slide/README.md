# Scroll bar (finger-only) and page slide (measured in emulator)

Date: 2026-12-23
Target: `firmware/guest/classic-2.0.5/osos.bin` (Colima `runner-host.audiofix`, `PODIUM_GUID=000A2700137F2820`, `PODIUM_USB_CABLE=0`).

## 1. Page-slide measurement (`slide-frames/frame-0028..0050.ppm`)

Measured column-by-column pixel shifts across the 160 px split-list region (`x = 0..159`, `y = 25..225`) while pushing Main Menu -> Extras and popping Extras -> Main Menu:

| Step | PUSH #1 (`frame-0028..0035`) | POP #1 (`frame-0037..0043`) | PUSH #2 (`frame-0044..0050`) | `quad-out` `N=8` model (`160 * (1 - (1 - i/8)^2)`) |
|---|---:|---:|---:|---:|
| 0 | `0 px` | `0 px` | `0 px` | `0 px` |
| 1 | `38 px` (90.1%) | `38 px` (86.4%) | `37 px` (94.6%) | `38 px` |
| 2 | `71 px` (93.7%) | *(skipped under load)* | *(skipped under load)* | `70 px` |
| 3 | `98 px` (91.9%) | `98 px` (80.1%) | `97 px` (92.0%) | `98 px` |
| 4 | `121 px` (89.3%) | `121 px` (70.6%) | `120 px` (89.6%) | `120 px` |
| 5 | `149 px` (66.1%) | `138 px` (52.9%) | `138 px` (80.3%) | `138 px` |
| 6 | `154 px` (35.8%) | `158 px` | `154 px` (35.8%) | `150 px` |
| 7 | `160 px` (100.0%) | `160 px` (100.0%) | `160 px` (100.0%) | `158 px` |
| 8 | — | — | — | `160 px` |

Total fit error of `quad-out` (`N=8`): **7 px** across all 8 points (≤ 1 px error on steps 0–4).
During list push/pop, the right preview pane stayed essentially still (`pane_diff <= 1.2%`), and the title bar stayed fixed above `y = 20`.

Contact strip: `push-frames-28-35.png`.

Note on duration: the Colima emulator ran at ~0.9 fps host time (`frames.json`), so wall-clock duration on a real iPod Classic is `not tested on real hardware`. Default `IR_SLIDE_MS` is `250` ms across `IR_SLIDE_FRAMES = 8` (~30 Hz).

## 2. Finger-only scroll bar & slide API (`firmware/poc/iridium-list.h`)

- Bitmaps extracted by `make-iridium-osos-art.py` (Piece 2):
  - Light: `System_Scrollbar{Top,Center,Bottom}_Image` (`6x10`, `6x8`, `6x9`)
  - Dark: `repriseos-main/themes/dark/system-scrollbar-{top,center,bottom}.png`
- API (backward-compatible; no wheel decoding code touched):
  - `ir_wheel_finger_set(int down)` / `ir_wheel_finger_get(void)` (default `0`, hidden at rest).
  - `ir_list_scrollbar_finger(c, list_w, first, n, finger_on_wheel)` draws the 6 px 3-part OSOS scrollbar at `x = list_w - 7` **only when `finger_on_wheel != 0 && n > IR_LIST_ROWS`**.
  - `ir_list_scrollbar(c, list_w, first, n)` delegates to `ir_list_scrollbar_finger(..., ir_wheel_finger_get())`.
  - `ir_slide_ease_q16(elapsed_ms, duration_ms)` implements quadratic ease-out in Q16 fixed-point.
  - `ir_slide_composite(dst, from_px, to_px, slide_w, push, progress_q16)` slides rows `y >= IR_LIST_TOP` in `[0, slide_w)` leaving title bar and right pane untouched.

## 3. Caller hookup for Freebuff's `.c` files (not edited here)

1. In `podium-conduit.c` / `podium-radio.c` / `iridium-youtube.c` input handling (read-only mirror of finger contact from `podium-emulator.c:2507`'s `wheel_touch` / evdev touch events):
   ```c
   ir_wheel_finger_set(finger_down);
   ```
2. On menu push (`push=1`) or pop (`push=0`):
   ```c
   /* render old screen into from_px and new screen into to_px, then: */
   for (int f = 1; f <= IR_SLIDE_FRAMES; f++) {
       int q = ir_slide_ease_q16(f * IR_SLIDE_MS / IR_SLIDE_FRAMES, IR_SLIDE_MS);
       ir_slide_composite(&c, from_px, to_px, slide_w, push, q);
       ui_present(p);
   }
   ```

## Verification

- `sh firmware/poc/tests/test-scroll-slide.sh` inside Docker `uitest`
- `sh firmware/poc/tests/test-iridium-240p.sh` inside Docker `uitest`
- `cc -Wall -Wextra -Werror` on `podium-radio.c` and `iridium-youtube.c` inside `uitest`

## 4. `podium-conduit.c` integration and host timing (2026-12-23)

- Wired `ir_wheel_finger_set()` into `conduit_wheel_poll()` (via `iridium-wheel-pad.h` idle-gated 4/16/250 ms cadence, plus `BTN_TOUCH` and 600 ms evdev key fallback when the pad is absent) and replaced `wheel_pad_restore_normal()` with `conduit_wheel_start()` / `conduit_wheel_stop()` in `selector()`, `run_radio_page()`, and `main()`.
- Factored `menu_draw()` out of `menu_render()` and wired `menu_slide()` (`ir_slide_ease_q16()` + `ir_slide_composite()`, `IR_SLIDE_FRAMES=8`, `IR_SLIDE_MS=250`) into `selector()` on `ROW_OPEN` (push) and `go_back` (pop), skipping `SCREEN_HELP`.
- Unified General copy: `"Time Zone"` -> `"Set in your vPod"`.
- Measured inside Docker `uitest` (`x86_64`/host VM, `IRIDIUM_NO_SLIDE_DELAY=1`, `p.fd=-1`, **not** Y2 hardware):

| Transition | `upscale=1` | `upscale=0` |
|---|---:|---:|
| split 160 px push | `1507 us/frame` (`1.51 ms/frame`) | `151 us/frame` (`0.15 ms/frame`) |
| full 320 px push | `1156 us/frame` (`1.16 ms/frame`) | `190 us/frame` (`0.19 ms/frame`) |
| full 320 px pop | `553 us/frame` (`0.55 ms/frame`) | `140 us/frame` (`0.14 ms/frame`) |

- Verification (Docker `uitest`):
  - `sh firmware/poc/tests/test-conduit-scroll-slide.sh` -> `test-conduit-scroll-slide: ok`
  - `sh firmware/poc/tests/test-screen-lock.sh` -> `test-screen-lock: ok`
  - `sh firmware/poc/tests/test-scroll-slide.sh` -> `test-scroll-slide: ok`
  - `sh firmware/poc/tests/test-iridium-240p.sh` -> `test-iridium-240p: PASS (34 frames, 320x240 through shared scaler)`

## Not verified

- Y2 hardware frame rate and capacitive-touch wheel timing (`not measured on Y2` — Y2 unreachable at `192.168.1.90`).
- Paired real iPod Classic wall-clock slide duration (`not tested on real hardware`).
