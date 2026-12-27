# OSOS 2.0.5 Radio GUI reverse engineering and art extraction (27 Dec 2026)

Scope: the shipped Apple OSOS 2.0.5 Radio GUI that RepriseOS 0.5.5 carries.
The goal is real assets, exact layout evidence and usable hook sites for the
Iridium FM screen and the RepriseOS Radio extension. Nothing in this study
was run on a Y2 or a real iPod; every coordinate below comes from the
firmware image and its UI resource bank.

## Inputs and verification

| Input | Size | SHA-256 / identity |
| --- | ---: | --- |
| `firmware/guest/classic-2.0.5/osos.bin` | 10,634,496 | `660eb6ff5f498bb1a75e85f1f9921bf0c753525a8bca9b4fa47ed260e5ad0f1e` (matches `repriseOS-extensions/themes/rvt/data/osos-2.0.5.json` and `repriseos-main/firmware/apple.json`) |
| `repriseOS-extensions/themes/rvt/data/osos-2.0.5.json` | 599 bitmaps | checked by `rvt.bitmaps.decode_pixels`; the generator re-checks CRC32 and size of every decoded bitmap |
| `repriseos-main/firmware/bitmaps.json` | 599 entries | names, offsets and geometry |
| `repriseos-main/firmware/ui.json` | 96 shim resources | confirms bank offset `4249716` (`0x40d874`), bank header `[3, 97056, 27]` |
| `repriseOS-extensions/themes/rvt/` | — | bitmap decoder used unchanged |

Address conversion for main DRAM (verified with the Ghidra export
`repriseos-main/ghidra/analysis/2.0.5/osos/` and the runtime sections in
`firmware_profile.py`):

```
file_offset = VA - 0x07ff4868        VA = file_offset + 0x07ff4868
```

The OSOS UI resource bank at file offset `0x40d874` has 27 kinds: `BMap`/`IMAG`
(599 each), `View`/`TMLT` (149 each), `VCvs` (446), `VCrv` (1102), `VLyt`
(133), `SLst` (151), `SLyt` (338), `SSin` (339), `SEVT` (338), `CEVT` (151),
`SORC` (1671), `Str ` (1143), `COLR` (85), `FONT`/`FSTR` (65 each), and
others. Resource names come from the firmware name table around file offset
`0x40904c..0x40b5c0` (entries are `[name pointer][resource id]`), which maps
`Radio_Screen_Default -> 0x0dad0abf`, `Radio_Template -> 0x0dad0aa9`,
`Radio_RDS_Color -> 0x0dad0aa4`, `MainMenu_Radio_String -> 0x0dad00de`
(`"Radio"`), and so on.

## Outputs

| File | What it is |
| --- | --- |
| `firmware/poc/make-iridium-fm-art.py` | generator; run with `/opt/homebrew/bin/python3.12 firmware/poc/make-iridium-fm-art.py` (imports the `rvt` package from `repriseOS-extensions/themes`). |
| `firmware/poc/iridium-fm-art.h` | generated C header (1.59 MB source; ~0.3 MB arrays), compiles clean with `-std=c11 -Wall -Wextra -Werror`, needs only `<stdint.h>`. |
| `docs/evidence/2026-12-27-fm-radio-re/reference-radio-default.png` | 320x240 reference render of the Default listening layout using the extracted bitmaps. |
| `docs/evidence/2026-12-27-fm-radio-re/reference-radio-tuning.png` | 320x240 reference render of the Tuning layout (ticks, presets, dial marker, scan indicator). |
| `docs/evidence/2026-12-27-fm-radio-re/assets-radio.png` | contact sheet of all extracted Radio assets. |

The reference PNGs use a small 5x7 substitute font for `Radio`, the RDS text
and preset labels because Apple's Helvetica glyph rendering comes from the
firmware font engine, not from a bitmap in the resource bank. Text positions,
colours and every bitmap are from the firmware; glyph shapes in the PNGs are
illustrative.

## Bitmaps extracted

