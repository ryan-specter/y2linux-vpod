# Gemini Voice, AI Assistant, and Dev Shell on Iridium

Iridium includes a lightweight Gemini assistant (`iridium-voice`) and a Node.js developer environment designed specifically for the Innioasis Y2 (MT6582 quad-core ARMv7, 926 MB RAM, Alpine 3.24 musl desktop chroot).

## Resource Budget on MT6582

- `iridium-voice` is a single static ARMv7 C binary (~434 KB on disk, under 5 MB RSS when idle) with zero external runtime dependencies beyond `curl` + CA certificates.
- It uses X11 raw Unix sockets for focus inspection and **X11 XTEST** (`XTestFakeInput`) for text injection, so voice typing works identically in both **Xvfb (`remote`)** VNC sessions and **Xorg (`mirror`)** panel sessions, with fallback to `iridium-pointer`'s `uinput` `/run/iridium/type.fifo`.
- Interactive terminal AI sessions use Node.js 24 (`NODE_OPTIONS=--max-old-space-size=384`) and `@google/gemini-cli` stored on the SD card apps volume (`/media/sd/.iridium/apps.img`, mounted at `/opt/apps`).

## Connecting Your Google Account

Open **Gemini Voice & AI** from the desktop menu or panel (or visit `http://<player-ip>:7420/setup` from a phone or computer on the same Wi-Fi network):

1. **Google AI Studio API Key (fastest):** paste an API key from Google AI Studio and click Save. Stored under `/data/iridium/voice.json` (`0600`).
2. **Google OAuth 2.0 PKCE Sign-In:** enter your Desktop OAuth Client ID (and optional Client Secret), click **Start Google Sign-In**, complete consent in your browser, and paste the callback code/redirect URL if on a headless device. Access tokens refresh automatically via the stored `refresh_token`.

You can also configure auth directly from the Iridium desktop shell or SSH:

```sh
iridium-voice auth --api-key YOUR_KEY
# or check current status / focus / audio device:
iridium-voice status
```

Turn Gemini Voice on/off from the Y2 selector menu under **Settings > Gemini AI** (toggles `/data/iridium/gemini-off`).

## Context-Aware Typing Strategy (Auto vs Verbatim)

Before processing voice audio or text prompts, `iridium-voice` queries the X11 server (`GetInputFocus`, `WM_CLASS`, `_NET_WM_NAME`, `WM_NAME`) and calls the Gemini Interactions API (`POST /v1beta/interactions` with header `Api-Revision: 2026-05-20`, model `gemini-4-hydrogen` by default or `gemini-3.5-flash-lite`):

- **Non-terminal windows** (browsers, editors, forms): returns `action="type_verbatim"` and types the dictated text verbatim into the focused field.
- **Terminal windows** (`lxterminal`, `xterm`, `rxvt`, etc.): understands intent such as *"install firefox"* or *"check disk space"* and synthesizes the matching Alpine/Iridium shell command (`iridium-desktop install-firefox`, `df -h`).
- **Safety guardrails:** destructive commands matching token boundaries (`rm`, `dd`, `mkfs`, `fdisk`, `parted`, `wipefs`, `flash`, `reboot`, `poweroff`, `shutdown`, `halt`, `:(){`, `chmod -r 777 /`) NEVER trigger `Enter` automatically and are typed for manual review first (`press_enter=false`).
- **Verbatim mode** (`gemini-3.5-transcribe` via the Files API): uploads WAV audio cleanly when strict speech-to-text transcription is requested.

## Audio Input Hardware Note

The Y2 SoC ALSA card 0 exposes `00-00` Headphone/Speaker Playback and `00-02` FM Capture (a dummy DAI with no wired analog microphone). Consequently:

- **Built-in Companion Web UI (`http://<player-ip>:7420`)** works everywhere out of the box using your phone's or laptop's microphone (or text box) over Wi-Fi.
- **On-device local recording** activates automatically whenever a USB-C OTG microphone (`snd-usb-audio`) or Bluetooth HFP/SCO capture PCM appears in `/proc/asound/pcm` (explicitly ignoring the dummy FM DAI).

## Node.js, npm, Gemini CLI, and `freebuff` on ARMv7

The desktop environment includes Node.js 24 (`nodejs`) and `npm` preinstalled inside `/data/iridium/desktop`, with `/opt/apps/npm-global/bin` wired into `PATH` via `/etc/profile.d/iridium-node.sh` and `ENV`.

- **`gemini` (`@google/gemini-cli`):** JavaScript CLI requiring Node >= 20; installed onto the SD apps volume (`/opt/apps/npm-global`) via `iridium-desktop install-gemini-cli` (no native addon compilation required when `--omit=optional` is used). Launch via `gemini` in terminal or the **Gemini Voice & AI** desktop launcher (`iridium-ai`).
- **`freebuff` note (32-bit ARMv7 limit):** upstream `freebuff` only distributes 64-bit native binaries (`x64` and `arm64`, `"cpu": ["x64", "arm64"]` on npm) and cannot execute natively on 32-bit `armv7l` MT6582 Linux. On Iridium, `/usr/local/bin/freebuff` prints a clear explanation of this 64-bit platform limit and offers **Google Gemini CLI (`gemini`)**, **Iridium AI (`iridium-ai`)**, or an interactive SSH bridge to a workstation (`IRIDIUM_FREEBUFF_HOST=user@host freebuff`).

## Hardware Volume Buttons

- **Desktop & Iridium menu:** the Y2 physical Volume+ / Volume- buttons (`mt6582-keypad` `KEY_VOLUMEUP` / `KEY_VOLUMEDOWN`) control persisted `/data/iridium/volume` and ALSA `Master` (`-12 dB` speaker ceiling, `-24 dB` headphone ceiling) with a transient on-screen HUD in the desktop.
- **iPod / Rockbox (vPod) mode:** while the emulator runs an iPod or Rockbox guest, Volume+ / Volume- act as click-wheel steps (`'e'` / `'q'`) so volume on the Now Playing screen and menu scrolling work comfortably with one hand (`touch /data/podium/vol-invert` or `PODIUM_VOL_INVERT=1` swaps direction if desired).
