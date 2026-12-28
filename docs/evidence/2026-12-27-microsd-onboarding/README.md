# No-microSD onboarding screens (2026-12-27)

Host-rendered and host-tested. **Not yet seen on a Y2 panel.** The conduit
and 240p harness changes were integrated on 2026-12-27 (see the end of this
note).

## What was added

- `firmware/poc/iridium-onboarding-render.h`:
  - `ir_onboard_no_card_screen(px, w, h)` draws the iPod-style **Insert
    MicroSD** page at 320x240: the OSOS sky, black status bar titled `iPod`
    with the battery, the stock OSOS orange aqua disc (`IR_SKY_DISC`), an
    outlined microSD card in black (cut top-left corner, side notch, eight
    contact pads, 4x4 supersampled), the stock `UI_HEAD` white heading
    `Insert MicroSD` at the Synchronizing baseline and the `UI_SMALL` line
    `No card in your Y2.`.
  - `ir_onboard_please_wait_screen(px, w, h, frame)` draws the stock
    Synchronizing/working page with the orange disc and the OSOS turning sync
    arrows and the white heading `Please Wait`; `frame` advances the arrows
    (120 ms per count, `IR_ONBOARD_FRAME_MS`).
  - Both use only existing OSOS bitmaps/fonts (`iridium-sky.h`,
    `podium-ui-font.h`); there is no new asset file and no floating point.
- `firmware/poc/tests/test-microsd-onboarding.sh`: compiles a host renderer and
  checks the Insert page differs from the plain sky page, has white heading
  pixels and black glyph pixels inside the orange disc, that Please Wait
  animates between frames 0 and 1 and loops at frame 9, and that the two pages
  differ. `RENDER_OUT=DIR` keeps PPM frames.

## Renders

- `insert-microsd.png` - 320x240 Insert MicroSD page.
- `please-wait.png` - 320x240 Please Wait page (frame 0).

They were rendered by the test in Docker `vpod-build`:

```
docker run --rm -v "$PWD":/src -w /src \
  -e RENDER_OUT=/src/docs/evidence/2026-12-27-microsd-onboarding \
  vpod-build sh firmware/poc/tests/test-microsd-onboarding.sh
# test-microsd-onboarding: PASS
```

## Conduit integration (applied on 2026-12-27)

The steps below were applied to `firmware/poc/podium-conduit.c` on 2026-12-27:
the include is in the include block, `onboard_card_page()` sits above
`ask_for_card()`, `ask_for_card()` stays on the Insert MicroSD page until a
card appears and then shows six Please Wait frames, and `onboarding_run()`
draws Please Wait before deciding the next step.
`firmware/poc/tests/test-iridium-240p.sh` now dumps `conduit-insert-microsd`
and `conduit-please-wait`; that test passed (55 frames) and
`test-microsd-onboarding` passed.

1. Add `#include "iridium-onboarding-render.h"` after
   `#include "iridium-sky.h"` (around line 56).
2. Add a small render helper next to `busy_render()` (around line 2040):

```c
/* No-card onboarding page (wait=0 is Insert MicroSD; wait=1 is Please Wait). */
static void onboard_card_page(struct panel *p, int wait, int frame)
{
    struct ir_canvas c = ui_canvas();
    if (wait)
        ir_onboard_please_wait_screen(c.px, c.w, c.h, frame);
    else
        ir_onboard_no_card_screen(c.px, c.w, c.h);
    ir_pwr_host_activity();
    ui_present(p);
}
```

3. Replace `ask_for_card()` (lines 6068-6090) so no card means no way into the
   Iridium menu; Menu/Back no longer continues:

```c
static int ask_for_card(struct panel *p, struct inputs *in, const char *without)
{
    (void)without;
    for (;;) {
        onboard_card_page(p, 0, 0);
        int key = key_press(in, 250);
        if (card_profile_changed()) {
            char sd[32];
            int present = sd_block_name(sd, sizeof sd) != NULL;
            if (present) {
                /* Card detected: show Please Wait until the wizard reads it. */
                for (int f = 0; f < 6; f++) {
                    onboard_card_page(p, 1, f);
                    usleep(IR_ONBOARD_FRAME_MS * 1000);
                }
                return 1;
            }
        }
        if (key < 0 || stop_requested)
            return 0;
    }
}
```

4. In `onboarding_run()` (around line 6117, after `onboarding_offered = 1;`)
   draw Please Wait before `card-info`/profile detection, so a restart for
   card setup or a startup with an existing card shows the waiting page while
   the next step is decided:

```c
    onboard_card_page(p, 1, 0);
```

The existing callers of `ask_for_card()` (`card_make_ready()`,
`onboarding_run()` pending/missing branches) keep working unchanged: with a
card present the function returns 1 and onboarding continues; with no card it
stays on Insert MicroSD.

## Not done

- Not seen on a Y2 panel: the screens are host renders and 240p harness frames
  only so far.
- The full card path (Insert MicroSD, card detected, six Please Wait frames,
  then the card steps) has not been watched on a Y2.