All source offsets are in `osos.bin`; all names are in the OSOS resource name
table. `Radio_*_Image` resources have TWO resource entries with the same id:
an `IMAG` record (4 bytes) and the `BMap` bitmap itself; the generator decodes
the `BMap` through `rvt.bitmaps.decode_pixels`.

| Resource id | Name | Offset (`hex`) | Format | Size | Use in the header |
| --- | --- | ---: | ---: | --- | --- |
| `0x0dad012d` | `Background_LightBlue_Image` | `0x43cc4c` | 101 | 320x240 | `IR_FM_BG` (RGB565, opaque) |
| `0x0dad0863` | `NowPlaying_StatusBar_Image` | `0x58092c` | 100 | 320x24 | `IR_FM_STATUS`, `_A` |
| `0x0dad0a8b`..`0x0dad0a94` | `Radio_Digit_0_Image`..`Radio_Digit_9_Image` | `0x5bd1b8`, `0x5be354`, `0x5bf0cc`, `0x5c0128`, `0x5c11ac`, `0x5c21f8`, `0x5c3278`, `0x5c42fc`, `0x5c5348`, `0x5c63c0` | 100 | 42/32/39x98 | `IR_FM_DIGIT_A` (11 masks: 0..9, period; stride 42, height 98), `IR_FM_DIGIT_W` |
| `0x0dad0a95` | `Radio_Digit_Period_Image` | `0x5c7430` | 100 | 18x98 | last row of `IR_FM_DIGIT_A` |
| `0x0dad0a98` | `Radio_MHz_Image` | `0x5c7e08` | 100 | 63x44 | `IR_FM_MHZ_A` (white coverage mask) |
| `0x0dad0a89` | `Radio_Ticks_Image` | `0x5ba120` | 4 | 320x36 | `IR_FM_TICKS_A` (luminance coverage) |
| `0x0dad0a8a` | `Radio_Ticks_Japan_Image` | `0x5bb96c` | 4 | 320x36 | `IR_FM_TICKS_JAPAN_A` |
| `0x0dad0aa0` | `Radio_Signal_Indicator_Light_Image` | `0x5c93cc` | 100 | 20x16 | `IR_FM_SIGNAL_LIGHT`, `_A` |
| `0x0dad0aa1` | `Radio_Signal_Indicator_Dark_Image` | `0x5c96c0` | 100 | 20x16 | `IR_FM_SIGNAL_DARK`, `_A` |
| `0x0dad0a99`..`0x0dad0a9f` | `Radio_Scanning_1_Image`..`_7_Image` | `0x5c8a4c`..`0x5c9270` | 100 | 19x15 | `IR_FM_SCAN` (7 frames), `IR_FM_SCAN_A` |
| `0x0dad0a96` | `Radio_Preset_Image` | `0x5c7be4` | 100 | 11x11 | `IR_FM_PRESET`, `_A` |
| `0x0dad0a97` | `Radio_Current_Image` | `0x5c7ccc` | 6280 | 2x36 | `IR_FM_CURRENT`, `_A` |
| `0x0dad0a87` | `Radio_Bottom_Bar_Image` | `0x5b9550` | 100 | 320x5 | `IR_FM_BOTTOM_BAR`, `_A` |
| `0x0dad0a88` | `Radio_Bottom_Background_Image` | `0x5b9e08` | 100 | 8x36 | `IR_FM_BOTTOM_BG`, `_A` |
| `0x0dad0aa2` | `Radio_Icon_Image` | `0x5c98ac` | 101 | 146x110 | `IR_FM_RADIO_ICON`, `_A` (the radio illustration in the Main Menu pane) |
| `0x0dad08a3` | `NowPlaying_Idle_Radio_Image` | `0x59854c` | 100 | 67x40 | `IR_FM_NOWPLAYING_IDLE`, `_A`; also source of the 32x14 `IR_FM_INDICATOR_A` mask |
| `0x0dad0c12` | `Settings_Radio_Image` | `0x637854` | 8 | 78x121 | `IR_FM_SETTINGS_ICON_A` (tintable mask) |

