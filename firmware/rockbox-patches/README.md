# Rockbox core patches

Patches kept here are against the Rockbox source trees beside this repository
(this machine: `/Users/ryan/Documents/GitHub/rockbox`, v4.0-final, and
`/Users/ryan/Documents/GitHub/rockpod`). Both trees stay untouched; the patches
are applied only when a changed `rockbox.ipod` is built on purpose.

## `better-keyboard.patch` (rockbox) / `better-keyboard-rockpod.patch` (rockpod)

Makes the core keyboard (`apps/recorder/keyboard.c`, `kbd_input()`, Rockbox
4.0 at line 452, rockpod at line 409) show the Better Keyboard tray first:

- The tray has the RepriseOS sets (`abc`, `ABC`, `123`): lower-case letters,
  capitals, then digits and every sign. The wide keys read `space`, `delete`,
  `Done`; the last key of `123` is `More`.
- It draws with `global_settings.fg_color`/`bg_color`, `FONT_UI` (falling back
  to `FONT_SYSFIXED` only if a large theme font cannot fit eight keys a row),
  `lcd_putsxy`, `lcd_fillrect` and the selected key as a foreground bar with a
  background-coloured label. It uses `CONTEXT_KEYBOARD` actions only.
- Wheel moves one key per click, Center types (held 0.6 s finishes), Play/Pause
  changes the set, Next types a space, Previous deletes (a quick repeat, i.e.
  held, clears), Menu leaves without a change (returns -1 and shows Cancel).
- `More` returns to `kbd_input()`, which then opens Rockbox's original
  keyboard grid (`kbd_grid()`, the old `kbd_input()` body) with the text so far;
  accepting or cancelling that grid finishes as before.
- Non-colour targets keep the old grid unchanged: the tray and the new
  `kbd_input()` are inside `#if defined(HAVE_LCD_COLOR)`.

### Checked

- `git apply --check` passes on both trees (`rockbox` and `rockpod`).
- The tray code was compiled and exercised on the host in a stubbed harness
  (`/tmp/bk_core/harness.c`, not kept in the repo): types every printable ASCII
  character, set switching, the lowercase wide labels, space/delete/clear,
  held Center Done, Menu leaving the text unchanged, More handing the text
  back, and the theme-colour selection drawing.

### Not checked

- It has not been compiled inside Rockbox (no `arm-none-eabi` compiler on this
  Mac or in the Colima VM), and no `rockbox.ipod` with this patch was built.
- Not tried on the Y2 or on a real iPod Classic. Backdrop, status bar and the
  skin's gradient selector are not drawn by the tray: it uses the theme's
  plain foreground and background colours and, on a theme whose status bar is
  visible, the tray may draw under it.
- The patch is not shipped in any package. A changed core must stay switchable
  and its GPL source must go with the binary.
