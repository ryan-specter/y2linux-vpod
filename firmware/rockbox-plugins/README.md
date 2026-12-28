# Native Rockbox plugins for iPod Classic (`ipod6g`)

This directory builds standalone Rockbox 4.0 plugins for the iPod Classic (`ipod6g`) guest:

| Plugin | Purpose |
| --- | --- |
| `wi-fi.rock` | Toggle Wi-Fi, scan networks, join open/saved/WPA networks, forget saved profiles |
| `bluetooth.rock` | Toggle Bluetooth, scan devices, pair/connect/disconnect/forget devices, switch audio output |
| `youtube_music.rock` | Sign in with device code (shared with Iridium and RepriseOS via `/data/iridium/youtube-auth.json`), browse Liked Music and playlists, search, and queue downloads |
| `power_off.rock` | Asks, shows Powering Off, then asks the host to stop the guest, unmount, and turn the Y2 off |
| `report_bug.rock` | Report a Bug: QR code for the issue tracker and a second page for Discord with the short address and `Rockbox <version>`; Center or the wheel turns the page, Menu leaves |
| `better_keyboard.rock` | Better Keyboard: a themed keyboard tray with the RepriseOS sets (abc, ABC, 123), lowercase `space`, `delete`, `Done` and a `More` key that opens Rockbox's own full keyboard. `bk_input()` in `better_keyboard.h` takes the same arguments as `kbd_input()`; `wi-fi.rock` and `youtube_music.rock` call it for passphrases and searches |
| `fm_radio.rock` | FM Radio: a full-screen radio GUI in the current Rockbox theme's colours and font. It tunes the Y2 tuner and controls host FM audio while Rockbox keeps running, shows frequency, RDS, signal and stereo, and falls back to Iridium's Classic Radio screen on an older host |

## Design contract

- **Zero custom drawing.** These plugins render through Rockbox's own themed UI API (`gui_synclist_*`, `do_menu`, `kbd_input`, `splash` / `splashf`, `gui_syncyesno_run`), with no custom LCD calls, colours, fonts, or bitmaps, so they match whatever theme the owner selects. The exceptions use only the current theme's foreground and background colours and its font: `report_bug.rock` draws its QR modules with `lcd_fillrect`; `better_keyboard.rock` draws its tray with `lcd_putsxy` (the selected key is a foreground bar with a background-coloured label), `lcd_fillrect` and `lcd_setfont` (built-in fixed font only if a large theme font cannot fit eight keys a row). Its sets come from `repriseOS-extensions/extensions/better-keyboard/sets.c`, compiled in unchanged. Controls: wheel moves, Center types (holding it does nothing more), Play/Pause changes set, Next finishes, Previous deletes (held, clears), Menu leaves without a change; every set has a space key; `More` in `123` calls `rb->kbd_input()` on Rockbox's own keyboard.
- **Shared Linux backend.** Every action invokes the runner's `0x101` data hypercall (`UDF 0xe7f600f5`, `docs/GUEST-MENUS.md`), which executes `podium-radio-ctl` or `iridium-youtube-ctl` on the host and returns tab-separated text.
- **Job progress without a freeze.** Bluetooth scans and connects and Wi-Fi scans and joins start host jobs (`0x101` ops 29 and 30). The plugin polls them while updating Rockbox's own `splash_progress` page, so the guest stays responsive and Menu/Back cancels the job. Older bridges without job ops fall back to the synchronous call. YouTube Music downloads show a clear "Y2 is downloading" splash for the queued track.
- **Exact Rockbox 4.0 ABI.** Headers target `ipod6g` (`TARGET_ID = 71`, `PLUGIN_API_VERSION = 273`, load address `0x0bdfc000`, `sizeof(struct plugin_api) = 0x66c`), verified at compile time with `_Static_assert` in `rb_api.h`. Building standalone here matches the shipped Rockbox 4.0 `ipod6g` archive without needing the full firmware build tree.

## Build, test, and verify

Host unit tests (native C compiler, mocked `rb_plugin_api` and `rb_radio_trap`):

```sh
cd firmware/rockbox-plugins
make clean && make test
```

ARM cross-build and header verification (requires `arm-linux-gnueabihf-gcc`, or override `ARM_PREFIX=arm-none-eabi-`):

```sh
cd firmware/rockbox-plugins
make rocks verify
```

Copy the built binaries (`build/wi-fi.rock`, `build/bluetooth.rock`, `build/youtube_music.rock`, `build/report_bug.rock`, `build/better_keyboard.rock`, `build/fm_radio.rock`) into `/.rockbox/rocks/apps/` on the player's vPod drive (or `/.rockbox-ipod6g/rocks/apps/` for the Classic Rockbox profile). `fm_radio.rock` is for stock Rockbox 4.0 (ipod6g ABI); RockPod uses plugin API 280 and PodBox 26.12.19 has no plugin loader, so those forks reach FM Alt from the Quick Menu instead.

## FM Radio

`fm_radio.rock` appears under **Plugins > Applications** as **FM Radio**. It
draws a full-screen radio panel in the owner's Rockbox theme colours and
current font (with the fixed font only if the theme font is too wide), and
controls the Y2 tuner through hypercall `0x101` while Rockbox keeps running:

- wheel: tune in 100 kHz steps
- Select: tuner and host FM audio on/off
- Left: seek down; hold Select: seek up
- Menu: stop the radio and exit

The host contract is `fm-state` (46), `fm-power` (51), `fm-tune` (52),
`fm-seek` (53), `fm-audio` (56) and RDS (57); the runner also accepts the
optional scan/station ops 54/55. The display shows the frequency, RDS station
name and RadioText, signal bars, dBm and stereo/mono, with the theme's
foreground/background colours. Without a 3.5 mm plug (the cable is the antenna)
it shows "FM radio needs 3.5 mm headphones"; without a tuner "No FM tuner was
found". On an older host that lacks the tuning ops, it falls back to `fm-open`
(48), which asks the front end to run Iridium's Classic Radio screen instead.

Stock Rockbox 4.0 for `ipod6g` has no native Radio screen: `ipod6g.h` keeps
`CONFIG_TUNER IPOD_REMOTE_TUNER` commented out, the 4.0 zip has no
`radio.rock`, and `apps/radio/radio.c` and `apps/iap/iap-lingo7.c` compile only
when `CONFIG_TUNER` is set. A custom Rockbox build could enable that tuner
driver (the cached source carries `iap-lingo7.c`), but this package does not
patch Rockbox or change its update path.

## Notes

- On `iPod Video` (`PP502x`), the runner currently answers hypercall `0x101` with `-1` (`No radio control`); each plugin handles that cleanly without crashing.
- If the host `podium-radio-ctl` script does not yet implement `audio-routes` / `audio-route`, `bluetooth.rock` shows `"No audio routes"` when **Audio Output** is selected.
- Large reply buffers live in `.bss` (not on the plugin stack), and code avoids integer `/` and `%` so the binaries link freestanding with zero libgcc helpers. Host job numbers are formatted without division for the same reason.
