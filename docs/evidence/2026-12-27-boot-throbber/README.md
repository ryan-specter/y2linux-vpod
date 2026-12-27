# Boot and guest-start loading throbber (2026-12-27)

Owner request: startup messages and the post-boot emulator splash should be
logo plus a loading throbber, with text kept for errors. Guests start under a
regular Apple logo and the throbber; single-firmware packages identify their
firmware by the Apple logo, while Iridium Full keeps the Iridium wordmark.

## What changed

- `firmware/poc/iridium-boot-render.h`: added `ir_boot_throbber()` and
  `ir_boot_screen_loading_brand()` / `ir_boot_screen_loading()` that draw the
  sky, the Apple logo or Iridium wordmark, and the throbber with no text.
  Startup caption helpers and the "Powered by Y2Linux" tagline were removed.
- `firmware/poc/iridium-splash.c`: normal phases and maintenance phases draw
  the logo and the turning throbber; no phase caption is drawn. The daemon
  advances the throbber every 110 ms until the front end takes the display.
  `--failed` and the rescue token still draw the Classic error page
  (`iridium-error-render.h`), unchanged.
- `firmware/poc/podium-emulator.c`: guest start (including launching a guest
  from Iridium Full) draws the regular Apple logo with the throbber, or the
  package's own backdrop with the throbber, and turns it from the main loop
  while the guest has not presented its first frame. Error messages keep their
  text.
- `firmware/poc/podium-conduit.c`: boot shows the Apple logo for a
  single-firmware package and the Iridium wordmark for Iridium Full, each
  with the throbber and no caption; guest launch always shows the Apple logo
  with the throbber.
- **27 December 2026, second pass:** the owner asked for the white segmented
  OS X Tiger/Leopard and iPod classic style loading spinner in place of the
  first 12-dot ring, still centred where the old caption sat. `ir_boot_throbber()`
  now draws twelve tapered white segments on a ring with a fading tail, 12
  frames (one twelfth of a turn each 110 ms), antialiased with integer fixed
  point. It is the same spinner on the Apple logo screens and on the Iridium
  wordmark screen of Iridium Full. One-shot screens that cannot animate
  (`iridium-splash --fb-once`, the conduit's synchronous card checks) keep the
  logo with a centred "..." (`ir_boot_screen_static_brand()`) and never draw a
  frozen spinner.
- Tests updated for the new screens: `test-splash-boot.sh`,
  `test-charge-boot.py`, `test-emulator-ui.c`, `test-iridium-240p.sh`.

## Checks (host / bench)

- `python3 firmware/poc/tests/test-charge-boot.py`: PASS (`PASS test-charge-boot`).
- `docker run --rm -v "$PWD":/src -w /src vpod-build sh
  firmware/poc/tests/test-emulator-ui.sh`: PASS (`test-emulator-ui: ok`).
- `docker run --rm -v "$PWD":/src -w /src vpod-video-rig:latest sh
  firmware/poc/tests/test-splash-boot.sh`: PASS (`test-splash-boot: ok`).
  `vpod-build` has no DRM headers, so this test reports SKIP there.
- `docker run --rm -v "$PWD":/src -w /src vpod-build sh
  firmware/poc/tests/test-iridium-240p.sh`: PASS (`53 frames, 320x240 through
  shared scaler`).

## Rendered previews

`apple0.png`, `apple3.png` and `iridium0.png` are host renders of
`ir_boot_screen_loading_brand()` at 320x240 (2x nearest-neighbour for viewing),
not camera frames. They show the regular Classic Apple logo with the white
segmented spinner at frames 0 and 3, and the Iridium wordmark with the same
spinner at frame 0. They were re-rendered on 27 December 2026 for the
segmented spinner.

`firmware/poc/iridium-splash` and `firmware/poc/iridium-splash-full` are
ignored build artifacts. Both were rebuilt with the repository ARM flags
(`-DIR_BOOT_APPLE=0` for Full); their strings now contain no `Starting`
caption, `Powered by Y2Linux` tagline, or maintenance caption, and the error
page strings remain. `docs/MODES.md`, `docs/UPDATES.md` and
`docs/EXPERIENCES.md` were updated for the logo + throbber startup screen.

## Not verified on the Y2

- No device flash or live capture was done in this pass. The animation rate,
  the look of the throbber on the panel and the conduit phase between the
  splash daemon handoff and the emulator's first painted frame were not seen
  on a Y2. The conduit startup screen itself is drawn once before the emulator
  starts animating; a long card preparation there still looks static.
