# OSOS 2.0.5 Radio UI spec from the shipped firmware (research only)

2026-12-28T21:35Z. Scope: what the real iPod Classic 2.0.5 Radio screen and
Main Menu Radio pane draw, read from `firmware/guest/classic-2.0.5/osos.bin`
(SHA-256 `660eb6ff...`). No source files were changed by this study; the only
new file is this note. Static facts are separated from inference.

Inputs and mapping: `file_offset = VA - 0x07ff4868`. UI bank at file offset
`0x40d874` (header `[3, 97056, 27]`, 16-byte kind entries, 12-byte id/offset/size
records). Name table at `0x40904c..0x40b5c0` (`[name pointer][id]` pairs, 1199
valid names). Existing decode: `firmware/poc/iridium-fm-art.h` and
`docs/evidence/2026-12-27-fm-radio-re/README.md`; this study adds the binding
lists and the property getter disassembly below.

## 1. Main Menu Radio item and right pane (`RadioIcon_Template`)

Resources (`TMLT`/`View` ids `0x0dad079a`, `0x0dad0aa6` `RadioIcon_Icon_View`,
`0x0dad0aa7` `RadioIcon_InfoDetail_View`, `0x0dad0aa8` `RadioIcon_Signal_View`;
row `0x0dad0792`, title `MainMenu_Radio_String` `0x0dad00de` = "Radio"):

| Element | Bitmap / string | Frame | Bound to |
| --- | --- | --- | --- |
| Radio illustration | `Radio_Icon_Image` (146x110 RGBA) | x=174, y=61 | resource `0x0dad0aa2` |
| Frequency caption | Helvetica | x=226, y=202 | property `0x6281` |
| Signal badge | `Radio_Signal_Indicator_Dark_Image` (20x16) | y=205, right-anchored | resource `0x0dad0aa1` |

Evidence for the bindings: the serialized binding list in the firmware (records
`[1, 1, 0x0c, 'SORC', type, value]`, type `0x80` = resource id, `0x6280` =
property) has, in order at file offset `0x7f4c24`:
`Radio_Icon_Image`, then `0x6280 = 0x6281`, then
`Radio_Signal_Indicator_Dark_Image` (next entries are the Radio screen's
`Radio_Bottom_Bar_Image`, `Radio_Bottom_Background_Image`, `0x6280 = 0x6280`,
`0x6289`, `0x6283`, `0x6286`).

Property getter `FUN_08110924` (takes self, FourCC type, property id, out):

- `0x6280` + `'Str '` formats `"%u.%u MHz"` (literal at `0x08110ba8`) from the
  kHz value at `[self+0x20]`.
- `0x6281` + `'Str '` formats `"%u.%u"` (literal at `0x08110bb8`), no unit.
- `0x6282` + `'Str '` returns a station/RDS name looked up for the current
  frequency, and when there is none returns resource `MainMenu_Radio_String`
  `0x0dad00de` ("Radio") (code at `0x08110a1c..0x08110a58`).
- `0x6287` returns `Radio_Signal_Indicator_Dark_Image` when `[self+0x2c] == 0`
  (`0x08110a74`), else nothing. `0x6288` returns `NowPlaying_Black_Pause_Image`
  (`0x0dad086b`) when `[self+0x2c] == 1`.
- `0x6289` returns `Radio_Scanning_1_Image` only while the scanning flag
  `[self+0x68] != 0` (`0x08110ab8`).

So the real pane with a real Radio Remote attached shows: the 146x110 radio
picture, the tuned frequency as `%u.%u` (e.g. `98.3`, no "MHz") under it, and
the dark 20x16 signal badge at the bottom right. It does **not** show stereo,
signal strength text, RDS text or scanning frames in the pane. This is observed
static behavior (high confidence for geometry and the frequency format).

Alt-mode condition: on a real iPod the row is hidden while no Lingo 0x07
accessory is attached (row visibility lives in the Main Menu row table at
`0x08a815f0`, queried by `0x081e3dc0`, toggled by `0x081e3460`/`0x081e36ac`).
The firmware has no Alt mode. The owner's rule for our extension is therefore a
design choice, not firmware evidence: show the same pane icon and dark badge,
but **no frequency** in Alt mode (the guest is stopped before radio plays).
The extension source in the working tree at 20:51Z returns `freq_plain` for
both `on` and `alt` in `pane_caption()`; that contradicts the owner's rule for
Alt and should be `on` only (blank caption in `alt`).

## 2. Radio screen default/listening layout

`Radio_Screen` `0x0dad0abe` has four layouts (`SLyt`): `Radio_Screen_Default`
`0x0dad0abf` (template `Radio_RDS_Template` `0x0dad0aaf`, view `Radio_RDS_View`
`0x0dad0ab0`), `Radio_Screen_Tuning_Default` `0x0dad0ac0`, `_Japan`
`0x0dad0ac1`, and `Radio_Screen_Volume` `0x0dad0ac2`. Frames are in
`make-iridium-fm-art.py` (`LAYOUT`), from the bank:

