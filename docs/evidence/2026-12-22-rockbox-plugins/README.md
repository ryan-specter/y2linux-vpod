# Rockbox 4.0 (`ipod6g`) Native Plugin End-to-End Verification

Date: `2026-12-22`
Environment: Colima Linux VM running `/home/ryan.guest/usbrig/runner-host.audiofix` with Rockbox 4.0 (`ipod6g`) and stub `0x101` backend scripts (`VPOD_RADIO_CTL`, `VPOD_YOUTUBE_CTL`).

![Side-by-side contact sheet of all three plugins in cabbiev2 and rockbox_failsafe](contact-sheet.png)

## Built plugin binaries and ABI headers

All three plugins target Rockbox 4.0 `ipod6g` (`magic=0x526f634b`, `target_id=71`, `model=0`, `api_version=273`, `load_addr=0x0bdfc000`, `entry_point=0x0bdfc01c`, `api_size=0x66c`). Symbol addresses verified with `nm` on the matching `.elf` files confirm `rb` sits in `.data` (`D`) strictly below `plugin_bss_start` (`B`).

| Binary | Size (B) | MD5 | `api_ptr` (`rb`, `.data`) | `plugin_bss_start` | `end_addr` |
| --- | ---: | --- | --- | --- | --- |
| `bluetooth.rock` | 9,824 | `637c097b664b46e960a1e7609c1eac97` | `0x0bdfe590` | `0x0bdfe660` | `0x0be015b8` |
| `wi-fi.rock` | 10,104 | `ab9d5dd4fd03d401d4eed65e84500a9c` | `0x0bdfe6d8` | `0x0bdfe778` | `0x0be010b0` |
| `youtube_music.rock` | 10,424 | `841d8871a944312e9517ff62764c16da` | `0x0bdfe818` | `0x0bdfe8b8` | `0x0be0ab20` |

### Bug caught during first emulator pass

The initial build (`5ae1fd200ba73b6a08c991308cc0b31c` / `9271273a69f416884a1425cc4bf4f44f` / `24d4fd3121a39ddc0a2eeb179a18f5ed`) declared `const struct rb_plugin_api *rb;` uninitialized in `firmware/rockbox-plugins/rb_crt0.c`, which placed `rb` at `plugin_bss_start`. Rockbox's loader wrote `*header.api`, then `plugin__start()` zeroed `.bss` via `rb->memset(...)`, clearing `rb` to `NULL` before `rb->commit_dcache()`, crashing with:

```text
cpu: cannot interpret 00000000 at pc e1a00000 (no model)
```

Moving `rb` into `.data` (`__attribute__((section(".data"), used)) = NULL`) resolved the crash across all three plugins.

## Rig setup and commands

A 512 MiB FAT32 drive image (4 KiB sectors, 1 sector/cluster, MBR partition 2 at 512-byte sector `32768` / offset `16777216`) was populated with `.rockbox` copied to both `.rockbox-ipod6g/` and `.rockbox/`, and the three `.rock` files copied to `.rockbox-ipod6g/rocks/apps/`, `.rockbox/rocks/apps/`, and the root as `01-bluetooth.rock`, `02-wi-fi.rock`, and `03-youtube_music.rock`.

Each theme's `config.cfg` appended:

```text
start in screen: files
backlight timeout: on
backlight timeout plugged: on
backlight on button hold: no
first keypress enables backlight only: no
brightness: 20
```

(`backlight timeout: off` left `bl=0` in Rockbox 4.0 `ipod6g`, suppressing screen redraws on wheel/key events even while keyclicks played; `backlight timeout: on` with `brightness: 20` kept `bl=10` and rendered every frame live.)

Runner launch command pattern (no `PODIUM_USB_CABLE=1`):

```sh
env RUNNER_TMP=/mnt/lima-colima/rb-plugins-rig/tmp/ \
    VPOD_MACHINE=classic \
    VPOD_CLASSIC_RAM_MB=96 \
    ROCKBOX_ROOT=.rockbox-ipod6g \
    DISK_WRITE=1 \
    PODIUM_DISK_VIEW=1 \
    PODIUM_DISK_BYTES=$(cat /mnt/lima-colima/rb-plugins-rig/view/rockbox-view.size) \
    DISK_EXTENTS=/mnt/lima-colima/rb-plugins-rig/view/rockbox.extents \
    VPOD_RADIO_CTL=/mnt/lima-colima/rb-plugins-rig/stubs/stub-radio-ctl \
    VPOD_YOUTUBE_CTL=/mnt/lima-colima/rb-plugins-rig/stubs/stub-youtube-ctl \
    timeout 600 /home/ryan.guest/usbrig/runner-host.audiofix \
    firmware/.cache/rockbox/ipod6g/rockbox.bin \
    /mnt/lima-colima/rb-plugins-rig/view/rockbox-view.img
```

Input timing notes:
- Short Select (`C`, sleep `0.08`, `c`) opens plugins cleanly (`MIN_WHEEL_PRESS_US` is 60 ms in `firmware/runner/s5l8702.c:4455`); longer holds open Rockbox's Context Menu.
- `B`/`b` (Left) sends `RB_ACTION_STD_CANCEL` to return/exit.
- Small wheel sweeps (`@10`, `@13`, `@16`, `&`) step exactly 1 list row.

## Captured screenshots

All PNGs are native 320x240 captures from `frames.fifo` (`IPF1` RGB565 stream), visually inspected before selection.

### Theme 1: `cabbiev2` (dark `#000000`, gold gradient bar, `15-Adobe-Helvetica.fnt`, tango icons)

