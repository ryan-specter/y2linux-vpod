# Backlight defaults, brightness and the lock button (2026-12-27)

Host audit and tests only. Not run on the Y2 in this pass.

## What the firmwares use

- **iPod classic / OSOS / RepriseOS:** default backlight timer is 10 seconds
  (Apple iPod classic User Guide: "The default is 10 seconds"; RepriseOS
  2.0.5 strings include 2, 5, 10, 15, 20 and 30 seconds plus Always On).
- **Rockbox (and forks):** default is 5 seconds
  (`firmware/backlight.c`: `backlight_timeout_normal = 5*HZ`); the setting
  allows 1 to 90 seconds (some builds 120 seconds) and On/Never.
- **Iridium's own screens** inherit the last guest timeout and brightness.
  With nothing stored, the host uses 10 seconds, never Always On.

## Found and fixed here

- `firmware/poc/iridium-power.h`:
  - Stored-timeout ceiling raised from 5 minutes to 1 hour
    (`IR_PWR_MAX_TIMEOUT_MS 3600000`) so Rockbox's longer settings are kept.
  - Learning is now a shared helper, `ir_pwr_timeout_learnable(ms)`
    (1 second to 1 hour), instead of a hardcoded 2..30 second window.
  - `ir_pwr_default_timeout_ms(rockbox)` gives 5 s for Rockbox and 10 s for
    iPod classic/OSOS/RepriseOS.
  - A small positive timeout in `ir_pwr_save_timeout_ms()` now rounds to at
    least 1 s, never to 0 (which means Never/Always On).
- `firmware/poc/iridium-lowpower.c`: the low-battery clock screen now follows
  the inherited timeout instead of a hardcoded 10 s; if the stored setting is
  Never, it keeps a 10 s floor so a 1% battery clock cannot stay lit forever.
- `firmware/poc/tests/test-backlight-defaults.sh`: new host test for the
  defaults, 1 s..1 h range, Never, stored ceiling, brightness inheritance and
  Power wake/lock order.

## Fixes in `firmware/poc/podium-emulator.c` (applied 2026-12-27)

The hunks below were applied to the emulator on 2026-12-27: the firmware
default timeout is seeded with `ir_pwr_default_timeout_ms()` (5 s Rockbox,
10 s other), learned values go through `ir_pwr_timeout_learnable()`, the
forced `backlight_write(32)` calls became `hal_wake_level()`, and Power on a
dark guest wakes only. The hunks stay here as the record of what changed.

### 1. Respect each firmware's default and longer timeouts

```diff
@@ hal_poll(), around line 1921
-            if (dur >= 2000 && dur <= 30000) {
+            if (ir_pwr_timeout_learnable(dur)) {
                 hal.guest_timeout_ms = dur;
                 ir_pwr_save_timeout_ms(dur);
             }
@@ hal_event() FRAMEOUT_EVENT_BACKLIGHT, around line 2120
-                if (dur >= 2000 && dur <= 30000) {
+                if (ir_pwr_timeout_learnable(dur)) {
                     hal.guest_timeout_ms = dur;
                     ir_pwr_save_timeout_ms(dur);
                 }
@@ hal_wake_ms(), line 1627
-    if (hal.guest_timeout_ms >= 2000 && hal.guest_timeout_ms <= 30000)
+    if (ir_pwr_timeout_learnable(hal.guest_timeout_ms))
         return hal.guest_timeout_ms;
     return HOLD_WAKE_MS;
```

Seed the firmware default when no timeout is stored, in both guest-start
paths (`hal_hold_reset()` around line 2222 and `hal_guest_session_start()`
around line 4590):

```diff
     int saved_timeout = ir_pwr_stored_timeout_ms();
+    if (saved_timeout < 0) {
+        saved_timeout = ir_pwr_default_timeout_ms(g_mode == MODE_ROCKBOX);
+        ir_pwr_save_timeout_ms(saved_timeout);
+    }
     ...
-    hal.guest_timeout_ms = saved_timeout > 0 ? saved_timeout : 0;
+    hal.guest_timeout_ms = saved_timeout;
```

A stored 0 (Never) stays 0; absent (-1) becomes Rockbox 5 s or
iPod/RepriseOS 10 s and is stored for Iridium's menus.

### 2. Stop forcing brightness 32 when the panel lights

Every fixed `backlight_write(32)` in the emulator overrides the owner's last
guest brightness and the stored value. Use `hal_wake_level()` instead at
lines 1912 (keep-awake override), 2231 (`hal_hold_reset`), 5458 (radio menu
open), 5615 (Rockbox folder restore), 5754 (`guest_start`) and 6395 (FM
request). `hal_wake_level()` already returns the guest's last nonzero level,
then the stored level, then 32 only when nothing is known.
(`test_restart_screen_is_lit` expects 32 with no stored level, so it should
stay green; check any test that leaves a stored level behind first.)

### 3. Power on a dark screen wakes only; the next press toggles Hold

`hal_power_pressed()` currently toggles Hold even while the panel is dark.
The user requirement for the Y2 Power/Hold button is: a press while dark
wakes the screen without changing Hold; a press while lit locks or unlocks.
Insert this after the debounce in `hal_power_pressed()` (line 2199):

```diff
     if (now - last_ms < POWER_DEBOUNCE_MS)
         return 0;
     last_ms = now;
+    if (hal.dark) {
+        /* First press only lights the panel, as on Iridium's own screens. */
+        hal_wake_panel();
+        return 0;
+    }
     hal.held = !hal.held;
```

`ir_pwr_host_power_press()` in `iridium-power.h` already works this way and
is covered by the new test. Existing emulator test expectations for Power
on a dark guest should be updated: dark Power now wakes and sends no L/U;
the next lit Power press toggles Hold.

## Checks

- `sh firmware/poc/tests/test-backlight-defaults.sh` in Docker `vpod-build`:
  `test-backlight-defaults: ok (defaults, 1 s..1 h, Never, brightness, lock wake)`.
- `sh firmware/poc/tests/test-host-power.sh`, `test-emulator-ui.sh` and
  `test-emulator-hal.sh` in Docker `vpod-build`: all passed after the
  emulator hunks were applied (the emulator HAL test expectations were updated
  for Power on a dark guest).
- `sh firmware/poc/tests/test-lowpower.py` (host): not run in this pass.

## For the guides (do not claim Y2-verified until a device run)

- **Lock button (Power on Y2):** short press on a lit screen turns Hold on or
  off; on a dark screen the first press only wakes the light (Hold unchanged);
  the next press while lit locks/unlocks. While Hold is on, buttons, wheel and
  Quick Menu are ignored, music keeps playing, and the iPod status bar shows a
  lock icon (Rockbox and iPod classic/RepriseOS screens). The light still
  turns off after the timer even while locked or unlocked.
- **Backlight timeout:** iPod classic/OSOS/RepriseOS: **Settings >
  Backlight** (10 s default; 2/5/10/15/20/30 s or Always On). Rockbox:
  **Settings > General Settings > Display > LCD Settings > Backlight**
  (5 s default; 1-90 s or On/Never). The Iridium menus inherit the last guest
  choice.
- **Brightness:** iPod classic/RepriseOS: **Settings > Brightness** (slider);
  Rockbox: **Settings > General Settings > Display > LCD Settings >
  Brightness**; Iridium guest screens mirror the guest's level; the host
  lights its own menus at the stored guest level.
