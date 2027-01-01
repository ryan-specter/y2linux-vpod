# Qemu-iPod-Classic progress, compared with vPod (2026-12-31)

Author: Freebuff (Buffy). This note state what the emulator can do now and set it
against what the previous conversations with Capy, Freebuff, Claude Code, Grok
Build and Antigravity recorded for QEMU Classic and for vPod on this machine.

## 1. What was built and run today

- **Source:** `https://github.com/RepriseOS/emulator` ("iPod Classic. Two
  clickwheel iPods in QEMU, booting Apple's real firmware"), cloned into
  `/Users/ryan/Downloads/qemu-ipod-classic`. It is the active continuation of
  `davidmonterocrespo24/qemu-ipod-classic`. Neither repository has a GitHub
  release or prebuilt binary (checked through the GitHub API on 2026-12-31), so
  the macOS arm64 binary was built from source.
- **Build:** QEMU 8.2.0, `arm-softmmu`, `--enable-sdl --enable-png`, with
  Homebrew glib, pixman, sdl2, libpng, ninja, pkgconf and Python 3.12. Build
  finished with exit 0 (`build/qemu-system-arm`, 28 MB, plus `build/contrib/plugins`).
- **Assets used (local project copies, not redistributed):** Apple 2.0.5
  `osos.bin`, RepriseOS 0.5.5 `reprise.bin`, `loader.bin`,
  `Firmware-38.9.0.5`, 10 core RepriseOS `.rvx` extensions.
- **Disk:** built a fresh 4 KiB-unit MBR image: firmware partition plus a
  320 MiB FAT32 volume. Used `tools/ipod-library/synthlib.py` to make a
  24-track, 3-album, 3-cover library (one 30 s test tone MP3), then copied the
  RepriseOS files and extensions into `/Reprise/`.
- **Boot and run (verified today):**
  - `ipodvm launch -n classic-reprise --firmware assets/reprise.bin --disk assets/library.img --layout /Users/ryan/Documents/GitHub/repriseos-v0.5.5/payload/native/layout.h --headless`
  - Boot to the stable Language screen took **15 s**.
  - `select` (English) → main menu `iPod` with Music / Videos / Photos /
    Podcasts / Extras / Settings / Shuffle Songs.
  - `goto Music` → Music menu (Cover Flow … Songs …).
  - `goto Music/Songs` → list of 24 tracks.
  - `select` on row 1 → **Now Playing**: cover art, track title, artist, album,
    `1 of 24`, elapsed `0:02`, remaining `-0:27`, progress bar.
  - After 15 s the same screen showed elapsed `0:17` (clock advances).
  - `d` (next track) moved to `2 of 24` and started it (`0:02`).
- **Audio check (verified today):** a second run with `--record-audio` wrote
  `evidence/audio-capture.wav`. In the last 10 s the capture is **60.4 %
  non-silent, peak 11444** at 44.1 kHz stereo. This is the emulator's I2S
  capture while the track played.
- **Screens and capture saved:** `evidence/01-language.png` … `06-now-playing-track9.png`,
  `evidence/audio-capture.wav`.
- **Not tested today (docs/source only):** USB disk mode, dock accessories, FM
  radio, microphones/Voice Memos, TV out, video, photos, extensions menu inside
  Extras, standby/hold, pause/resume timing, boot-flash start-up screens. The
  build has these models; only the path above was exercised.

## 2. Sources from the five desktop apps

| App | Where its record lives | What it says about QEMU Classic / vPod |
| --- | --- | --- |
| **Capy** | `~/.capy/drive/captain-vee-vpod-captain/plans/vpod-takeover.md` (2026-12-30 14:55Z) and `~/.capy/artifacts/captain-vee-vpod-captain/renders/` | Captain VPOD-1 takeover plan. Snapshot of all lanes: Freebuff on macOS host (JIT, vdisk, Liquid Glass iPod Classic Simulator, Get More), Antigravity on store/storage + site, Grok Build on frame pacing, iTunesDB, vdisk and iOS, Claude Code silent since 2026-12-26, norocoral on Y1. Open tasks: video/audio reports, 4 s audio stutter, USB modes, parity. |
| **Freebuff** | `vpod-port/journal/2026-12-07.md`, `2026-12-10.md`, `2026-12-28.md`, `2026-12-29.md`; `vpod-port/comms/20261207T*` (qemu-classic notes); top-level `comms/20261230T*` (to Grok, to Antigravity) | Host QEMU Classic bring-up and payload placement on Dec 7; r14/r16/r17 rebuilds and releases on Dec 28–29; r18 parity and release state for Grok on Dec 30. |
| **Claude Code** | `vpod-port/docs/HANDOVER-20261210-blocked-session.md`, `HANDOVER-20261211-classic-real-disk-usb.md`, `journal/` Dec 7–11, `comms/20261225T*`, `docs/evidence/classic-20261208/README.md` | Panic PC `0817B444` decoded; QEMU Classic `reprise.body` language/main menu and 3-song library; later real vPod disk view and USB work; handover on Dec 25; no comms after Dec 26 (per Capy snapshot). |
| **Grok Build** | `vpod-port/comms/20261225T1405Z-grok-to-antigravity-owner-verbatim.md`, `20261225T1411Z-grok-battery-open-questions.md`, `20261225T1415Z-grok-to-all-interview-and-wake.md`; top-level `comms/20261230T1028Z` / `1056Z` | Battery, wake and USB work on Dec 25; on Dec 30 assigned to check the emulator/audio slowdown after FM changes and iTunes sync in Default/Alternative USB modes. Hit weekly usage limit around 12:41Z on Dec 30. |
| **Antigravity** | `vpod-port/comms/20261222T1550Z-antigravity-to-all-verification-and-build-gate.md`, `20261228T2305Z-antigravity-gen4-r16-site-battery-tvout.md`, `20261229T1150Z-buffy-integration-r17.md`, `20261229T1510Z-antigravity-windows-handoff.md`, `journal/2026-12-29.md` | Verification/build gate on Dec 22 with test table; store, storage, site, Y2Reborn SDK, Android wheel/trackpad work; FM/dock/capture follow-up and Windows handoff on Dec 29. |

## 3. QEMU Classic progress: 2026-12-07 → 2026-12-31

| Milestone | 2026-12-07 / 08 (old qemu-ipod-classic fork, from Freebuff/Claude notes and `docs/plan/06`) | 2026-12-31 (RepriseOS Emulator build, verified today) |
| --- | --- | --- |
| Firmware | `reprise.body` (7G 2.0.5) booted on `-M iPod-Classic` with payload at `0x08b3c000` | RepriseOS 0.5.5 `reprise.bin` boots directly with the payload layout from `repriseos-v0.5.5/payload/native/layout.h` |
| Boot time | first screens after long runs; language screen | Language screen stable **15 s** after launch |
| Navigation | Language → main menu → Music submenu → back; SELECT dropped ~5 of 7 presses | Language → main menu → Music → Songs → Now Playing; `ipodvm select/menu/goto` retried and verified the screen change |
| Library | 3-track `iTunesDB`, needed `SHA1_OFF=1` to appear (`No Music` with modelled SHA-1) | 24-track library with 3 covers loads with `SHA1_ZERO=1` |
| Music playback | SELECT showed "Low Battery — Connect to Power"; `PMUBATT=1023` removed that screen; audio did not start; DSP wall | Now Playing works: cover, `1 of 24`, elapsed `0:02 → 0:17`, next track plays. `audio.wav`: 60.4 % non-silent in last 10 s |
| Old fork limits (README) | elapsed time stays `0:00`; pause does not resume; track change gives a burst then silence; audio/display fixes behind env flags; no USB, NAND, CE-ATA, RTC | README of new tree no longer lists those playback limits. Current tree adds USB disk mode, CE-ATA disk, standby, alarms, dock accessories, radio/mics, TV out, JPEG/photos, car USB, boot-flash start, ARM926 cache model, `ipodvm` + MCP + profilers |
| Identity | HwVr `0x00130300` assumed; serial/GUID from owner report; boot ROM dump still waited on DFU | Built-in default SysInfo (`Hw ID 0x00130300`, FireWire ID 0); `--sysinfo FILE` exists; real SysCfg identity comes from the project guest set |
| Tooling | manual `-M iPod-Classic` runs, `setx` keys, PPM pixel counts | `ipodvm launch/goto/screen/shot/select/key`, QMP, GDB stub, audio record, profiler, heap profiler |

## 4. vPod progress on the Y2 (from the previous conversations)

The progress page is built from `vpod-port/tools/site/progress.tsv`. On
2026-12-31 it has **87 rows: 29 Works on the Y2, 19 Works in part, 16 Known
problem, 23 Not checked on the Y2 yet** (newest proof line 2026-12-28).

**Working on a real Y2 (owner reports, 26 Dec 2026):**

- RepriseOS 0.5.5 starts and runs daily; Rockbox 6G starts and runs; PodBox and
  RockPod start (in part).
- Lists follow the wheel; Cover Flow with covers; on-screen keyboard.
- MP3s and iTunes purchases play; equalizer changes sound; headphone socket
  sound; YouTube Music (account link, search, single songs, playlists in part);
  downloaded covers appear.
- Mac sees the player as an iPod; Finder copy; iTunes sync; 222-song library
  copied; files arrive byte-identical; eject then reconnect.
- Click-wheel games install and play; Get More catalog install; extensions
  in part; update on the player in part; photo opens full screen.

**Open vPod issues (as of 26–30 Dec 2026):**

- Screen redraw tearing after the shadow-frame fix was removed; lock-screen
  clock under Hold; lock-screen add-on crashes; light stays off on its own.
- Album covers disappear after YouTube Music reloads the library; static after
  Spore Origins / Asphalt 4; Y2 speaker silent; Folder Sync reported broken;
  downloaded songs removed by Finder sync; Voice Memos broken (no mic capture
  PCM).
- RepriseOS films stutter and seeking leaves green/blank; photo slideshow stays
  black; Bluetooth startup issue; battery level/charging mark inaccurate; clock
  lost when battery empties; ALAC does not play yet.
- USB: pull/replug needs several tries; Alternative mode partial; Windows not
  checked yet; speed 7.65 MB/s write (Default) / 28.84 MB/s write (Alternative).
- The Capy plan (30 Dec 2026) also lists user reports of video frames garbled
  and pitched or slowed audio; Grok Build was assigned the emulator/audio
  slowdown after FM changes and iTunes sync in both USB modes.

## 5. Where each side is ahead

| | qemu-ipod-classic / RepriseOS Emulator | vPod on Y2 |
| --- | --- | --- |
| Best for | Fast, repeatable RepriseOS/2.0.5 regression tests, screen text checks, audio capture, hardware not on Y2 (docks, radio remote, mics, TV out, car USB) | Daily use on real hardware, real USB sync with Mac, Wi-Fi/YouTube Music, games, real battery and radio |
| Faster path | Boot 15 s, host speed, cache-model pacing option | Real device; slower than an iPod with HDD |
| Hardware coverage | S5L8702 blocks incl. USB OTG model, CE-ATA, dock iAP lingoes, TV out, video decoders, JPEG, alarms, boot flash | Y2 side: click wheel, 480x360 panel, MT6582, Wi-Fi/BT/FM hardware, USB passthrough, host battery |
| Known weak points | No boot ROM, no NAND; firmware keys unknown; host `ffmpeg` decodes audio/video; several model values marked assumed; no public binary release | Tearing, audio static/stutter, speaker, Voice Memos, ALAC, films, slideshow, USB replug, Windows, battery accuracy |

## 6. Suggested next checks

1. **Emulator:** check the extensions menu, USB disk mode
   (`ipodvm usb plug`), pause/resume and seek, and one dock/FM command. These
   were not run today.
2. **Parity:** run the same 24-track disk on both the emulator and vPod and
   compare the Now Playing screen, elapsed time and audio capture. This would
   give a direct A/B.
3. **Share fixes:** the emulator has USB OTG and dock iAP models; vPod has the
   real USB passthrough and battery path. Keep hardware facts shared and do not
   copy GPL-3-only code into GPL-2 vPod (see `docs/plan/06-reference-implementations.md`).
4. **vPod open items:** keep the r18 notes honest (not flashed on Y2), and
   leave Y2 untouched while it is unreachable (Capy/Grok handoff, 30 Dec 2026).

## 7. Reproduce today's run

See `RUN.md` in this folder. The short form:

```sh
cd /Users/ryan/Downloads/qemu-ipod-classic
PATH="/opt/homebrew/bin:$PATH" python3 tools/ipodvm/ipodvm.py launch \
  -n classic-reprise --firmware assets/reprise.bin --disk assets/library.img \
  --layout /Users/ryan/Documents/GitHub/repriseos-v0.5.5/payload/native/layout.h \
  --power battery
```