(All offsets are the exact `offset` values in
`repriseos-main/firmware/bitmaps.json`; the generator checks each bitmap's
CRC32, size and dimensions before writing the header.)

Observations from decoded pixels:

- Digits, MHz and the scanning frames are white RGB with an 8-bit alpha, so
  the header stores alpha masks for digits/MHz and full RGB565+alpha for the
  coloured signal/scan/preset assets.
- The two 4-bit ticks images are grayscale masks (nibble 0..8, decoded 0..136
  per channel, opaque alpha). In the tuning template the ticks view is bound
  to `Radio_Ticks_Image`/`Radio_Ticks_Japan_Image` and carries
  `Radio_Ticks_Color` (`0x0dad0aa5`, COLR `ff ff ff 00`: white, RGBX with an
  unused trailing byte). The generator stores the luminance as coverage.
- `Radio_Icon_Image` is 16-bit RGBA (fmt 101); `Settings_Radio_Image` is an
  8-bit grayscale settings icon (white art on black), so it is exposed as a
  mask.
- `NowPlaying_Idle_Radio_Image` is white-on-black opaque art (the small radio
  waves graphic). The generated `IR_FM_INDICATOR_A` is a 32x14 area-resampled
  mask of it, fitting the RVX status-indicator limit.

Colours and strings read from the bank:

| Name | Id | Value |
| --- | --- | --- |
| `Radio_RDS_Color` | `0x0dad0aa4` | COLR `ffffff00` → white (RGBX, byte 3 unused) |
| `Radio_Ticks_Color` | `0x0dad0aa5` | COLR `ffffff00` → white |
| `Radio_RDS_Font` | `0x0dad0038` | FONT/FSTR/Str → `Helvetica` |
| `Radio_Icon_Font` | `0x0dad0039` | FONT/FSTR/Str → `Helvetica` |
| `MainMenu_Radio_String` | `0x0dad00de` | `Str ` `"Radio"` |
| `Radio_Scanning_String` | `0x0dad0aa3` | `Str ` `"Scanning"` |
| `Radio_1043_String`, `Radio_KQED_String` | `0x0dad0f12`, `0x0dad0f11` | named in the table but no `Str ` record exists in the bank (localised/system string table) — unresolved |

Exact point sizes for the two Helvetica fonts were not decoded (the 12-byte
FONT records are `[0x0dad0038, 0x4b, 1]` and `[0x0dad0039, 0x61, 1]`; the
second word is not an FSTR key). The RDS text view uses `Radio_RDS_Font` and
`Radio_RDS_Color`; the status title uses its own status template font/colour.

## Screen structure and exact layout

`Radio_Screen` is `SLst` `0x0dad0abe` and lists four layouts (`SLyt` records):

| Layout (`SLyt`) | Name | `SSin` | Fourth instance template |
| --- | --- | --- | --- |
| `0x0dad0abf` | `Radio_Screen_Default` | `0x177` | `0x0dad0aaf` `Radio_RDS_Template` (station/RDS text) |
| `0x0dad0ac0` | `Radio_Screen_Tuning_Default` | `0x178` | `0x0dad0ab2` `Radio_Tuning_Template_Default` (World ticks + presets) |
| `0x0dad0ac1` | `Radio_Screen_Tuning_Japan` | `0x179` | `0x0dad0ab2` with `VLyt` `0x0dad0ab8` (Japan preset visible) |
| `0x0dad0ac2` | `Radio_Screen_Volume` | `0x17a` | `0x0dad0ab9` `Radio_Volume_Template_Default` |

Each `SSin` has four instances (4-byte count, then 28-byte blocks
`[size=0x14][kind=0][view_bindings][template][layout_events][flags][styles]`):

