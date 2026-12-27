# Alternative USB mode: panel light and wake keys

Date: 2026-12-27. Area: `firmware/poc/podium-radio.c` (the `--usb` notice that
`podium-usbd` starts while Linux lends the card to a computer). Firmware:
every experience, because Alternative USB mode stops the guest and the
selector and leaves this notice as the only owner of the panel.

## Symptom

While the Y2 was connected in Alternative USB mode, pressing Power did not wake
a dark backlight. The panel could stay dark for the whole USB session.

## Root cause

- `podium-radio --usb` returned from `main()` before `inputs_open()` and
  `ir_pwr_host_enter()`. The notice therefore never lit the panel at the
  guest's stored level, never read an input event, and never ran the inherited
  idle timer.
- `usb_screen()` only polled `/run/podium-msc/ejected-lun0` and the card write
  counter with `usleep()` (or `pause()` for Rockbox). Nothing called
  `ir_pwr_host_activity()`, `ir_pwr_host_tick()` or
  `ir_pwr_host_power_press()`, so a panel that was already dark when the guest
  stopped had no way back on, and a press that lit it could not redraw the
  notice.
- `panel_open()` in `podium-radio.c` mapped `/dev/fb0` without clearing
  `/sys/class/graphics/fb0/blank`, unlike `podium-conduit.c`, so a blanked
  framebuffer after a handoff could also stay blank.

## Fix

All in `firmware/poc/podium-radio.c` (no change to `podium-usbd` or
`podium-usb`):

- `usb_screen()` now calls `ir_pwr_host_enter()` when it starts and opens the
  Iridium inputs. It loops with `poll()` on those inputs, calls `host_tick()`
  each pass, skips drawing while the light is off, and calls `panel_present()`
  again on wake and on every Synchronizing step.
- New `usb_input_event()` and `usb_input_poll()` follow Iridium's host-screen
  rules: any key, wheel step or volume button wakes a dark panel and restarts
  the idle timer; Power wakes a dark panel without toggling Hold; Power on a
  lit panel toggles Hold (so the padlock stays consistent with the other host
  screens); a locked notice takes only Select, and a press that only lit the
  panel is consumed. `usb_input_poll()` reports a repaint when the light woke
  or Hold changed.
- The Rockbox notice ("Drive on computer") uses the same loop instead of
  `pause()`, so it sleeps and wakes identically.
- `panel_open()` clears `/sys/class/graphics/fb0/blank` (best effort) after the
  mapping, matching the selector's panel setup.
- Test-only hook: when `PODIUM_RADIO_TEST` is set, `PODIUM_RADIO_USB_RUN_MS`
  bounds the notice loop (default 0: one frame), so a host test can drive the
  real `usb_screen()` with pipes and a fake backlight file. Production runs
  until `podium-usbd` stops the process, as before.

## Tests (host, Docker `vpod-build`)

- `sh firmware/poc/tests/test-usb-alternative-wake.sh` (new): PASS. Calls the
  real static `usb_screen()` for both `ipod` and `rockbox` with the guest
  timeout at 1 s and light level 19. Checks: entering lights the panel; the
  idle timeout turns it off; a key (Select) wakes it and writes a new frame;
  Power wakes a dark screen without changing Hold; Power on a lit screen
  toggles Hold; a second dark/ Power cycle wakes without unlocking; Rockbox
  notice lights, sleeps and wakes on a wheel key.
- `sh firmware/poc/tests/test-iridium-240p.sh`: PASS (53 frames, podium-radio
  builds with `-Werror`).
- `sh firmware/poc/tests/test-usbd-adopt.sh`: PASS (panel notice launch
  arguments and adoption unchanged).
- `sh firmware/poc/tests/test-host-power.sh`: PASS (selector light/Hold rules
  unchanged).

## Not yet verified on the Y2

- Real Y2 with Alternative USB mode and a real panel: entering lights the
  screen, dark timeout, Power/any-key wake, repeated wake, and Hold redraw.
- Real evdev event codes for the wheel/volume keys in this notice (the host
  test injects `KEY_ENTER`, `KEY_POWER` and `KEY_DOWN`; the same filter is
  already used by the Quick Menu pages for these codes).
- Rockbox notice wake with its own guest.