| File | Capture frame | Screen verified |
| --- | --- | --- |
| `cabbiev2-bluetooth-list.png` | `frame-0020.ppm` (`seq=85`) | Bluetooth main list after `bt-scan`: `Bluetooth: AirPods Pro`, `AirPods Pro [Connected]`, `Sony WH-1000XM5 [Paired]`, `JBL Flip 6` |
| `cabbiev2-bluetooth-menu.png` | `frame-0026.ppm` (`seq=150`) | Audio Output `do_menu` after `audio-routes`: `Speaker`, `* AirPods Pro` |
| `cabbiev2-wifi-list.png` | `frame-0056.ppm` (`seq=534`) | Wi-Fi list after `wifi-scan`: `Wi-Fi: HomeNet (192.168.1.42)`, `HomeNet [Connected]`, `CafeWiFi [Saved]`, `Studio-5G [Lock -64 dBm]`, `GuestOpen [Open -71 dBm]` |
| `cabbiev2-wifi-kbd.png` | `frame-0060.ppm` (`seq=538`) | Native Rockbox `kbd_input` opened by selecting secured unsaved `Studio-5G` |
| `cabbiev2-ytm-main.png` | `frame-0036.ppm` (`seq=296`) | YouTube Music main screen: `Account: Ryan`, `Liked Music`, `Playlists`, `Search` |
| `cabbiev2-ytm-playlists.png` | `frame-0040.ppm` (`seq=300`) | Playlists screen: `Road Trip (12)`, `Late Night Synth (8)` |
| `cabbiev2-ytm-tracks.png` | `frame-0042.ppm` (`seq=302`) | Tracks screen for `Road Trip`: `Midnight City - M83`, `Nightcall - Kavinsky`, `Resonance - HOME` |

### Theme 2: `rockbox_failsafe` (light blue-grey `#B6C6E5`, black text, inverse bar, system bitmap font)

| File | Capture frame | Screen verified |
| --- | --- | --- |
| `failsafe-bluetooth-list.png` | `frame-0015.ppm` (`seq=34`) | Bluetooth main list rendered in `rockbox_failsafe` |
| `failsafe-wifi-list.png` | `frame-0026.ppm` (`seq=55`) | Wi-Fi list after `wifi-scan` rendered in `rockbox_failsafe` |
| `failsafe-ytm-main.png` | `frame-0033.ppm` (`seq=74`) | YouTube Music main screen rendered in `rockbox_failsafe` |
| `failsafe-ytm-playlists.png` | `frame-0037.ppm` (`seq=78`) | Playlists screen rendered in `rockbox_failsafe` |

Note: `rockbox_failsafe.cfg` does not clear `iconset:`, so theme icons from the previous default remained visible alongside the built-in system font, inverse bar, and `#B6C6E5` background.

## Hypercall `0x101` round-trip log (`calls.log`)

23 total stub invocations logged across both themes ([calls.log](calls.log)):

- **`cabbiev2` (14 calls):** `bt-state` (2), `bt-list` (2), `bt-scan 8` (1), `audio-routes` (1), `auth-state` (1), `playlists` (1), `playlist PL_FAV` (1), `wifi-state` (2), `wifi-saved` (2), `wifi-scan` (1).
- **`rockbox_failsafe` (9 calls):** `bt-state` (1), `bt-list` (1), `wifi-state` (2), `wifi-saved` (2), `wifi-scan` (1), `auth-state` (1), `playlists` (1).

```text
20:42:21 radio bt-state
20:42:21 radio bt-list
20:43:02 radio bt-scan 8
20:43:02 radio bt-state
20:43:02 radio bt-list
20:43:34 radio audio-routes
20:44:17 youtube auth-state
20:44:43 youtube playlists
20:44:45 youtube playlist PL_FAV
20:45:52 radio wifi-state
20:45:52 radio wifi-saved
20:46:06 radio wifi-state
20:46:06 radio wifi-saved
20:46:06 radio wifi-scan
20:47:03 radio bt-state
20:47:03 radio bt-list
20:47:19 radio wifi-state
20:47:19 radio wifi-saved
20:47:23 radio wifi-state
20:47:23 radio wifi-saved
20:47:23 radio wifi-scan
20:47:28 youtube auth-state
20:47:31 youtube playlists
```

## Fault check (`run.log`)

Pattern checked: `fatal|data abort|incompat|wrong model|cannot interpret|panic` (case-insensitive).

- `run-cabbiev2.log`: **0 faults** (only the expected startup banner noting no retail firmware `']ih['` header exists on the Rockbox-only rig disk).
- `run-failsafe.log`: **0 faults** (same startup banner only).

## Not verified

- Emulator + stub backends (`stub-radio-ctl`, `stub-youtube-ctl`) only — not tested against live `podium-radio-ctl` or `iridium-youtube-ctl`.
- Not executed on the physical Y2 device (no camera frame or microphone recording).
- Not tested side-by-side with a real iPod Classic (emulator framebuffer captures only).
- Mutating actions (`wifi-join`, `wifi-forget`, `bt-connect`, `bt-disconnect`, `bt-forget`, `bt-power`, `wifi-power`, `audio-route`, `download`, `auth-begin`, `auth-poll`, `auth-logout`, `search`, `Liked Music`) were not clicked through in the emulator.
- `cabbiev2` `gui_synclist` screens use a black background with no top statusbar inside the plugin list itself (as rendered by Rockbox's `gui_synclist_draw` without `sbs`), whereas `do_menu` drew the backdrop and statusbar.
