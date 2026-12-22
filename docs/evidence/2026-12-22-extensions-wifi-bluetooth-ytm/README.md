# Wi-Fi, Bluetooth and YouTube Music inside RepriseOS (Freebuff, 2026-12-22)

## Changes

- `repriseOS-extensions/extensions/wifi/main.c`: secured Wi-Fi networks now open
  the guest click-wheel keyboard (`shared/keyboard.c`) inside RepriseOS instead
  of calling `radio_menu(2)`. Done joins the network with the typed key, wipes
  it, pops the keyboard and pushes an iPod dialog (`wifi-result`) that says
  "Connected" or "Couldn't Join" with the reason. No "open Iridium" redirect.
- `wifi/translations/en.toml`: added `ok = "OK"` for the result dialog button.
- `repriseOS-extensions/extensions/bluetooth/main.c`: already stays inside
  RepriseOS with list + `RV_SCREEN_DIALOG` (connect/disconnect/forget); no
  redirect call. Not changed.
- `youtube-music`: extension already uses `RADIO_OP_YTM_*` and `RV_SCREEN_DIALOG`;
  no change needed in this pass. Claude's `35aa97fb` tool fixes are in the tree.
- `firmware/runner/s5l8702.c` and `firmware/runner/classic.c`: op 23 (Liked
  Music) timeout raised to 20 s, same as ops 24, 25, 27.
- Rebuilt `.rvx` packages and copied into
  `firmware/guest/classic-2.0.5/extensions/`: `wifi.rvx` (9220 B, was 6948),
  `youtube-music.rvx` (8316 B, was 8252), `bluetooth.rvx` (5964 B, identical to
  the existing tracked file).

## Tests and build

Host tests (Mac, ASAN/UBSAN, from `repriseOS-extensions/Makefile` flags):

- `wifi unit tests passed`
- `bluetooth unit tests passed`
- `youtube-music unit tests passed`

RVX build (VM Ubuntu 24.04, SDK 2.21 cached, `python3` 3.12, arm-elf-eabi GCC):

| Extension | Result | Text | BSS | Data |
| --- | --- | --- | --- | --- |
| wifi | rc 0, 9220 B | 6392 | 10332 | 0 |
| bluetooth | rc 0, 5964 B | 3556 | 12464 | 0 |
| youtube-music | rc 0, 8316 B | 6480 | 19596 | 0 |

Full build logs are `build-wifi.log`, `build-bluetooth.log`,
`build-youtube-music.log` in this folder. Translation warnings are pre-existing
(literal strings from the old code); build uses `-Werror` and succeeded.

## Not checked

- No emulator screenshots of the new Wi-Fi password / result screens were
  captured: the new package was not run inside RepriseOS before the 21:15Z
  deadline. The code compiles and host tests pass; screen visuals are unverified.
- Typing uses `shared/keyboard.c` (the guest click-wheel keyboard), not the
  system Music > Search keyboard. SDK 2.21 exposes no API to open that system
  screen; drawing it from firmware bitmaps is still open.
- Bluetooth and YouTube Music screens were not changed or re-captured.
- No Y2 run, no live Wi-Fi join, no sign-in/list size check on hardware; the
  8192-byte reply limit check was source review, not a measured 50-song reply.