1. template `0x0dad020c` — status bar template (`NowPlaying_StatusBar_Image`).
2. template `0x0dad01d8` — background (`Background_LightBlue_Image`), `VLyt 0x0dad01d9` sets it visible.
3. template `0x0dad0aa9` — `Radio_Template` (always present).
4. the RDS, tuning or volume template listed above.

`View` records are block lists (`[count]` then `[size][kind][descriptor 0x5c + options]`).
The descriptor contains anchor constraints at fixed offsets (`left_offset 0`,
`left_reference_view 4`, `left_anchor_mode 8`, `top 0xc/0x10/0x14`,
`bottom 0x18/0x1c/0x20`, `right 0x24/0x28/0x2c`, `id 0x30`, `type 0x4c`).
`AnchorMode_ContentWidth = 7` and `AnchorMode_ContentHeight = 8` size an edge
to the referenced content; `AnchorMode_Parent = 0` places it from the parent
edge. This is the same encoding RepriseOS uses in
`payload/rvx/native_templates.c:write_canvas` (bottom offset + `AnchorMode_Height (6)` = fixed height).

Resolved frames (320x240 screen; high confidence for all template frames):

| Element | View id | Template source | Frame (x, y, w, h) |
| --- | --- | --- | --- |
| Status bar background | block 0 (id 0) | `0x0dad020c` ← `NowPlaying_StatusBar_Image` via `SORC 0x4ce` | 0, 0, 320, 24 |
| Status radio/signal icon | `0x0dad08d5` (`StatusBar_RadioIcon_Signal_View`) | SORC `0x4d3` → service `0x6280`, property `0x6287` (`Radio_Signal_Indicator_Dark/Light_Image`) | 263, 3, 20, 16 |
| Status title `Radio` | `0x0dad020e` (text) | title rebound by `VLyt 0x0dad08d8` to SORC `0x4e0` (`MainMenu_Radio_String`) | 55, 4, 250, content height |
| Background | `0x0dad04ce` | `0x0dad01d8` ← `Background_LightBlue_Image` via `SORC 0x81f` | 0, 0, 320, 240 |
| Bottom bar line | `0x0dad0aaa` (`Radio_Bottom_Bar_View`) | `0x0dad0aa9` ← `Radio_Bottom_Bar_Image` | 0, 199, 320, 5 |
| Bottom strip | `0x0dad0aab` (`Radio_Bottom_Background_View`) | `0x0dad0aa9` ← `Radio_Bottom_Background_Image` (8x36 stretched) | 0, 204, 320, 36 |
| Frequency digits | `0x0dad0aac` (`Radio_Current_Digits`, custom `gdmb` view) | `0x0dad0aa9` block 2 | 0, 81, 320, 98 |
| Scan state | `0x0dad0aad` (`Radio_Scan_State_View`) | `0x0dad0aa9` ← SORC `0x653` → service `0x6280`, property `0x6289` | 50, 30, 19, 15 (content) |
| RDS text | `0x0dad0ab0` (`Radio_RDS_View`) | `0x0dad0aaf` ← `Radio_RDS_Font`/`Radio_RDS_Color` | 10, 204, 300, 36 |
| Ticks strip | `0x0dad0ab3` (`Radio_Ticks_View`) | `0x0dad0ab2` ← SORC `0x655` → property `0x6286` (`Radio_Ticks_Image` / `_Japan_Image`) | 0, 204, 320, 36 |
| World preset text | `0x0dad0ab4` (`Radio_Presets_View_World`, `trps`) | `0x0dad0ab2`; `VLyt 0x0dad0ab7` visible=1, `0x0dad0ab8` visible=0 | 0, 204, width from parent, content height |
| Japan preset text | `0x0dad0ab5` (`Radio_Presets_View_Japan`, `trps`) | `0x0dad0ab2`; `VLyt 0x0dad0ab7` visible=0, `0x0dad0ab8` visible=1 | 0, 204, width from parent, content height |
| Tuning dial | `0x0dad0ab6` (`Radio_Current_Dial`) | `0x0dad0ab2` ← `Radio_Current_Image` (2x36) | 0, 204, 2, 36; x moved by the controller |
| Volume bar | `0x0dad0aba` (`Radio_Volume_ProgressView`, `ViewType_Progress`) | `0x0dad0ab9` | 66, 218, 182, 7 |
| Volume left icon | `0x0dad0abb` (`Radio_VolumeLeft_ImageView`) | `0x0dad0ab9` ← SORC `0x65e` (`System_Overlay_VolumeLeft_Image`) | 40, 215, content size |
| Volume right icon | `0x0dad0abc` (`Radio_VolumeRight_ImageView`) | `0x0dad0ab9` ← SORC `0x65f` (service `0x7f00`, property `0x7f22`) | right-anchored at y=213 |
| Main Menu pane radio picture | `0x0dad0aa6` (`RadioIcon_Icon_View`) | `0x0dad079a` `RadioIcon_Template` ← `Radio_Icon_Image` via SORC `0x64d` | 174, 61, 146, 110 |
| Main Menu pane frequency text | `0x0dad0aa7` | `0x0dad079a`, text at 226, 202 | 226, 202, content |
| Main Menu pane signal icon | `0x0dad0aa8` | `0x0dad079a` ← SORC `0x64f` (`Radio_Signal_Indicator_Dark_Image`) | y=205, right-anchored |

