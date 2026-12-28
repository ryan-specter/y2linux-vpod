# Lock and backlight guide screenshots (27-28 December 2026)

Real Y2 screens for the Hold, lock icon and backlight sections of the guides
(`tools/site/pages.py`, `tools/site/guides.py`). All files are 480x360 PNGs,
the same size as the other guide pictures. Raw captures are kept in `raw/`;
each guide picture is a byte-for-byte copy of one raw file.

## Guide pictures

| Guide file | Raw file | What it shows |
| --- | --- | --- |
| `lock-repriseos-timeout.png` | `raw/y2-reprise-backlight-sub.png` | RepriseOS, Settings > Backlight: the timeout list (2, 5, 10, 15, 20, 30 seconds, Always On) with the Backlight row preview. |
| `lock-repriseos-brightness.png` | `raw/y2-reprise-brightness-sub.png` | RepriseOS, Settings > Brightness: the brightness slider with its percentage. |
| `lock-repriseos-screenlock.png` | `raw/y2-m25.png` | RepriseOS, Extras > Screen Lock: New Combination, the number wheel with the four digits. |
| `lock-repriseos-lockicon.png` | `raw/y2-m29.png` | RepriseOS main menu with Hold on: small padlock in the top status bar beside the battery. Not referenced by the current guide text; kept for the lock icon description. |
| `lock-classic-timeout.png` | `raw/classic-backlight-choices.png` | iPod classic, Settings > Backlight: Off, 2, 5, 10, 20 and 30 seconds, Always On, with the Backlight preview. |
| `lock-classic-lockicon.png` | `raw/classic-hold-power2.png` | iPod classic main menu on Settings with Hold on (one short Power press on the lit screen): padlock in the top status bar between the title and the battery. |

Byte checks of the copies:

```
22acb75250b31f5bc3ea7478077160bf  www/assets/guide/lock-classic-timeout.png
8e5648794404c9d86a5f018ca47a69c7  www/assets/guide/lock-classic-lockicon.png
2e4e6e7ae2a1e12eeec97cab12f2ee6c  www/assets/guide/lock-repriseos-screenlock.png
6dd2553bf94bcc19080c74afe5fe7de6  www/assets/guide/lock-repriseos-timeout.png
c5424f7261898a33f74c12d44a7312a5  www/assets/guide/lock-repriseos-brightness.png
c5fd623edb898864863fdd7c0e6793b6  www/assets/guide/lock-repriseos-lockicon.png
```

## Missing picture

`lock-repriseos-lockscreen.png` (the Lock Screen extension by Dr.RetroMod) is
not captured and stays absent on purpose. Our package does not bring that
extension while leaving it has a known crash, and the guide text already warns
about it. `lock_pic()` in `tools/site/pages.py` falls back to
`guide/os-playing.png` while the file is missing.

No `lock-rockbox-*.png` picture is referenced by the current guide text.

## How the captures were made

On the Y2 vPod at `192.168.1.168` (Iridium Full), in the RepriseOS guest and
then the iPod Classic guest, reading the 480x360 panel picture; keys were sent
through the `iridium-testkeys` device (`/run/iridium/keys`). The RepriseOS
pictures were captured on 28 December 2026 at 00:27-00:37Z; the iPod classic
Settings > Backlight and Hold-on pictures were captured on 28 December 2026 at
04:22-04:24Z. The raw files were selected and copied to `www/assets/guide/`
unchanged; the player was driven by the capture session, not by this copy
step.

## What was seen, and what was not

- Seen: each final PNG was opened and checked for the screen described above.
  The classic padlock is a small black-and-grey padlock to the right of the
  `iPod` title, before the battery; the RepriseOS padlock sits in the same
  place. Backlight choices and the Brightness slider are visible on both
  firmwares' Settings menus.
- Not seen: a camera frame of the Y2 panel (these are panel pictures), and the
  simultaneous real iPod classic comparison (hard rule in `AGENTS.md`) was not
  captured for these screens. Rockbox, PodBox and RockPod lock icons and
  backlight menus were not pictured here.
