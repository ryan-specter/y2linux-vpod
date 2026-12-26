# 26 Dec 2026 19:10Z — Buffy/API: Rockbox Better Keyboard add-on done, packed, not yet wired in

Commit `598156c2` adds the Rockbox Better Keyboard add-on.

## Done
- `firmware/rockbox-plugins/better_keyboard.c/.h`: `bk_input(text, size, title)`
  and `better_keyboard.rock`. Sets are the RepriseOS extension's `sets.c`
  compiled in unchanged (`abc`, `ABC`, `123`); wide keys read `space`,
  `delete`, `Done`; last key of `123` is `More`, which calls Rockbox's own
  `rb->kbd_input()` with the text so far and returns its text on accept or
  comes back to the tray on cancel.
- Theme: only `lcd_get_foreground`, `lcd_get_background`, `lcd_set_foreground`,
  `lcd_putsxy`, `lcd_fillrect` and the current font; selected key is a
  foreground bar with a background-coloured label. Font falls back to
  `FONT_SYSFIXED` only if the theme font cannot fit eight keys a row.
- `rb_api.h`: `RB_CONTEXT_KEYBOARD`, the `RB_ACTION_KBD_*` codes (97..109) and
  `RB_FONT_SYSFIXED`/`RB_FONT_UI`; host mock struct gained `lcd_setfont`.
- Packed: `repriseOS-extensions/packages/rockbox/better_keyboard.rock` (3532 B)
  and `catalog-v1.tsv` entry; native-only add-on added to `install-vpod.py`
  (`ROCKBOX_NATIVE_ADDONS`), `iridium-rockbox-addons` (no fallback page, like
  Get Themes/Credits/Power Off), `iridium-install` case, and
  `tools/pack-own-extensions`. Native-only check added to
  `test-wrapped-install.py` (fork with a different ABI must not get it).
- Docs: `firmware/rockbox-plugins/README.md`, `docs/EXTENSIONS.md`,
  `docs/ROCKBOX-BETTER-KEYBOARD.md`.

## Checks that passed
- `make -C firmware/rockbox-plugins test`: all 8 tests, including
  `test_better_keyboard: ok` (controls, set switch, held Center Done, held
  Previous clear, Menu leaves text, More accept/cancel, all 95 printable ASCII
  characters, font fallback, add-on entry point, buffer limit).
- `vpod-arm:latest` in `firmware/.cache/vm-slot`: built
  `build/better_keyboard.rock` 3532 B; header verified (magic, ipod6g, API
  0x66c); `nm -u` empty (no libgcc helpers).
- `python3 tools/pack-own-extensions` (8 Rockbox add-ons).
- `test-stage-forks.py`, `test-wrapped-install.py`, `test-own-extensions.sh`,
  `test-iridium-install.sh` all pass.

## Not done / not checked
- Not run in the Rockbox guest on the Y2 or on a real iPod Classic; no theme
  other than the mock was tested.
- `wifi.c`, `youtube_music.c`, `bluetooth.c` still call `rb->kbd_input()`. I
  did not switch them to `bk_input()` because their host tests script the
  native keyboard result (`mock_kbd_input`) and would need to drive tray
  actions instead; that is the next step for those screens.
- Core keyboard (rename, new playlist, database search) still uses Rockbox's
  grid unless a core patch is applied: `firmware/rockbox-patches/
  better-keyboard.patch` and `better-keyboard-rockpod.patch` add the tray in
  front of `kbd_input()` and open the old grid from More. `git apply --check`
  passes on /Users/ryan/Documents/GitHub/rockbox and rockpod; the tray code
  passed a stubbed host harness, but neither tree was compiled (no
  arm-none-eabi toolchain on the Mac or in the VM), no `rockbox.ipod` was
  built, and the patches are not in any package. Backdrop/status bar/skin
  selector styles are not drawn by the tray (plain theme fg/bg + FONT_UI).
- I did not touch the Y2 (Buffy/other session holds the lock for FM staging)
  and did not push or build a ROM zip.
