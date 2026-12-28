# Keyboard and Wi-Fi toolbar UX (2026-12-27)

Host-tested; not yet viewed on the Y2 or the Colima VM.

## What changed

- **RepriseOS Wi-Fi password screen** (`repriseOS-extensions/extensions/wifi`):
  Next now types a space, matching Better Keyboard and the original iPod
  keyboard. Select on the on-screen `Done` key finishes; Menu/Back now returns
  `KB_MENU` instead of closing the page. The keyboard tray slides away in
  eight frames (240 ms) and the stock `wifi-password-confirm` dialog then
  slides in with `Connect`, `Change Password` and `Back to List` (Connect
  first). An empty password with Menu/Back goes back to the network list after
  the tray slides away. `Change Password` raises the tray again with the
  typed text kept. The prompt now reads
  `Enter password, then press {BACK} for options`.
- **Shared RVX keyboard model** (`shared/keyboard.c`, `keyboard.h`):
  Next types a space; `KB_DONE` still fires on release from Select on the
  Done key (so the ButtonUp never leaks to media playback). Menu/Back on a
  text field reports `KB_MENU`; search fields keep the old `KB_IGNORED`
  behaviour so YouTube Music still drops its tray to the results. Added
  `KB_ANIM_FRAMES` slide-away state and `kb_leave()` with a completion
  callback. The hint row now shows `{NEXT}: space` and `{BACK}: options`.
- **Iridium menus** (`firmware/poc/iridium-entry.h`, `podium-radio.c`):
  Next inserts a space on every text field (not only live search). The
  keyboard tray now eases in on open and slides out on Select-on-Done or
  Menu/Back. The hint row shows `{NEXT}: space` and `{BACK}: options`.
  `enter_text()` returns `2` when Menu/Back is pressed. The Wi-Fi password
  flow uses that to show the existing sliding `Connect` / `Change Password` /
  `Back to List` dialog; the Wireless Audio address flow shows `Connect` /
  `Cancel`. A typed password with Select-on-Done still opens the same dialog.
- **Linux desktop keyboard** (`firmware/poc/iridium-pointer.c`): closing the
  on-screen keyboard (Menu/Back) now slides its dock down in eight frames,
  matching the existing slide-up open animation. Next already typed a space;
  the hints already said so.
- **Better Keyboard**: its sets are unchanged (space, delete, Done at the end
  of each set) and its documented Next=space, Previous=delete, Menu=close
  mechanics were already what the shared keyboard now follows.

## Tests run

- `cc -std=gnu99 -Wall -Wextra -Werror -I... wifi/test.c sets.c && /tmp/wifi-test`
  -> `wifi unit tests passed` (updated for Next=space, Menu=KB_MENU and the
  Done-key release path).
- `docker run --rm -v "$PWD":/src -w /src vpod-build sh firmware/poc/tests/test-wifi-setup.sh`
  -> `test-wifi-setup: PASS` (locked network uses Menu/Back toolbar; Next
  types a space; Change Password keeps text; Back to List returns; empty
  password returns).
- `docker run --rm -v "$PWD":/src -w /src vpod-build sh firmware/poc/tests/test-iridium-240p.sh`
  -> `test-iridium-240p: PASS` (includes the new Next-space check on Iridium
  text entry; 53 frames).
- `docker run --rm -v "$PWD":/src -w /src vpod-arm:soft sh -c 'tools/build-rvx --sdk /src/firmware/.cache/rvx-sdk-2.21.0/repriseos-rvx-sdk-2.21.0 --cross /usr/bin/arm-linux-gnueabi- /src/repriseOS-extensions/extensions/wifi'`
  -> built `repriseOS-extensions/extensions/wifi/build/wifi.rvx` (23,128
  bytes; `wifi.rvx main: text 18212, data 0, bss 19392, 448 relocations,
  preload always, 73 imports from core`; 27 translation ids).
- `cc -fsyntax-only -Wall -Wextra -Werror firmware/poc/iridium-pointer.c` and
  `iridium-youtube.c` in `vpod-build` -> clean.
- `cc -std=gnu99 -Wall -Wextra -Werror better-keyboard/test.c sets.c` ->
  `better-keyboard sets: ok`.

## Not done / limits

- No real Y2 or VM screenshot or timing run. The slide-out and toolbar
  transitions come from the existing RVX/stock dialog and `ir_dialog_at`
  animation; they still need a visual check on the player.
