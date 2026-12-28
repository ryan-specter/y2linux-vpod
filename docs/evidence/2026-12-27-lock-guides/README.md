# Lock and backlight guide screenshots (27-28 December 2026)

Real Y2 screens for the Hold, lock icon and backlight sections of the guides
(`tools/site/pages.py`, `tools/site/guides.py`). All files are 480x360 PNGs,
the same size as the other guide pictures. Raw captures are kept in `raw/`.
Every guide picture except `lock-repriseos-lockscreen.png` is a byte-for-byte
copy of one raw file.

## Guide pictures

| Guide file | Raw file | What it shows |
| --- | --- | --- |
| `lock-repriseos-timeout.png` | `raw/y2-reprise-backlight-sub.png` | RepriseOS, Settings > Backlight: the timeout list (Off, 2, 5, 10, 20, 30 seconds, Always On; 2 Seconds selected) with the Backlight row preview. |
| `lock-repriseos-brightness.png` | `raw/y2-reprise-brightness-sub.png` | RepriseOS, Settings > Brightness: the brightness slider with its percentage. |
| `lock-repriseos-screenlock.png` | `raw/y2-m25.png` | RepriseOS, Extras > Screen Lock: New Combination, the number wheel with the four digits. |
| `lock-repriseos-lockicon.png` | `raw/y2-m29.png` | RepriseOS main menu with Hold on: small padlock in the top status bar beside the battery. Used in the RepriseOS iPod guide Hold section (`ipod_guide` in `tools/site/pages.py`). |
| `lock-classic-timeout.png` | `raw/classic-backlight-choices.png` | iPod classic, Settings > Backlight: Off, 2, 5, 10, 20 and 30 seconds, Always On, with the Backlight preview. |
| `lock-classic-lockicon.png` | `raw/classic-hold-power2.png` | iPod classic main menu on Settings with Hold on (one short Power press on the lit screen): padlock in the top status bar between the title and the battery. |
| `lock-repriseos-lockscreen.png` | `docs/evidence/2026-12-22-repriseos-055-rig/07-lock-screen-then-main-menu.png` (left 320x240 half, Lanczos upscale) | RepriseOS Lock Screen extension (Dr.RetroMod): `Locked` bar, clock 10:01 AM, `Tuesday, December 22`, `Switch Hold off to unlock`. NOT a Y2 capture; see below. |
| `lock-rockbox-lockicon.png` | `raw/rb-wps-locked.png` | Rockbox 6G (cabbiev2) Now Playing with Hold on: gold closed padlock in the WPS status bar beside the battery. |
| `lock-rockbox-backlight.png` | `raw/rb-backlight-value.png` | Rockbox, Settings > General Settings > Display > LCD Settings > Backlight: Never, Always, 1 s ... 15 s (selected) ... |
| `lock-rockbox-lcd-settings.png` | `raw/rb-lcd-settings.png` | Rockbox, LCD Settings menu: Backlight, Backlight (While Plugged In), Backlight on Hold, Caption Backlight, First Buttonpress Enables Backlight Only, Backlight Exemptions, Sleep (After Backlight Off), Brightness. |

Byte checks of the copies:

```
22acb75250b31f5bc3ea7478077160bf  www/assets/guide/lock-classic-timeout.png
8e5648794404c9d86a5f018ca47a69c7  www/assets/guide/lock-classic-lockicon.png
2e4e6e7ae2a1e12eeec97cab12f2ee6c  www/assets/guide/lock-repriseos-screenlock.png
6dd2553bf94bcc19080c74afe5fe7de6  www/assets/guide/lock-repriseos-timeout.png
c5424f7261898a33f74c12d44a7312a5  www/assets/guide/lock-repriseos-brightness.png
c5fd623edb898864863fdd7c0e6793b6  www/assets/guide/lock-repriseos-lockicon.png
4fc7a07f6c4c035aa4077189d0dfe3c6  www/assets/guide/lock-repriseos-lockscreen.png
748d83367389b1efdfbce053131f69bb  www/assets/guide/lock-rockbox-lockicon.png
e9206e0a6f79ef329554239fe6f69010  www/assets/guide/lock-rockbox-backlight.png
787c0a758740026fb8e535011a2fcdcb  www/assets/guide/lock-rockbox-lcd-settings.png
```

