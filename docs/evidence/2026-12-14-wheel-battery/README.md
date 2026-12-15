# 2026-12-14: wheel, battery, clock and menu captures

Panel captures are the Y2 framebuffer at 480x360, taken with
`sh tools/panel-shot <file> --host root@192.168.1.248`. They show the guest's
own pixels; they are not camera photographs.

| File | What it shows |
| --- | --- |
| `battery-27.png` | The Extras menu with the battery icon at about 27 %, not full, while `/run/y2/power.json` reported 23-27 % and 3.72-3.76 V charging. |
| `selector-return.png` | The Iridium selector redrawn after the emulator was stopped. The battery icon shows the real level here too. |
| `clock-2053.png` | Extras > Clocks: the guest clock still reads **Nov 11 2053** after a cold boot. This is the open T0.13 bug, not a fixed screen. |
| `games.png` | Games list (Asphalt4, Bejeweled, iPod Quiz, Klondike) reached by wheel keys. The YouTube Music extension is not in this list. |
| `final-menu-27.png` | The deployed clean runner (`02ab1b68…`) and front end (`2a486a2b…`) at the Classic main menu; the battery icon reads about 27 %. |
| `camera-underexposed.png` | Mac camera view of the same screen. It is too dark to judge detail; the panel captures above are the exact pixels. |

## Input finding

`evtest /dev/input/event4` on the APT32F click-wheel reports:

```
KEY_PAGEUP 104, KEY_PAGEDOWN 109, KEY_UP 103, KEY_DOWN 108
```

The front end handles those four codes. The earlier no-input report is
consistent with a stopped guest and a stale panel, not a missing mapping. A
physical turn after the fix was not recorded in this pass.

## Not verified

- The guest clock and the AOD time; both still use the wrong 2053 base.
- A guest-initiated power-off returning to the selector; the selector return
  here was produced by stopping the emulator.
- The YouTube Music sign-in crash; the extension is not present in this disk
  image's menus, and `classic-view.img` is only the 4 KB MBR, so absence from
  the data volume is unproven.
- Any camera view. The capture above is exact framebuffer evidence.
