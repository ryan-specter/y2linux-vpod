# vPod for Linux desktops (Plasma, GTK, X11 and Wayland)

Standalone Linux desktop host for the shared iPod Classic machine
(`firmware/runner`). It renders the anodized Classic shell around the
guest's 320x240 RGB565 frames, sends the shared key-byte contract to the
runner, handles audio output, folder-to-iTunesDB sync, and capability-gated
host extensions.

## Build and run

The portable headless build has no external GUI headers:

```sh
make -C platform/linux test
```

Build the windowed SDL2 desktop host when `libsdl2-dev` (or Homebrew SDL2) is
installed:

```sh
make -C platform/linux USE_SDL2=1
VPOD_RUNNER=./runner VPOD_BODY=firmware/guest/classic-2.0.5/reprise.bin \
    ./platform/linux/vpod-host
```

`USE_SDL2=1` uses `sdl2-config` or `pkg-config sdl2`. For a non-standard
prefix: `make USE_SDL2=1 SDL2_CFLAGS=... SDL2_LIBS=...`.

## Drive: folder as FAT32 (default)

The guest's iPod drive is a host folder, not a disk image:

- Default folder: `~/Music/vPod`
- Override: `VPOD_FOLDER=/path/to/folder` or `--folder /path/to/folder`
- The folder is passed to the runner as `VDISK`; the guest sees a FAT32
  volume whose total and free space match the filesystem holding that folder
  (use MicroSD root directly where the platform supports it).
- `VPOD_DISK=/path/to/disk.img` keeps the legacy image-disk fallback only when
  that regular file already exists.
- `--sync SRC MNT` copies MP3/M4A files into the folder's `iPod_Control` tree
  and adds them to `iTunesDB` when the library tools are available.

## Theme, materials and hold switch

The host detects the desktop's theme and cross-fades the iPod materials over
220 ms:

- GTK: `GTK_THEME`, `~/.config/gtk-3.0/settings.ini` and `gtk-4.0` (including
  `gtk-application-prefer-dark-theme`), then `gsettings` `color-scheme` and
  `gtk-theme`.
- Plasma: active `ColorScheme` via `kdeglobals` / `kreadconfig5/6`, plus
  `[Colors:Window] BackgroundNormal` luminance when the scheme name is
  neutral (for example plain Breeze).
- Override with `VPOD_THEME=light|dark` (`auto` follows the desktop).

Light mode uses light glass/body/wheel materials and dark text. Dark mode uses
dark glass/body/wheel materials and light text. The center Select button uses
the same glass material slots as the toolbar and window surface, so it
switches with the theme instead of staying dark in light mode.

The hold switch is a pill at the left of the toolbar with a readable label in
both themes and a warm orange track when locked. Clicking it (or pressing `H`)
sends the runner's hold toggle and stops wheel input reaching the guest.

## Controls

- Click wheel drag: absolute capacitive pad position (`@xx`, 0..119 clockwise
  from 12 o'clock) with touch lift (`&`). Small back-and-forth thumb wiggles
  cross the guest wheel dead zone and move focus between adjacent items.
- Clicking a wheel sector presses Menu / Next / Play / Prev; pressing the
  center selects. A drag that starts on a sector becomes wheel input, not a
  ring-button click.
- Trackpad/mouse wheel, and `W`/`S` or Up/Down, send one discrete detent per
  event. Key repeat is ignored, so one key press moves one item.
- `A`/`D` or Left/Right: previous/next; `Enter`: select; `Space`: play/pause;
  `Backspace`/`Escape`: Menu/Back; `H`: hold switch; `Q`: quit.
- Right-click anywhere (or press `F10`) to open the in-window **Quick Menu**
  (Resume, Switch System, Mode: Performance/Accurate, Hold, Theme: Light/Dark,
  Developer Menu in Store builds, Quit).
- Drag the glass toolbar to move the borderless window; `X` closes it.
- System selector pill cycles RepriseOS / OSOS / Rockbox / PodBox / RockPod
  (Rockbox-family only when `VPOD_STORE_BUILD=1` / `STORE_BUILD=1`, showing the
  `"Rockbox UI Simulator"` title and Developer Menu); mode pill switches
  Performance / Accurate (`VPOD_EMU_MODE=performance|accurate` + `VPOD_MODE`).
- `EVENT_BACKLIGHT` keeps desktop simulated backlight at 100% and draws a
  `BACKLIGHT LOW` hint when guest backlight is `<= 8/32`.

## Engine

On x86_64 and arm64 Linux hosts the shared runner selects the host JIT where
permitted or falls back to the portable interpreter (`interp.c`). On 32-bit ARM
Linux hosts the existing ARM32 native/JIT path is available when the host
permits executable guest mappings.

## Verification

- Built and passed `./vpod-host --self-test` with `-Wall -Wextra -Werror` on
  macOS `clang`, Docker `vpod-build:latest` (`gcc`), and Docker `vpod-arm:latest`
  (`arm-linux-gnueabihf-gcc`) for default, `VPOD_THEME=light`, `VPOD_THEME=dark`,
  and `VPOD_STORE_BUILD=1` (covering palette contrast, left-toolbar Hold layout,
  absolute wheel angle mapping, folder-drive resolution, Quick Menu overlay
  rendering/toggling, store-build filtering, and safe sync arg validation).
- Not verified live on a Linux desktop in this pass: Wayland/X11 live SDL2
  window materials and PipeWire/ALSA playback still need a run on a Linux
  desktop.