Layout properties and events:

- `VLyt 0x0dad0ab7` (Tuning_Default): `Radio_Presets_View_World` visible=1,
  `Radio_Presets_View_Japan` visible=0. `VLyt 0x0dad0ab8` is the opposite.
- `SEVT 0x0dad0abf` (Default) / `0x0dad0ac0` / `0x0dad0ac1` (Tuning) have the
  same button map: `select` = `HandleTuning` (tap) / `HandleTuningSelect`
  (hold, `TogglePreset` in tuning), `next` = `SeekUpWithTimer` /
  `TuneToNextPreset`, `prev` = `SeekDownWithTimer` / `TuneToPreviousPreset`,
  `playpause` = `TogglePlayPause`, `wheel` = `HandleVolumeWheel` (default) or
  `HandleFrequencyChange` (tuning), `remote.*` mirrors for the remote.
  Layout changes call `controller.ShowTuningJapan1` /
  `ShowTuningWorld1` / `SwitchLayout_RadioDefault1` /
  `SwitchLayout_RadioVolume1` with `navigator.SwitchLayout`.
- `SEVT 0x0dad0ac2` adds `HandleTimerDone`, `HandleVolumeChange` and the
  remote/mikey volume events; `Radio_Screen_Volume` is the temporary volume
  overlay.
- RDS text is the fourth instance in the Default layout; in Tuning and Volume
  layouts it is replaced by the ticks/presets or volume template.

## Main Menu Radio row and pane

- Serialized Main Menu items: `ITEM` resource `26` (`MainMenu_Items`) has 40
  rows of 152 bytes. Row index 34 (0-based) has `MenuRow_id = 0x0dad0792`
  (`RV_MAIN_RADIO`), title key `0x3a1`; its title string resource is
  `MainMenu_Radio_String` `0x0dad00de` (`"Radio"`). `MusicMenu_Items` (`ITEM`
  27) has the parallel Music row `0x0dad07d0` (`RV_MUSIC_RADIO`).
- Runtime visibility: function `0x081e3dc0` scans the live row table at
  `0x08a815f0` (literal loaded at `0x081e3dc4`), 34 entries (`0x22`) of 20
  bytes each, matching the title field at `+4` against `0x0dad00de` and
  returning the visibility byte at `+0x10`. `0x081e1024` refreshes whitelisted
  Main Menu rows and stores `visible` at row `+0x10`. `0x081e3460` toggles one
  row in the `0x08a815f0` table; `0x081e36ac` does the same for the parallel
  table at `0x08a81898`. Both emit the menu update and have a special case
  for the Radio row (`0x0dad00de`) that clears the now-playing state through
  `0x82851cc`. `0x081e3e1c` is a sibling helper.