`tools/site/optimize-images.py` was run after the last five PNGs were added:
6 new WebP twins were made (`lock-classic-lockicon`, `lock-classic-timeout`,
`lock-repriseos-lockscreen`, `lock-rockbox-backlight`,
`lock-rockbox-lcd-settings`, `lock-rockbox-lockicon`; 681.5 KB -> 51.6 KB).
The other 4 already had twins from 28 Dec 04:27Z. `tools/site/gen.py` was not
run in this pass.

## Lock Screen extension picture

`lock-repriseos-lockscreen.png` (the Lock Screen extension by Dr.RetroMod) is
NOT a Y2 capture: the extension is not installed on the Y2 (our package does
not bring it while leaving it has a known crash, and the guide text warns
about it). The picture is the left 320x240 half of the 22 December Colima-rig
frame `docs/evidence/2026-12-22-repriseos-055-rig/07-lock-screen-then-main-menu.png`,
cropped and upscaled to 480x360 with Lanczos. It shows the clock, the date and
`Switch Hold off to unlock`, but no playing-song line and no cover; the rig
was not restarted to take a new frame. If the copy later prefers no picture
while the extension is broken, delete the file and `lock_pic()` falls back to
`guide/os-playing.png`.

`lock-rockbox-lockicon.png`, `lock-rockbox-backlight.png` and
`lock-rockbox-lcd-settings.png` are used in `hold_lock_rockbox()` in
`tools/site/pages.py` since 28 December 2026.

## Facts the guide copy should match

- **Backlight list on the Y2.** Both RepriseOS and the classic firmware show
  `Off, 2 Seconds, 5 Seconds, 10 Seconds, 20 Seconds, 30 Seconds, Always On`.
  There is no `15 Seconds` row and there is an `Off` row. `tools/site/pages.py`
  and `tools/site/guides.py` now say Off, 2, 5, 10, 20 or 30 seconds, or
  Always On.
- **"It starts at 10 seconds".** The firmware seeds 10 s when no value is
  stored (`ir_pwr_default_timeout_ms`), but the Y2's own stored value was
  `2 Seconds` in both RepriseOS and classic, so those pictures show
  `2 Seconds` selected. Nothing in the Y2's stored settings was changed in
  this pass.
- **Rockbox backlight value.** The Y2's Rockbox config had `Backlight` = 15 s
  (the firmware default is 5 s), so `lock-rockbox-backlight.png` shows 15 s
  selected.
- **Padlock position.** RepriseOS and iPod classic: a small black-and-grey
  closed padlock in the top status bar, between the `iPod` title and the
  battery. Rockbox cabbiev2: the theme's padlock slot in the Now Playing
  bottom status bar, beside the battery: gold closed padlock while Hold is on
  (`raw/rb-wps-locked.png`), gold open padlock while Hold is off
  (`raw/rb-wps-unlocked.png`).

## How the captures were made

On the Y2 vPod at `192.168.1.168` (Iridium Full), in the RepriseOS guest and
then the iPod Classic guest, reading the 480x360 panel picture; keys were sent
through the `iridium-testkeys` device (`/run/iridium/keys`). The RepriseOS
pictures were captured on 28 December 2026 at 00:27-00:37Z; the iPod classic
Settings > Backlight and Hold-on pictures were captured on 28 December 2026 at
04:22-04:24Z.

Second pass, 28 December 04:16-04:39Z (classic and Rockbox pictures):

