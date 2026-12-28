# TV-Out Reverse Engineering and `y2-tvout` Extension (2026-12-28)

Hides the non-functional iPod Classic TV-out settings rows in RepriseOS on
players without TV-out hardware (`y2-tvout` 0.1.0), using zero raw RVX hook
slots.

## Scope & Verification Boundary

- **Verified on Mac host and Colima `vpod-arm:soft`**: static reverse
  engineering of `firmware/guest/classic-2.0.5/{osos.bin,reprise.bin}`, host
  unit tests (`test_tvout_filter.c`), ARMv5TE Thumb build via `tools/build-rvx`,
  packaging via `tools/pack-own-extensions`, `tools/classic-inputs`,
  `test-own-extensions.sh`, `test-extension-catalog.sh`, and
  `test-reprise-assemble.sh`.
- **Not verified on live Y2 or real iPod Classic**: live RepriseOS boot with
  `y2-tvout.rvx` and visual inspection of `Videos > Settings` and
  `Photos > Settings` on the player (`terminal only` / host build pass; live
  player proof deferred to M4).

## Reverse Engineering Findings (`reprise.bin` & `osos.bin`)

All addresses below use the `reprise.bin` / `osos.bin` base `0x07ff4868`
(`file_offset = VA - 0x07ff4868`, verified at `0x0827e3a8` -> file `0x289b40`
word `0xeafc5b10`).

### 1. MenuRow Item IDs & Visibility Defaults

From the event/name tables in `reprise.bin` (`0x40d1e4..0x40d23c`,
`0x40afb4..0x40b00c`) and the `ITEM` resource tables (`0x756b28..0x756f88` for
`Video_Settings`, `0x7577c8..0x757c28` for `PhotosSettings`), plus the UI
strings at `0x80635c..`:

- **Videos > Settings (`ITEM` `0x34`, 7 `0xa0`-byte `MenuRow` entries starting at `0x756b28`)**:
  - `0x0dad0827` (`Video_Settings_List_TV_Out`, `"TV Out"`, `+0x64 = 1`) — **HIDE**
  - `0x0dad0828` (`Video_Settings_List_TV_Signal`, `"TV Signal"`, `+0x64 = 1`) — **HIDE**
  - `0x0dad0829` (`Video_Settings_List_WideScreenTV`, `"TV Screen"` — Standard / Widescreen TV aspect, `+0x64 = 1`) — **HIDE**
  - `0x0dad082a` (`Video_Settings_List_WideScreen`, `"Fit to Screen"` — iPod LCD aspect toggle, `+0x64 = 1`) — **KEEP VISIBLE**
  - `0x0dad082b` (`Video_Settings_List_AlternateAudio`, `"Alternate Audio"`, `+0x64 = 1`) — **KEEP VISIBLE**
  - `0x0dad082c` (`Video_Settings_List_Captions`, `"Captions"`, `+0x64 = 1`) — **KEEP VISIBLE**
  - `0x0dad082d` (`Video_Settings_List_Subtitles`, `"Subtitles"`, `+0x64 = 1`) — **KEEP VISIBLE**
- **Photos > Settings (`ITEM` `0x3d`, 7 `0xa0`-byte `MenuRow` entries starting at `0x7577c8`, spanning `0x7577c8..0x757c28`)**:
  - `0x0dad0a4d` (`Photos_Settings_TV_Out_Item` at `0x757ae8+0x30`, `"TV Out"`, `+0x64 = 1`) — **HIDE**
  - `0x0dad0a4e` (`Photos_Settings_TV_Signal_Item` at `0x757b88+0x30`, `"TV Signal"`, `+0x64 = 1`) — **HIDE**
  - `0x0dad0a48..0x0dad0a4c` (`0x7577c8..0x757ae8`: Time Per Slide, Transitions, Repeat, Shuffle Photos) — **KEEP VISIBLE**