- Main Menu preview pane template is `RadioIcon_Template` `0x0dad079a`
  (`TMLT` + `View`): `Radio_Icon_Image` 146x110 at (174, 61), frequency text
  view at (226, 202), and the dark 20x16 signal indicator at the bottom right.
  `RadioIcon_ExtrasMenu` `0x0dad079b` is a `TEVT` (template events), and
  `RadioIcon_InfoDetail_View` `0x0dad0aa6`, `RadioIcon_Signal_View`
  `0x0dad0aa7`, `RadioIcon_Icon_View` `0x0dad0aa8` are template view ids.

## Verified code sites (OSOS 2.0.5)

Function bounds come from `repriseos-main/ghidra/analysis/2.0.5/osos/functions.jsonl`;
all words were read from `osos.bin` at `file_offset = VA - 0x07ff4868` and
disassembled with Capstone 5.0.7 (ARM). "Word" is the first instruction word
at the function entry, usable as a `kind = "word"`/`ENTRY` expectation.

| VA | First word | Role | Evidence | Confidence |
| --- | --- | --- | --- | --- |
| `0x08110924` | `0xe92d41f0` | Radio UI property getter: takes `(self, property FourCC, arg, out)`; jump table for `0x6280..0x628b`. `0x6280` formats `%u.%u MHz`, `0x6281` formats `%u.%u`, `0x6282` returns RDS/station text, `0x6286` returns `Radio_Ticks_Image` or `_Japan_Image`, `0x6287` returns `Radio_Signal_Indicator_Light/Dark_Image`, `0x6289` returns the scanning frame, `0x628a` reads the tuner control object. Loads `MainMenu_Radio_String`, `Radio_Scanning_1_Image`, `Radio_Signal_Indicator_Dark_Image`, `Radio_Ticks_Image`, `Radio_Ticks_Japan_Image` from its literal pool. | disassembly at `0x08110924..0x08110b9c`; literals at `0x08110bc0..0x08110be4` | high (property dispatch fully visible; exact per-view text metrics not decoded) |
| `0x0811108c` | `0xe92d4070` | Updates the tuning/dial views: fetches `Radio_Current_Dial` (`0x0dad0ab6`), reads/writes properties `0x6280`, `0x6282`, `0x6283`, `0x6287`, `0x6288`; calls tuner notifier `0x8172824`. | disassembly `0x0811108c..0x08111200` | high for view/property use; method name unknown |
| `0x08110740` | `0xe92d41ff` | Band/layout refresh: reads band byte `[self+0x2d]` (3 = Japan), updates preset/ticks views and sets property `0x6286`; calls layout/tuner helpers. | `0x08110740..0x08110898`; literals `0x0811089c`, `0x081108b8` | medium-high |
| `0x0811060c` | `0xe92d41f0` | Tuner control step: clamps a value from tuner provider `0x81557d0`, writes property `0x628a`/`Ctl ` word `0x436e746c`. | `0x0811060c..0x081106b4` | medium |
| `0x08110fbc` | `0xe92d407f` | Refreshes the station/RDS text: resolves the current station name, writes it to the text view `self+0x30`, then sets property `0x628b`; handles empty name with `MainMenu_Radio_String`/formatting helper `0x08111454`. | `0x08110fbc..0x08111084` | medium-high |
| `0x081115c4` | `0xe92d407f` | Radio controller event handler (layout switch, tune/volume/play-pause actions, preference load/save). Sets layout mode and invokes `ShowTuning`/volume helpers; references the `TRadioCntlr` class name VA `0x08111868` via the PC-relative load at `0x0811165c`. | disassembly `0x081115c4..0x08111860`; string at `0x11d000` | medium-high |
| `0x08111b18` | `0xe92d4070` | Radio controller/view-model initializer: allocates view bindings, binds property `0x6280`, sets up views and registers callbacks. | `0x08111b18..0x08111c80` | medium |
| `0x08110a6c` (inside `0x08110924`) | — | Property `0x6287` branch selecting `Radio_Signal_Indicator_Dark_Image` (`0x0dad0aa1`) vs `Radio_Signal_Indicator_Light_Image` (`0x0dad0aa0`). | `0x08110a6c..0x08110aac` | high |
| `0x081a92e0` | `0xe92d40f0` | Now Playing radio idle/digit renderer: literal pool includes `NowPlaying_Idle_Radio_Image` and `Radio_Digit_0..9_Image`; draws radio digits/frequency in Now Playing. | literals `0x081a9aa4..0x081a9ac0` | medium (table clearly radio-specific; callers not traced) |
| `0x081e1024` | `0xe92d47f0` | Main Menu row visibility refresh: loops 34 rows at `0x08a815f0`, stores visible byte `[row+0x10]` for whitelisted titles including `0x0dad00de` (`Radio`). | disassembly `0x081e1024..0x081e1110` | high |
| `0x081e3460` | `0xe92d41f0` | Toggle one row in the `0x08a815f0` Main Menu row table (r1 = row index) and notify; has a special case when title == `0x0dad00de` that clears the now-playing state via `0x82851cc`. | `0x081e3460..0x081e3518`; literal `0x081e3464 -> 0x08a815f0` | high |
| `0x081e36ac` | `0xe92d47f0` | Toggle one row in the parallel row table at `0x08a81898`; same Radio special case. | `0x081e36ac..0x081e376c`; literal `0x081e36b0 -> 0x08a81898` | high |
| `0x081e3dc0` | `0xe59fc04c` | `IsMainMenuRadioVisible()` query: scans 34 rows at `0x08a815f0`, matches title `0x0dad00de`, returns visibility byte `[row+0x10]`. | `0x081e3dc0..0x081e3e14` | high |
| `0x081e23e0` | `0xe92d47f0` | Main Menu event/action handler containing literals `MainMenu_List_Radio` (`0x0dad0792`) and `MainMenu_Radio_String`; handles Radio row selection/state. | literals at `0x081e29a4`, `0x081e29a8` | medium |
| `0x081e2bac` | `0xe92d47f0` | Music Menu event/action handler with `MainMenu_Music_List_Radio` (`0x0dad07d0`) and title string. | literals at `0x081e2e1c`, `0x081e2e20` | medium |

