# vPod for generic Linux desktop

Standalone Linux desktop host for the shared iPod Classic machine
(`firmware/runner`). Provides a borderless anodized Classic simulator shell,
click wheel input, system selector, emulation mode toggle, ALSA/PipeWire audio
output, folder-to-iTunesDB sync, and capability-gated host extensions.

## Build and run

Zero external GUI dev headers are required for the portable core build:

```sh
make -C platform/linux test
```

For the windowed SDL2 desktop host (recommended when `libsdl2-dev` is
installed):

```sh
make -C platform/linux USE_SDL2=1
VPOD_RUNNER=./runner VPOD_BODY=firmware/guest/classic-2.0.5/reprise.bin \
    VPOD_DISK=disk.img ./platform/linux/vpod-host
```

## Features and controls

- System selector pill: **RepriseOS** (default), OSOS, Rockbox, PodBox, RockPod.
- Mode toggle pill: **Performance** (augmented, default) vs **Accurate**
  (`VPOD_MODE=performance|accurate`, `VPOD_CLASSIC_RAM_MB=96|64`).
- Audio output: `AUDIO_OUT=-` piped to `pw-cat` (PipeWire) or `aplay` (ALSA),
  adapting sample rate and gain from `IPE1` events.
- Input: click wheel drag (`q`/`e`), ring sectors (`M`/`B`/`F`/`P`), center
  Select (`\n`/`0`), mouse wheel, and keyboard `W/A/S/D`, arrows, Enter, Space,
  Backspace/Escape.
- Extension & sync hooks: `--sync SRC MNT`, `--youtube VERB [ARG]`,
  `--get-more VERB [ARG]`. Absent hardware (FM radio, raw USB gadget) stays
  inactive.

## Engine

On x86_64 and arm64 Linux hosts the portable interpreter (`interp.c`) is the
current engine. On 32-bit ARM Linux hosts the existing ARM32 native/JIT path
is available when the host permits executable guest mappings.

## Verified on 2026-12-29

- Compiled and passed `./vpod-host --self-test` in Docker `vpod-build:latest`
  and `vpod-arm:latest` (`aarch64` + `arm-linux-gnueabihf-gcc`).
- Not verified live: SDL2 GUI window display under Wayland/X11, PipeWire/ALSA
  audio playback, and interactive mouse/keyboard input on a Linux desktop.
