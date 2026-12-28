# Guest-owned backlight brightness and timeout (2026-12-28)

Owner report: vPod keeps resetting the user's backlight setting in guests. Backlight
brightness and timeouts must be kept and respected by Iridium and vPod from the
guest, not the other way around.

Host work only in this pass. The Y2 was not touched (the coordinator held the
player); the checks below ran on the Mac and in Debian `bookworm`. Nothing here
is verified on a Y2 yet.

## Root causes found

1. **`firmware/poc/podium-emulator.c`: the guest's idle dim and boot level were
   saved and re-used as the brightness setting.**
   - Since commit `a417b654` (20 Dec) `hal_poll()` stored every settled guest
     backlight level in `/data/iridium/backlight-level`. OSOS dims the panel to
     level 3 before its timeout turns it off; that dim arrived with no owner
     input and replaced the stored brightness with 3.
   - `hal_event()` also copied every nonzero level (including the dim) into
     `hal.last_level`, and `hal_wake_level()` preferred `guest_level` (3 after
     the dim, 0 after the timeout with `last_level` still 3). A dark-screen wake,
     a host menu, the quick-menu overlay and a guest start therefore lit the
     panel at 3/32 instead of the guest's brightness setting. The next guest
     boot also wrote that stored 3 to the boot screen.
   - The earlier version (`e8825dee`) had the owner-input and 5 s boot-session
     guards but `a417b654` removed them.

2. **`firmware/poc/iridium-profile`: `restore` overlaid an older profile copy on
   the drive's newer guest settings.**
   - Commit `e44afa16` (23 Dec) added `iPod_Control/Device/Preferences` to the
     profile guest files. Apple's `Preferences` is where OSOS/RepriseOS keep the
     backlight timer and brightness (`SettingsModel_AdjustBrightness` updates
     preferences and notifies the brightness control; `Preferences_FlushIfDirty`
     writes the 0xb90-byte payload). Rockbox keeps its backlight settings in
     `.rockbox*/config.cfg`.
   - At conduit start `iridium-profile restore` unconditionally ran
     `cp -a "$profile/guest/." "$drive/"` (`apply_guest_from`). After a power-off
     or reboot while the guest was running (no `iridium-profile save`), the
     profile still held the previous Preferences/config, so the guest's just-set
     brightness/timeout were reset on the next boot.

## What changed

- `firmware/poc/podium-emulator.c`
  - `hal_input_ms` (set for each real key or wheel row written to the guest)
    and `BL_INPUT_MS` (1.5 s). `hal_event()` records whether the brightness
    event arrived within that window of owner input (`bl_cand_owner`), and
    `hal_poll()` saves a settled level only after the guest session has settled
    (5 s since first lit) and only when it did; boot levels and the idle dim
    (at least 2 s after the last key) are not saved.
  - `hal_event()` updates `hal.last_level` only on a rise, a boot/wake (previous
    `guest_level == 0`), or a level event within the owner-input window, so the
    idle dim (3) does not become the remembered brightness.
  - `hal_wake_level()` returns the higher of the current guest level and
    `hal.last_level`, so a host screen or wake never uses the dim over the
    setting. `hal_hold_reset()`/`hal_guest_session_start()` reset the brightness
    session state.
- `firmware/poc/iridium-profile`
  - `guest_files_list()` lists the guest settings files (Preferences,
    CFWPreferences(.bak), Prefs, iTunesPrefs, vpod-name, Rockbox config/fixed/eqs
    and RepriseOS extension settings); `file_time()` reads mtimes portably
    (`stat -c %Y` / BSD `stat -f %m`).
  - `apply_guest_from()` copies a profile guest file only when it is missing on
    the drive, when the drive's Preferences is invalid (empty/all zero), or when
    the profile file is strictly newer than the drive's. A newer drive file is
    kept. A card with a different profile id still forces its guest settings
    onto the drive (`FORCE_GUEST_APPLY=1`).
  - After `restore`, if the drive holds a different/newer copy of a settings file
    than internal, it is captured into internal and published to the same-id card
    (stamp updated), so the profile follows the guest instead of resetting it.
- Tests: `firmware/poc/tests/test-emulator-hal.c` and
  `firmware/poc/tests/test-profile.sh` (cases 3, 6 and new 13, 14).
- Docs: `docs/RUNTIME-HAL.md` ("Brightness belongs to the guest"),
  `docs/STORAGE.md` (profile restore rule), `firmware/poc/iridium-power.h`
  comment.

## Checks run

- `sh firmware/poc/tests/test-emulator-hal.sh` in Docker `debian:bookworm`:
  `test-emulator-hal: all tests passed` (includes boot brightness not stored,
  owner-input brightness saved, idle dim not stored, dark wake uses the setting
  rather than the dim).
- `sh firmware/poc/tests/test-profile.sh` on macOS and in Docker
  `debian:bookworm`: `profile tests passed` (drive-newer Preferences and Rockbox
  config kept and folded into internal/card; newer profile still applies;
  different-id card still replaces drive guest settings; missing/zero Preferences
  still seeded).
- `sh firmware/poc/tests/test-backlight-defaults.sh`: ok.
- `sh firmware/poc/tests/test-onboarding-offline.sh`: PASS.
- `sh -n firmware/poc/iridium-profile`: ok.
- Not run: ARM cross-build, Colima suite, any Y2 test, real iPod Classic.

## Y2 verification steps (not yet run)

1. Build the ARM `podium-emulator` (vpod-arm `tools/build-poc.sh`) and deploy
   `podium-emulator` to `/usr/bin/podium-emulator` and `iridium-profile` to
   `/usr/bin/iridium-profile` under `/data/podium/LOCK`; restart the conduit.
2. In the guest set **Settings > Brightness** to a distinct level (for example
   80 %) and **Settings > Backlight** to a non-default timer (for example 30 s).
   Read `/sys/class/backlight/y2-backlight/brightness` and `podium-emulator`'s log
   (`backlight: panel N`). Wait for the guest idle dim and timeout; press a key
   to wake: the panel must return to the setting (not 3/32). Open the Quick Menu
   and close it: the panel must stay at the setting.
3. Reboot the Y2, let the guest boot, and confirm the guest's Settings >
   Brightness and Backlight rows still show the chosen values and the panel
   brightness matches. `/data/podium/logs/profile.log` should say
   `restore: drive guest settings newer than the profile; saved` only when the
   drive was newer than the profile.
4. Check `/data/iridium/backlight-level` equals the guest's chosen level and is
   not overwritten with 3 after an idle timeout. Check the same in Rockbox with
   LCD Settings > Backlight and Brightness.
5. Not verified without hardware: camera/mic evidence and the real iPod Classic
   paired check.