Related view/state identifiers found in code:

- Radio view properties are `0x6280..0x628b`, service `0x6280`
  (`TRadioCntlr`/radio view-model). `0x6287` = signal indicator,
  `0x6289` = scan state image, `0x6286` = ticks image, `0x628a` = control
  state, `0x628b` = station/RDS text update, `0x6282` = RDS text.
- Radio controller state bytes seen in the property getter and updater:
  `[self+0x2c]` = signal/stereo-ish flag selecting Light/Dark indicator,
  `[self+0x2d]` = band (3 = Japan), `[self+0x68]` = scanning flag,
  `[self+0x5c]`/`[self+0x60]` = min/max control limits, `[self+0x88]` = tuner
  provider object, `[self+0x9c]` = dirty flag. These are static observations
  from the shared getter/updater; their full meaning is not proven.
- Preferences path `iPod_Control/Device/radio` exists at file offsets
  `0x11bd40` and `0x11d294` (VA `0x081105a8`, `0x08111afc`). No direct code
  literal reference was found in the main function scan for the first copy;
  the path is used by the preference/radio controller at runtime and the
  exact writer function was not isolated.

## Hook guidance for the RepriseOS `fm-radio` extension

1. **Row insertion (preferred over raw patching).** Use the SDK menu entry
   API: `RV_MENU_ENTRY(RV_MENU_MAIN, RV_MAIN_RADIO, RV_ROW_PUSH(...))`, and
   optionally `RV_MENU_ENTRY(RV_MENU_MUSIC, RV_MUSIC_RADIO, ...)`. Both anchor
   constants are in `repriseos-main/rvx-sdk/rv_menus.h` (`RV_MAIN_RADIO =
   0x0dad0792`, `RV_MUSIC_RADIO = 0x0dad07d0`); the stock title is
   `0x0dad00de` (`"Radio"`). The SDK row placement follows the anchor's
   position/indent and the stock Radio row is hidden by Apple when no
   Lingo 0x07 accessory is attached (it has no `MainMenu_Radio_Item` visible
   row in Alt mode because no emulated Radio Remote is attached), so an
   extension row only needs to exist while the host reports Alt mode plus a
   plugged 3.5 mm jack.