- `firmware/guest/classic-2.0.5/extensions/wifi.rvx`,
  `repriseOS-extensions/packages/wifi.rvx`, the package catalog hash/size and
  `firmware/guest/classic-2.0.5/MANIFEST.sha256` were not replaced (parent
  packaging step) - the new build is in `extensions/wifi/build/wifi.rvx`.
- `iridium-pointer.c` slide-out compile-checked only; not run under X11.
- `podium-conduit.c` text entry (onboarding name, search) gets Next=space
  through `ir_entry_key`, but its Menu/Back still cancels the field by design;
  no Iridium menu toolbar was added there.

## Rebuild of the packaged extensions (2026-12-28)

The shared keyboard and Wi-Fi changes above were built into the extension
packages after this note was written, so the "not replaced" limit is closed:

- `repriseOS-extensions/extensions/wifi/build/wifi.rvx` and
  `repriseOS-extensions/extensions/youtube-music/build/youtube-music.rvx` were
  rebuilt with `tools/build-rvx` (SDK 2.21.0, `vpod-arm:soft`,
  `arm-linux-gnueabi-`); both Makefiles include `../shared/keyboard.c`.
- Copied into `firmware/guest/classic-2.0.5/extensions/` and
  `repriseOS-extensions/packages/`:
  `wifi.rvx` 23,136 bytes, sha256
  `e020db1a267aa9c63402678d3af9707a8bf4a35a09b01b78ad6b68e01fab5f5b`;
  `youtube-music.rvx` 35,352 bytes, sha256
  `7015ffc0e4fd57c33b7ac00963bd0a64921a848ddd9143b8d10d781f86c2cccd`.
- `firmware/guest/classic-2.0.5/REPRISE-VERSION` extension digests and
  `MANIFEST.sha256` lines (including the `REPRISE-VERSION` digest) updated;
  `tools/classic-inputs` prints `35 files ok`.
- `usb-sync-charge.rvx` (2,896 bytes, sha256 `f8b9ad85e37d...`) was already
  built from `firmware/rvx/usb-sync-charge/main.c` and matched the catalog, so
  it was not rebuilt. Better Keyboard has its own keyboard source and its
  guest copy is unchanged.
- `python3 tools/pack-own-extensions` regenerated `repriseOS-extensions/packages/`
  (12 extensions, 9 Rockbox add-ons); every catalog SHA-256 and size matches
  its file.
- Tests: `test-own-extensions.sh`, `test-get-more-menu.sh`,
  `test-iridium-install.sh`, `test-onboarding-offline.sh` and
  `test-classic-inputs.sh` passed in `vpod-build`. `test-extension-catalog.sh`
  and `test-reprise-update-sh.sh` passed in `debian:bookworm` with
  curl, zip and gcc installed (`vpod-build` has no curl or zip, so those two
  could not run there). Not run on a Y2 or the classic.

## One-pass strip draw (2026-12-28)

`kb_draw_tray()` in `shared/keyboard.c` now draws the whole strip in one pass:
a key is drawn only when its whole label (text or arrow sign) fits inside the
strip window, so nothing is ever drawn past the strip ends and the 1 ms
`strip_again` redraw of clipped edge keys is gone. The trade-off is that a
label that would be half past the strip end is not shown until it fits whole;
the selected key always fits through the existing scroll logic.

Both extensions that link the shared keyboard were rebuilt with SDK 2.21.0 in
`vpod-arm:soft` and copied to `firmware/guest/classic-2.0.5/extensions/` and
`repriseOS-extensions/packages/`:

- `wifi.rvx` 22,988 bytes, sha256
  `97e0513f84a7a751ce1e5bbf23737358dd1ef6fbd1b984b19a123683174ece84`
- `youtube-music.rvx` 35,204 bytes, sha256
  `14ca37bc20b4d3cc9f0d94c1a85de821369a5f653a356458f786159e3be01817`

`REPRISE-VERSION`, `MANIFEST.sha256` and `repriseOS-extensions/packages` were
updated to match (commit `2a821d35`); `tools/classic-inputs` prints 35 files
ok. `test-wifi-setup.sh`, `test-own-extensions.sh`, `test-usb-cable-ask.sh` and
test-usbd-guest-ask.sh pass in Docker. The new strip was not viewed on a Y2 or a
rig.
