# Classic charging status-bar icon (2026-12-23)

Built from firmware disassembly and existing Colima frames. The real Classic
was not in the camera frame. Classic side: `not tested on real hardware`.
Y2 SSH to `192.168.1.197` answered ping and then `Permission denied
(publickey,password)`. Nothing deployed. Nothing flashed.

## Stock 6G/7G status bar

Retail `osos.bin` md5 `9e5500585846c6aaef8418fa134eb30d` and RepriseOS 0.5.5
`reprise.bin` md5 `b090a433efc88dca390c9d3e2d5aff10` share the same words.
Body offset = runtime - `0x08000000` + `0xAF98`.

Fill picker `0x08193cbc`:

```
8193cdc  bl   0x0810ac8c
8193ce4  movne r4, #0x16     ; child 22, full cell
8193ce8  bne  0x08193d14     ; skip the live gauge; stock word 1a000009
8193d08  bl   0x08106c94     ; live gauge, used only when 0x0810ac8c is 0
8193d10  movls r4, r0
```

Overlay picker `0x08193c1c` calls the same `0x0810ac8c` at `0x08193c3c`.
When that predicate is 0 the overlay returns child `0x1e` and draws no bolt
or plug. When it is nonzero the overlay picks bolt or plug from the charge
state (`0x081098c0`, `0x0810a5f4`, `0x0810b6e0`).

`0x0810ac8c` is a vtable thunk (`ldr r1, [r1, #0xb4]`). Cable presence for
the rest of the UI still starts at `0x082dbe0c` (PMU `0x4b` bit 2) through
`0x080b4da0` / `0x080aa088`. Status-bar helper `0x08085b10` returns the
plain battery mark unless that cable predicate is set, then reads charger
status `0x082b3094` (GPIO group 11 bit 4).

Pixel widths on 320x240 Colima frames, green run in the status-bar cell:

| Frame | Host JSON | Green x | What it is |
| --- | --- | --- | --- |
| `colima-chg40/frame-0033.png` | 40 % charging, MBCS1 `0x03` | 130-137 | live ~40 % fill, no bolt: firmware still thought it was on battery |
| `colima-fix-unplug40/menu.png` | 40 % on battery, `0x00` | 130-137 | live ~40 % fill, no bolt |
| `colima-fix-chg40-host1/menu-40-charging.png` | 40 % charging, `0x07` | 130-151 | full cell and bolt |
| `colima-fix-plug-rest/frames/frame-0005.png` | 80 % not charging, `0x07` | 130-151 | full cell and plug |
| `colima-fix-full-plug/frames/frame-0007.png` | 100 % full | 130-151 | full cell and plug |

The 2026-12-23 guest-battery README called the 40 % charging menu "~40 %
fill and bolt". The green run is the same 22 px as the full+plug frame.
The bolt sits in the middle of a full cell.

On battery the status bar shows the live gauge. On a cable it jumps to the
full cell. Charging draws the bolt. Charged or external resting draws the
plug. Stock UI has no numeric percent in the status bar.

The idle Charging graphic is a separate screen. `low1-charging-9s.png`
(2026-12-16, 1 % host override) has a partial green fill. The 40 % Colima
Charging frame `colima-fix-chg40-host0/frames/frame-0008.png` has a green
front face from x 89-153. Those two frames do not settle the idle graphic
without a real Classic film. The status-bar jump does not depend on that
screen.

A worn cell can change the on-battery gauge after unplug. The jump on
plug-in is the firmware forcing child 22 whenever `0x0810ac8c` is nonzero.
It does not need a voltage spike.

## Open 6G guest status bar

`firmware/.cache/rockbox-src/apps/gui/statusbar.c`:

- `battery_level()` fills `bar->info.battlevel` (line 180).
- While charging, `batt_charge_step` animates from the current level
  (lines 207-213), it does not snap to 100.
- `gui_statusbar_icon_battery` fills `percent * (STATUSBAR_BATTERY_WIDTH-3)
  / 100` (lines 353-364).
- USB insert draws `Icon_USBPlug` (lines 278-282). A charger without USB
  draws `Icon_Plug` (lines 288-293). Classic 6G sets `HAVE_USB_POWER` and
  `CONFIG_CHARGING CHARGING_MONITOR` (`ipod6g.h` lines 166 and 174).
- Numeric percent is optional (`battery_display`). While `charge_state ==
  CHARGING` the monitor path hides the number (lines 369-372) and still
  draws the live fill.

Colima `colima-fix-rockbox-chg40/batt-zoom.png`: USB plug and a partial
cell. Unplug zoom: partial cell, no plug. The open guest keeps the live
gauge on a cable.

## Guest patch

The uncommitted NOP `19ec80 1a000009 e1a00000` would have left the live
gauge on screen while the cable predicate was true. That is not stock
Classic behaviour. It was reverted at 20:54Z. Working tree and HEAD both
hold the 10-word USB/audio patch, md5 `e993b9278402026191d93cecf024024d`.
`python3 firmware/poc/tests/test-classic-patch.py` PASS, 10 words, stock
word at `0x19EC80` is `1a000009`.

## HAL percent

Keep reporting the live Y2 percent, MBCS2/3 and the charger pin. The
Classic firmware itself draws the full status-bar cell on a cable. Forcing
HAL 100 % would hide the real gauge from the open 6G guest, from the
Classic idle Charging graphic if that graphic is live, and from Settings
that read the gauge. MBCS1 `0x07` stays: without bit 2 the Classic never
enters the charging overlay path (`colima-chg40`, `4b=03`).

## USB

The percent NOP was a UI word. Reverting it does not touch READ(10),
WRITE(10) or SYNCHRONIZE CACHE. Mac `ioreg` at 20:56Z still listed two
`iPod` devices, both serial `000A2700137F2820` (the Y2 guest identity).
Mount, write, eject and replug were not re-run.

## Camera

`cam-now.png` md5 `3990b812d2b23ab08e6d56e5efed96b7`, `tools/cam-shot` at
20:56Z. The Y2 shows Connected and a status-bar bolt. The real Classic is
not in the frame.

## Not verified

- Real Classic status bar on charge-only and on computer USB.
- Y2 live `/run/y2/power.json` (SSH key refused).
- USB passthrough attach/mount/eject/replug on this pass.
- Idle Charging-screen fill on a real Classic.
