# OS X Tiger boot throbber and static ellipsis (2026-12-28)

Owner request: use the exact spinner from OS X Tiger's startup screens (in
white), and it was too big. Static screens keep a centred `...` where the
spinner would turn.

## Reference geometry

Measured from the 1024x768 OS X 10.4 Tiger startup screen in the Internet
Archive item `mac104-tiger` ("Tiger Startup.png"; a second copy is Wikimedia
Commons "Mac OS X startup screen.png"). The reference images are not committed
here.

- Apple logo: 84 x 102 px. Spinner: 28 x 28 px, centred at (511.5, 583.5).
- Spinner shape: twelve rounded radial capsules at 30-degree pitch, not tapered
  needles. Each capsule is roughly 3 px wide and 8-9 px long, with an open
  centre about 9 px across. The top capsule is brightest and the tail fades
  counter-clockwise around the wheel.
- Ratio to the logo: 28 / 102 = 0.275. The Iridium Apple logo is 64 x 72 px,
  so the target spinner size is 28 * 72 / 102 = 19.8 px.

## What changed

- `firmware/poc/iridium-boot-render.h`: `ir_boot_throbber()` now draws twelve
  white rounded radial capsules at 30-degree pitch in a 24 x 24 coverage box:
  radius 4.5..9 px with a 1.125 px round brush, 20.25 px across, 6.75 px open
  centre, centred at (160, 174). The head starts at the top and turns clockwise
  with `frame`; the tail fades counter-clockwise. 12 frames, fixed point.
- `ir_boot_ellipsis()` draws three clean white dots (1.5 px radius, 7 px pitch,
  17 px overall) centred at (160, 174) for one-shot screens that cannot
  animate.
- `firmware/poc/make-iridium-logo.py`: `ellipsis_480()` draws the same three
  dots at 480x360 (2.25 px radius, 10.5 px pitch) for the LOGO partition.
- `firmware/poc/tests/test-charge-boot.py`: checks the 320x240 spinner bounding
  box is 19-22 px and centred at (160, 174), that its centre is open, and that
  the static frame has three separate dots (16-19 px wide, 3-4 px high). It
  renders all 12 frames: the brightest-pixel composite must show a capsule
  axis at each of the 12 positions at 30-degree pitch (`-90 + 30*k` degrees,
  at least 3x the gap midpoint), and the bright head must sit at the top in
  frame 0 and 90 degrees clockwise in frame 3. It also checks the 480x360
  LOGO frame has three dots at centres 229.5, 240 and 250.5 (10.5 px pitch,
  26 px overall).

## Checks

- `python3 firmware/poc/tests/test-charge-boot.py` -- PASS (`test-charge-boot`).
- `docker run --rm -v "$PWD":/src -w /src vpod-build sh firmware/poc/tests/test-iridium-240p.sh`
  -- PASS (55 frames, 320x240 through shared scaler).
- `docker run --rm -v "$PWD":/src -w /src vpod-build sh firmware/poc/tests/test-emulator-ui.sh`
  -- PASS (`test-emulator-ui: ok`).
- `docker run --rm -v "$PWD":/src -w /src vpod-video-rig sh firmware/poc/tests/test-splash-boot.sh`
  -- PASS (`test-splash-boot: ok`).

## Previews

Host renders of `ir_boot_screen_loading_brand()` at 320x240 (2x nearest for
viewing): `apple0.png` and `apple3.png` (frames 0 and 3), `iridium0.png`;
`static.png` is `ir_boot_screen_static_brand()` (Apple logo plus `...`);
`apple0-zoom.png` is an 8x nearest crop of the spinner. These are host renders,
not Y2 panel captures.

Regenerate them from the repository:

```sh
/opt/homebrew/bin/python3.12 firmware/poc/tests/test-charge-boot.py
python3 - <<'PY'
from PIL import Image
ev = "docs/evidence/2026-12-28-boot-throbber/"
for src, name in [("/tmp/boot-apple-spin0.ppm", "apple0.png"),
                  ("/tmp/boot-apple-spin3.ppm", "apple3.png"),
                  ("/tmp/boot-full.ppm", "iridium0.png"),
                  ("/tmp/boot-static.ppm", "static.png")]:
    Image.open(src).resize((640, 480), Image.NEAREST).save(ev + name)
Image.open("/tmp/boot-apple-spin0.ppm").crop((144, 158, 176, 190)).resize((256, 256), Image.NEAREST).save(ev + "apple0-zoom.png")
PY
```

## Not verified on the Y2

The Y2 was held by another agent's USB verification while this pass ran, so the
spinner and `...` were not captured on the Y2 panel and the updated splash
binary was not deployed in this pass. Host renders and Colima checks pass.