- Status bar 320x24 (`NowPlaying_StatusBar_Image`), title text view
  `NowPlaying_StatusBar_Text_View` `0x0dad020e` at (55, 4), right icon view
  `0x0dad08d5` at (263, 3) 20x16.
- Big frequency digits (white alpha masks, 98 px tall) at y=81..179, the MHz
  image 63x44 to their right (reference render uses x+4, y+52; inner digit
  composition is an inference, see 27 Dec README).
- Scan state `Radio_Scan_State_View` `0x0dad0aad` at (50, 30) 19x15.
- Bottom divider `Radio_Bottom_Bar_Image` at y=199 height 5; bottom strip
  background `Radio_Bottom_Background_Image` (8x36, tiled) at y=204..240.

### Title, icons and the bottom strip

- The RDS text view `Radio_RDS_View` `0x0dad0ab0` sits at (10, 204) 300x36,
  font `Radio_RDS_Font` `0x0dad0038` (Helvetica), colour `Radio_RDS_Color`
  `0x0dad0aa4` = white (`ff ff ff 00`). The RDS area is one text view; no
  frequency is ever drawn by this view.
- Property `0x6282` (the station/RDS string) returns a real station name when
  the controller has one for the tuned frequency and otherwise the localized
  `"Radio"` string (`0x0dad00de`). The formatted frequency strings are
  `0x6280` (`"%u.%u MHz"`) and `0x6281` (`"%u.%u"`); they are separate
  properties (pane/Now Playing), not the RDS text.
- Bottom strip with RDS: white station name / RadioText text in the 300x36
  area. Without RDS: the firmware string fallback for the station-name
  property is `"Radio"`; static code gives no path that paints a formatted
  frequency in the RDS view. Whether the real device shows `"Radio"` or a
  blank strip when no RDS exists is an inference from the getter fallback
  (medium confidence); it is **not** a second frequency. Recommendation: draw
  RadioText (or PS/RT when one exists) only when RDS text is available, and
  leave the strip blank otherwise; do not put the frequency there.
- Status title: the 27 Dec README records the title view rebound by `VLyt`
  `0x0dad08d8` to SORC `0x4e0` (`MainMenu_Radio_String`, "Radio"). The station
  name property `0x6282` can also serve a title, so either the title is fixed
  `"Radio"` or it shows PS when present and `"Radio"` otherwise. Current
  replica (working tree, edited 21:26Z by another worker, not by me) uses
  `psn` else `"Radio"` for the title and `rt` only for the bottom strip; that
  matches the owner's no-duplicate-frequency requirement and the getter
  fallback. Treat "title fixed Radio vs PS" as medium confidence.
- Status right icon: property `0x6287` gives `Radio_Signal_Indicator_Dark_Image`
  while playing (`[self+0x2c] == 0`); property `0x6288` gives
  `NowPlaying_Black_Pause_Image` (`0x0dad086b`) while paused (`[self+0x2c] == 1`).
  The 27 Dec README's "0x6287 selects Light/Dark" is not what the disassembly
  shows; `Radio_Signal_Indicator_Light_Image` is referenced elsewhere (image
  list at file offset `0x1fa2d8`, BMap table at `0x40ec90`), likely for
  light-background status bars. The replica's white tinted Light mask in the
  dark status bar is visually consistent with the reference render.
- Tuning layout: ticks `Radio_Ticks_Image` / `_Japan_Image` (4-bit grey masks)
  across the bottom 320x36 at y=204, preset dots `Radio_Preset_Image` (11x11)
  at y=218 with preset text views, and the 2x36 dial `Radio_Current_Image`
  (`Radio_Current_Dial`) moved along x. Preset label text uses the same RDS
  font/colour; exact preset x maths were not decoded (27 Dec README).
- Volume overlay: `Radio_Volume_ProgressView` (progress bar at 66,218, 182x7)
  with `System_Overlay_VolumeLeft_Image` at (40,215) and
  `System_Overlay_VolumeRight_Image` right-anchored at y=213. The temporary
  Volume layout replaces the bottom strip.
- Scanning animation: 7 frames `Radio_Scanning_1_Image`..`_7_Image`, each
  19x15, drawn at (50,30). The getter returns frame 1 (`0x6289`) while
  scanning; the controller advances the rest. Frame period and the
  "Scanning" string (`Radio_Scanning_String` `0x0dad0aa3`) placement are not
  decoded (unknown).

## 3. Light and dark asset variants