1. The Y2 was left in `classic` at 00:39Z with the Mac attached over USB, so
   the classic guest sat on `Connected / Eject before disconnecting` and
   ignored keys. `diskutil eject /dev/disk5` on the Mac (the mounted
   `RYAN'S Y2` disk) sent the eject; the Y2 showed `OK to Disconnect`, then
   the classic main menu.
2. Keys went in as words through `/run/iridium/keys` (`down`, `enter`, `menu`,
   `power`, `wait:MS`, `*N`). The stored Backlight timeout was 2 Seconds, so
   the panel went dark between shell round trips: keys were sent in the same
   SSH call as a Power wake, only while the backlight was on. Hold on classic
   was set with `power wait:700 power` (the first press woke the dark panel,
   the second toggled Hold while lit; `/run/podium/guest-hold` read 1).
3. Mode switch to Rockbox: `podium-radio-ctl present-set charge` (so the
   guest would not see the Mac and its USB stack would not take the screen),
   `podium-radio-ctl guest-stop`, then `rockbox` in `/data/podium/next-mode`
   and `SIGUSR1` to `podium-conduit`. The conduit logged
   `next rockbox:ipod6g` and started Rockbox. Hold was 0 after the switch.
4. Rockbox menus: Settings > General Settings > Display > LCD Settings >
   Backlight. Now Playing came from Files > Music > YTMusic > first song.
   An earlier picture taken right after the Hold toggle
   (`raw/rb-wps-hold.png`) still showed the open padlock; the checked
   locked picture is the later `raw/rb-wps-locked.png` (`guest-hold` 1).
5. Restore: `podium-radio-ctl present-set computer`, `guest-stop`, `reprise`
   in `/data/podium/next-mode`, `SIGUSR1` to `podium-conduit`. The conduit
   logged `next reprise`, `selected reprise`, `starting /usr/bin/podium-emulator`.
   The Mac had mounted the Y2 disk again (`Synchronizing` screen), so it was
   ejected once more; the Y2 showed `OK to Disconnect`, then the RepriseOS
   main menu. `iridium-testkeys` was stopped (it had been left running by the
   earlier pass). Final state: `/data/podium/mode` = `reprise`,
   `podium-radio-ctl present` = `computer`, `/run/podium/guest-hold` = 0, no
   `next-mode` file, `/data/podium/experience` unchanged
   (`systems=reprise,rockbox,classic,desktop` ...), `podium-emulator` and
   `runner-y2` running. No flashing, no stored settings changed.

The raw files were selected and copied to `www/assets/guide/` unchanged
(except the upscaled `lock-repriseos-lockscreen.png`); the player was driven
by the capture session, not by this copy step.

## What was seen, and what was not

- Seen: each final PNG was opened and checked for the screen described above.
  The classic padlock is a small black-and-grey padlock to the right of the
  `iPod` title, before the battery; the RepriseOS padlock sits in the same
  place. Backlight choices and the Brightness slider are visible on both
  firmwares' Settings menus. On Rockbox, Hold on changes the cabbiev2 WPS
  padlock from open to closed (checked against `/run/podium/guest-hold` and
  the theme's `lock-320x240x16.bmp` frames).
- Not seen: a camera frame of the Y2 panel (these are panel pictures), and the
  simultaneous real iPod classic comparison (hard rule in `AGENTS.md`) was not
  captured for these screens. PodBox, RockPod and other Rockbox themes' lock
  icons and backlight menus were not pictured. Classic Brightness was opened
  during navigation but is not a guide picture; its raw frame is
  `raw/classic-backlight.png` (100% slider; the file name is from the earlier
  pass and is the Brightness screen, not Backlight).

## Raw frames

`raw/` holds the earlier frames (`y2-m1`..`y2-m29`, `y2-selector*`,
`y2-reprise-*`, ...) and the second pass: `y2-classic-now.png`,
`y2-classic-after-eject*.png`, `classic-settings*.png`,
`classic-backlight*.png`, `classic-hold-power*.png`, `classic-main2.png`,
`rb-*.png`, `y2-reprise-restored.png`, `y2-final*.png`.