2. **Dynamic show/hide.** `struct rv_menu_entry` has `.shown_by` (a declared
   bool setting key, 0 = always shown) and `.available` (comment: asked for
   context menus each time the menu opens; `rv_api.h` lines 609-631). For
   Main/Music rows the documented switch is `.shown_by`; drive a bool setting
   from the host FM state (Alt + jack) and call `rv_ui_refresh` when it
   changes. If a hidden row must not appear at all when `host_here()` is
   false, make the extension's main module check `host_here()` before
   reporting state; do not patch Apple's row visibility unless the SDK
   `.available` callback is verified to run for Main rows on the target SDK.
   If a raw visibility hook is ever required, `0x081e3dc0` (query) and
   `0x081e1024`/`0x081e3460`/`0x081e36ac` (toggle/refresh) are verified
   entry points with the words in the table above; the live row table is
   `0x08a815f0` (title `+4`, visible byte `+0x10`, 20-byte stride).
3. **Status indicator.** Use `RV_INDICATORS` with a `kind = "indicator"` mask
   asset of at most 32x14 (`rv_api.h` lines 633-645). The header provides
   `IR_FM_INDICATOR_A[32*14]` resampled from `NowPlaying_Idle_Radio_Image`;
   convert it to a PNG asset for the extension. `available` returns true only
   when `host_here()` and the host FM state says Alt mode + jack.
4. **Native GUI rewire (future track).** If Apple's Radio GUI is to be driven
   directly instead of launching the Iridium player, the verified anchor is
   the property getter at `0x08110924`: intercepting its `0x6280`..`0x628b`
   outputs (or the tuner provider at `[self+0x88]`) lets a guest-side hook
   feed frequency/TDS/ticks/signal values from the Linux broker. The screen
   controller event handler is `0x081115c4`, the view-model initializer is
   `0x08111b18`, and the view/template ids are in the layout table above.
   This is not needed for the initial Alt-mode extension (host row + Iridium
   player handoff), and these addresses are not added to the SDK's named
   sites; raw word sites would be required until a named site is proposed.

## Unknowns and limits

- Exact digit advance/centering, the MHz image offset and preset label x
  positions are computed from the asset geometry and shown in the reference
  renders; the digits are drawn by a custom view (`Radio_Current_Digits`,
  `0x0dad0aac`, type `gdmb`), whose draw routine was not disassembled. The
  digit area frame (0..320, y 81..179) is exact; the inner composition is a
  layout inference.
- The status title and RDS text use Apple's Helvetica font engine; neither
  glyph bitmaps nor point sizes are in the resource bank. Reference PNG text
  is illustrative; actual GUI must use the firmware's own text renderer or
  the Iridium font with the right size.
- `Radio_1043_String` and `Radio_KQED_String` are named but absent from the
  bank; they are likely localised strings outside the bank.
- No dark-mode overrides for Radio assets exist in
  `repriseos-main/themes/dark/manifest.json`; `Background_LightBlue_Image`
  is the stock dark blue-gray backdrop and all Radio bitmaps are light-on-dark
  already. A dark theme should reuse these assets (or the theme's background)
  with white text; no separate dark Radio art was found.
- Tune/seek/power/RDS command methods on `TRadioCntlr` are only partly mapped
  (property getter, updater, event handler and initializer verified); the
  exact tuner iAP send routine and preference save routine were not isolated.
- Nothing was tested on a Y2, Colima emulator or real iPod in this study.