- Only two signal-indicator variants exist: `Radio_Signal_Indicator_Light_Image`
  (`0x0dad0aa0`) and `Radio_Signal_Indicator_Dark_Image` (`0x0dad0aa1`), both
  20x16. Everything else Radio (background `Background_LightBlue_Image`,
  white digits, MHz, ticks, RDS colour white, bottom bar/strip, pause glyph,
  volume icons, `Radio_Icon_Image`) is single-variant and already white-on-dark.
- No dark-theme overrides for Radio exist in the RepriseOS theme manifests
  (`repriseOS-extensions/themes/` has no Radio entries). There is no separate
  dark Radio screen art to pull from OSOS 2.0.5. A dark theme should reuse
  these assets; text stays white.

## 4. Does the Y2 deliver RDS today?

**No, not in the current kernel.** Evidence:

- `Y2Linux-main/kernel/platform/connectivity/fm.c` line 9: "No RDS yet." Its
  sysfs group (lines 444-607) exposes only `power`, `frequency`, `signal`
  (`rssi_dbm=... stereo=...`), `seek`, `scan` and `state`. No `rds` attribute.
  Live Y2 check at 21:19Z confirms those six files only, `signal` =
  `rssi_dbm=-53 stereo=1`.
- `Y2Linux-main/docs/FM-RADIO.md` line 57: "There is no RDS (station names) yet."
- `Y2Linux-main/kernel/platform/connectivity/fm-protocol.h` has the stock opcode
  `Y2_FM_OP_RDS_DATA = 0x0d` (line 22), but the driver never sends it or
  parses RDS groups; `tests/test_fm.py` and its fixture have no RDS data.
- Nothing in the repo writes `/data/podium/accessory/rds`, and the live Y2
  `/data/podium/accessory/` holds only `fm`, `fm-device`, `mic`.
- The plumbing that would consume it exists: `dock.c` reads the file
  (`dock_read_rds`, lines 505-550: `station`, `rt`, `psn`, `stereo`, `rssi`
  lines) and answers RDS iAP commands; runner `s5l8702.c` `fm_rds_read`
  (lines 9204-9250) appends `rds_ps`/`rds_rt` to op 46 and answers op 57 with
  `psn`/`rt`; `podium-radio.c` `fm_read_rds` (lines 2313-2330) reads the same
  file or `PODIUM_RDS_FILE`; the Rockbox plugin reads op 57.
- Therefore RDS display can be exercised with a test-written file, but on the
  Y2 hardware it is unverified and currently impossible without adding RDS
  group parsing to the kernel FM driver.

## 5. Pause, stop and resume

- Events in `SEVT` `0x0dad0abf`/`ac0`/`ac1`: `playpause = TogglePlayPause`;
  while paused the status glyph becomes `NowPlaying_Black_Pause_Image`
  (property `0x6288`). The screen is a live tuner UI: the frequency digits
  and RDS text update from the tuner.
- No time-shift buffer, recording store or resume-position table was found in
  the UI resources or the radio controller code. Treat the Classic radio as
  live: pause mutes/stops audio and resume returns to the live station; there
  is no evidence of any buffer window.
- Exact pause behaviour (tuner power off vs mute) was not traced in
  `FUN_081115c4` (event handler). Unknown.

## Concrete recommendations for the replica and extension

1. **Extension pane (RepriseOS):** caption `%u.%u` (no "MHz") from the tuned
   kHz only when mode is `on`; show nothing in `alt`. Keep the
   `radio-pane` (146x110) and `radio-badge` (20x16 dark) assets. Show row and
   indicator only with jack + tuner + mode `on`/`alt`.
2. **Replica title:** `psn` when present, else `"Radio"` (or fixed `"Radio"`,
   medium confidence). **Bottom strip:** RadioText/station name only from
   `/data/podium/accessory/rds` or `PODIUM_RDS_FILE`, blank when none; never
   draw the frequency in the bottom strip.
3. **Replica icons:** playing → white-tinted `Radio_Signal_Indicator_Light`
   mask in the dark status bar (matches reference render); paused →
   `NowPlaying_Black_Pause_Image` mask at (266,3); scanning → 7 frames of
   `Radio_Scanning_*` at (50,30) with no frequency in their place.
4. **No dark Radio art:** reuse the same OSOS assets in both RepriseOS themes;
   text is white (`Radio_RDS_Color`/`Radio_Ticks_Color` = `0xffffff`).
5. **RDS on hardware:** label RDS display as file-driven until the Y2 kernel
   FM driver gains RDS group parsing; do not claim real RDS reception today.

Note: while this study ran, `firmware/poc/podium-radio.c` was modified at
21:26Z by another worker (its `fm_station_line()` now uses PS/`"Radio"` for
the title and RT only, blank without RDS, and its comments match items 2-3
above). I did not edit any source file.