Note the distinction between `0x0dad0829` (`Video_Settings_List_WideScreenTV`,
`"TV Screen"`) and `0x0dad082a` (`Video_Settings_List_WideScreen`,
`"Fit to Screen"`): only `0x0dad0829` is TV-out specific, so `0x0dad082a` stays
visible for LCD playback.

### 2. MenuItem Registry Timing & Hook Selection

- `MenuItem_SetVisible` (`0x08194ff0`, single entry thunk at `0x0827e3a8` =
  `RV_SITE_MenuItem_SetVisible_branch` `0x9c27e8b1`) looks up `item_id` in the
  RB-tree `[0x08ae03a0 + 0x10]` and writes `MenuRow_visible` at `[row + 0x64]`
  before posting `Property_ItemChanged`.
- That RB-tree is populated from all `ITEM` resources by `0x08194df0` (called via
  `0x081951cc` at `0x08139140` inside UI task startup `0x08139118`, which runs
  *after* `Preferences_LoadFile_call` at `0x08058808` where extensions run
  `rv_module_entry`). Because `[0x08ae03a0 + 0x10]` is empty during
  `rv_module_entry`, calling `MenuItem_SetVisible(id, 0)` at module load returns
  `0` and has no effect.
- `Resource_Get` (`0x08111d74`) returns borrowed pointers directly into the
  mapped RSRC bank in SDRAM, so mutating `[row + 0x64]` via
  `MenuItem_SetVisible` updates the exact `MenuRow` read later by
  `MenuList_SetItemTable` (`0x08194d1c`) and `MenuList_RebuildVisibleItems`
  (`0x081946fc`, checking `ldrb r0, [r5, #0x64]`).
- Therefore, `y2-tvout` uses two chained named core sites (**0 raw-site slots**):
  1. `RV_SITE_UI_LoadLayoutEvents_call` (`0x78bc5114`, at `0x081d63f8` inside
     `0x081d63e0`): runs on the UI task when a screen loads its layout events
     (after `0x08139140` has populated `[0x08ae03a0 + 0x10]` and before
     `MenuList_SetItemTable` builds the list for `Video_Settings_Screen` or
     `PhotosSettings_Screen`). Calls `MenuItem_SetVisible(id, 0)` once
     (re-entrancy-guarded) for all 5 TV-out IDs.
  2. `RV_SITE_MenuItem_SetVisible_branch` (`0x9c27e8b1`, at `0x0827e3a8`):
     intercepts any `MenuItem_SetVisible(id, visible)` call and clamps
     `visible` to `0` for all 5 TV-out IDs while passing all other items through.

## Artifacts & Check Results

- Extension source: `repriseOS-extensions/extensions/y2-tvout/` (`manifest.toml`,
  `listing.toml`, `translations/en.toml`, `Makefile`, `tvout_filter.{c,h}`,
  `main.c`, `tests/test_tvout_filter.c`)
- Built package (`tools/build-rvx` in `vpod-arm:soft` with SDK `2.21.0` and
  `/usr/bin/arm-linux-gnueabi-`): `1072` B (`text 484, data 0, bss 4, 13
  relocations, 2 imports from core`, zero `libgcc.a` division helpers),
  SHA-256 `14eeaff9853258f936c17b67d59a146e248920e57f61b4a7f0a68c99ccf2ed00`
- Seeded & cataloged: `repriseOS-extensions/packages/y2-tvout.rvx`,
  `repriseOS-extensions/packages/catalog-v1.json`,
  `tools/pack-own-extensions`, `firmware/guest/classic-2.0.5/extensions/y2-tvout.rvx`,
  `REPRISE-VERSION`, `MANIFEST.sha256`.
- Host & repo checks:
  - `test_tvout_filter`: `ok`
  - `tools/classic-inputs`: `36 files ok`
  - `firmware/poc/tests/test-own-extensions.sh`: `ok`
  - `firmware/poc/tests/test-extension-catalog.sh`: `ok`
  - `firmware/poc/tests/test-reprise-assemble.sh`: `PASS`
