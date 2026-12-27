# Better Keyboard for Rockbox

`better_keyboard.rock` (Plugins > Applications on Rockbox 4.0 for iPod Classic,
`ipod6g`) is the Rockbox counterpart of the RepriseOS Better Keyboard extension.
It sits in `firmware/rockbox-plugins/` with the other native add-ons.

## What it does

- Shows a keyboard tray with the same sets and words as the RepriseOS extension:
  `abc`, `ABC` and `123` (digits first, then every sign). The sets come from
  `repriseOS-extensions/extensions/better-keyboard/sets.c`, compiled in
  unchanged, so the two keyboards cannot drift apart.
- Draws only in the current Rockbox theme's colours and font: the selected key
  is a foreground bar with a background-coloured label, the other keys use the
  theme foreground on its background. A large theme font that cannot fit eight
  keys a row falls back to Rockbox's built-in fixed font, so no label is cut.
- Keeps the wide keys in lowercase: `space`, `delete`, `Done`. The last key of
  `123` is `More`.
- `More` opens Rockbox's own full keyboard (`rb->kbd_input()`) with the text so
  far, so every character Rockbox has is still available. Accepting that
  keyboard finishes with its text; cancelling it returns to the tray with the
  text unchanged.

## Controls

| Button | Action in the tray |
| --- | --- |
| Wheel | Move one key per click (stops at both ends) |
| Center | Type the selected key (holding it does nothing more) |
| Play/Pause | Change the set: abc → ABC → 123 → abc |
| Next | Finish, the same as `Done` |
| Previous | Delete one character; held (a quick repeat), clear all |
| Menu | Leave without a change |

Every set has its own space key. Rockbox's keyboard button map
(`CONTEXT_KEYBOARD`, `apps/keymaps/keymap-ipod.c`) sends these as
`ACTION_KBD_UP/DOWN/SELECT/DONE/RIGHT/LEFT/ABORT`; the Center release is
`ACTION_KBD_MORSE_SELECT` whatever the Morse setting is.

## Use from other plugins

`better_keyboard.h` declares:

```c
int bk_input(char *text, int size, const char *title);
```

It takes the same arguments as Rockbox's `kbd_input()`: `text` is the initial
text and receives the result on return 0; `size` is the buffer size in bytes
including the terminating NUL; `title` is the heading. It returns -1 when Menu
is pressed and leaves `text` unchanged.

## Use in our Rockbox add-ons

`wi-fi.rock` and `youtube_music.rock` link `better_keyboard.c` with
`-DRB_BETTER_KEYBOARD_LIBRARY` and call `bk_input()` for Wi-Fi passphrases and
YouTube Music searches, so those screens open the theme-decorated Better
Keyboard tray instead of Rockbox's original keyboard grid. Bluetooth has no
text input.

## What is not done yet

- The core keyboard (`apps/recorder/keyboard.c`, used by rename, new playlist
  and database search) still opens Rockbox's original grid until the core patch
  is applied. The patches are in `firmware/rockbox-patches/`:
  `better-keyboard.patch` (rockbox) and `better-keyboard-rockpod.patch`
  (rockpod). `git apply --check` passes on both trees and the tray code passed
  a stubbed host harness, but no `rockbox.ipod` was rebuilt with it yet, and
  the patch is not in any package. See `firmware/rockbox-patches/README.md`.

## Checks

- Host: `make -C firmware/rockbox-plugins test` — `test_better_keyboard: ok`
  covers every control, set switching, the lowercase wide keys, Next finishing
  without a space, held Center typing once without finishing, held Previous,
  Menu leaving the caller's text unchanged, More with accept and cancel, the
  `size` limit, all 95 printable ASCII characters, the font fallback and the
  add-on entry point.
- ARM: `build/better_keyboard.rock` built in `vpod-arm:latest` with
  `arm-linux-gnueabihf-gcc`; 3408 bytes, Rockbox 4.0 ipod6g header verified
  (`api 0x66c`), no undefined symbols (no libgcc calls).
- Not checked: running the add-on in the Rockbox guest on the Y2 or on a real
  iPod Classic; any theme other than the default.
