# Iridium and vPod: Features, Usage, and Verification Status

Updated: `2026-12-23T10:48Z`

Iridium is a modular Linux distribution for the Innioasis Y2 (built on Y2Linux and crediting Reborn). **vPod** is its native ARMv7 runtime that executes iPod Classic software directly on the Y2's CPU while Linux serves the display, wheel, audio, storage, power, and USB port.

This guide explains how the system works, how an owner uses it day to day, what screenshots and traces prove today on real Y2 hardware versus the ARM/Linux VM rigs, and what is still open. For browsable HTML mini-sites covering Iridium, vPod, RepriseOS, iPod Classic 2.0.5, Rockbox 6G, and LXDE, open [www/index.html](../www/index.html) or the hosted copy at [ryan-specter.github.io/y2linux-vpod](https://ryan-specter.github.io/y2linux-vpod/).

> **Safety reminder:** Never write the preloader, bootloader (`LK`), partition tables, NVRAM, or calibration partitions. In SP Flash Tool, always select **Download Only**. No Wi-Fi passwords or test-network credentials appear in tracked files; onboarding test credentials live only in the git-ignored files `test-network.credentials.md` and `local/wifi-testing.md`.

---

## Architecture

```mermaid
flowchart TD
    HW["Innioasis Y2 Hardware (MT6582 / Cortex-A7 / 480x360 panel / click wheel / microSD)"]
    OS["Y2Linux Kernel and Iridium Services (S02iridium-split, S90conduit, podium-conduit, podium-radio, podium-emulator, iridium-profile, iridium-library)"]
    RUN["vPod Runner (ARMv7 native + template JIT on Y2; host interpreter on Colima aarch64)"]
    G1["RepriseOS 0.5.5 (Apple Classic 2.0.5 base + SDK 2.21 RVX extensions)"]
    G2["Rockbox 6G 4.0 (native audio/UI + wireless plugins)"]
    G3["Stock iPod Classic 2.0.5 (unmodified)"]
    OTHER["Reborn Player and LXDE Desktop (Openbox, PCManFM, Rhythmbox, Gemini Voice)"]

    HW --> OS
    OS --> RUN
    OS --> OTHER
    RUN --> G1
    RUN --> G2
    RUN --> G3
```

### First-boot and daily use flow

```mermaid
flowchart LR
    A["Power on Y2"] --> B{"Existing vPod drive?"}
    B -- "No (blank card)" --> C["Setup Wizard: owner name, iPod name, card split; card formatted FAT32 and the prepared guest starts"]
    C --> D["Restart -> S02iridium-split formats card -> S90conduit installs guest files"]
    B -- "Yes" --> E["Keep music & profile intact (no erase)"]
    D --> F["Iridium Selector or direct Guest boot"]
    E --> F
    F --> G["Guest owns USB port (Default passthrough or Alternative disk mode)"]
    F --> H["Hold Power 0.5s -> Quick Menu (Unlock if locked, Radio, Wi-Fi, BT, Output, Get More, YouTube Music, Restart/Shut Down, Advanced)"]
```

---

## How to Use Iridium and vPod

### Controls

| Action | Inside Iridium menus | Inside iPod / Rockbox guest |
|---|---|---|
| Scroll wheel | Move selection; finger-only 6 px scrollbar appears while touching the wheel | Native guest wheel behavior |
| Center (`Select`) | Open item or confirm | Native guest select |
| `Menu` | Go back | Native guest menu/back |
| `Power` (hold about 1.5 s, while off) | Switch the Y2 on; a shorter press does nothing | Same |
| `Power` (short press) | Toggle Hold | Toggle guest Hold switch |
| `Power` (hold about 10 s) | Restart the Y2 | Same |
| `Power` (hold 0.5 s) | — | Open the **Quick Menu** overlay, with or without releasing (default on; shows **Unlock** at top when Hold is on; opt out in **Quick Menu > Advanced > Hold Power for Quick Menu** to restore `Menu + Select`). |
| `Menu + Select` | — | Open the **Quick Menu** when **Hold Power for Quick Menu** is turned off |
| `Prev + Next + Play/Pause` | Toggle crisp 1:1 native 240p (centered) vs 360p scaled | Toggle 240p vs 360p live |
| `Volume +` / `Volume -` | Adjust ALSA `Master` volume | Click-wheel step / guest volume |

### First start and card format

- **FAT32 (default):** Card setup, erase and reset always format the drive as FAT32. It works with Windows, Linux, macOS and all five firmware options, and Rockbox needs FAT32.
- **HFS+ (experimental):** Open **Settings > Developer** and choose **Erase as HFS+** for Mac-only use with iPod Classic or RepriseOS. Rockbox cannot read HFS+.
- **No card inserted:** Iridium displays a notice asking for a card and stays in its menu without formatting anything.
- **Existing vPod card / swapped card:** Iridium detects the existing drive, keeps music and playlists, and reads the card's profile without erasing it.

### Adding music and syncing

- **Computer sync (`Default` / passthrough):** Plug the Y2 into a Mac (Finder/Apple Music), Windows PC (iTunes/Apple Devices), or Linux (Rhythmbox). The guest talks to the host directly as an iPod Classic. Eject on the computer before unplugging. The "connect to a computer" step is shown only in Alternative USB mode, never during onboarding, reset or setup.
- **Computer sync (`Alternative`):** Asks the running guest **Charge** or **Sync** when a computer connects (also when the cable was already attached before the guest started), then on Sync lets Linux present the same backing drive and serial number directly. RepriseOS uses the bundled `usb-sync-charge` extension (same slider toolbar as the selector) and stays on screen and shows the iPod classic's own disk pages while the card is exported: Connected, Synchronizing with the turning arrows, and OK to Disconnect with the bottom bar at the host battery level, in Light and Dark looks; Rockbox has the `USB Connect` plugin under Plugins > Applications (Connect or Charge) and keeps the stop-the-guest path. A guest without the prompt falls back to Linux disk mode after a short wait. Toggle under **Quick Menu > USB** or **Settings > vPod Drive > USB**.
- **Folder Sync (`Music/Imported/`):** Files dropped into `Import` are moved into `Music/Imported/` by `iridium-library` so the `.iridium-originals/` vault preserves them across syncs (`86c711e4`). Only player-added folders (`Music/YTMusic/` downloads and `Music/Imported/` drops) are vaulted; music copied from a computer into `/Music`, `Audiobooks` and iTunes/Finder-synced tracks stay in one place, and copies older builds kept for those are removed automatically.
- **YouTube Music:** Open from **Quick Menu**, Iridium **Get More**, or RepriseOS **Extras > YouTube Music**. Sign in once at `google.com/device` with the code on screen; downloads are saved onto the iPod drive for offline playback.
- **Quick Menu > Get More:** While an iPod or RepriseOS guest is running, open **Quick Menu > Get More** to browse **Click-wheel Games**, **RepriseOS Games**, **Apps**, and **Extensions** from the same catalog as Iridium's Get More and RepriseOS's **Get More...**. Select an item for its version, author, description, Size, and Needs on the info screen, then confirm Install or Remove. Downloads show live progress. When you leave Extras with items staged, Iridium offers one **Restart**; the front end applies staged items and refreshes the library at restart. `iridium-reprise-sync` caches Installed/Update/Staged state on the card at start, so the list is right after a fresh boot or reset card.

### Start-up, power and video

- **Switch on:** Hold **Power** for at least 1.5 seconds while the Y2 is off. The player starts while Power is still down or when you release it after that hold; a short press does nothing.
- **Start-up screens:** Iridium boot, emulator startup and guest starts draw a logo with a moving white segmented loading spinner (OS X / iPod classic style) instead of a text caption. One-shot screens that cannot animate show the logo with a centred "...". Text remains for errors.
- **Alternative USB mode:** the notice wakes when a key is pressed instead of staying dark on the cable.
- **Video playback on Linux (default):** **Iridium Settings > Video** and **Quick Menu > Advanced > Video playback on Linux** select the Linux decoder (on by default, `/data/iridium/video-alt`) or the guest's video chip. The Linux decoder now writes planar YUV420 directly into the guest's video plane, keeps the guest's own OSD, subtitles and controls, and follows alternate AAC tracks in the movie clock index. VPU decode remains experimental and host-tested only.

### Native Screen Lock integration

- Iridium reads the native iPod Classic / RepriseOS 4-digit Screen Lock state (`_locked` / `_unlocked`, 32-byte XOR format proven in `docs/evidence/2026-12-23-screen-lock-re/README.md`) and mirrors it to `/data/iridium/screen-lock` (`0600`) so the lock remains enforced if the card is removed or swapped.
- Iridium asks for the combination with its OSOS-styled tumbler screen before entering Iridium menus, resetting settings, or erasing a card.
- If no combination is set, or the package has no OSOS-like firmware, no lock prompt is shown. A forgotten code is cleared only by reinstalling Iridium.

### Remote access (SSH) and recovery

- SSH ships **off** by default with no developer keys installed. Enable **SSH over Wi-Fi** or **SSH over USB** in **Settings > Remote Access** or **Quick Menu > Advanced > Development**, and open **Show Login** for the address, `root` user, and generated password.
- Leave a guest with **Menu + Select > Shut Down iPod** (or **Restart iPod**).
- To run setup again without erasing music, use **Settings > Reset > Set up again**. To return to stock firmware, flash the stock package with Innioasis Updater CE, SP Flash Tool (**Download Only**), or `mtkclient`.

---

## Visual Feature Tour

### 1. Real Y2 hardware and Mac Finder sync (2026-12-22)

Captured on a real Y2 with a 128 GB Windows-format card paired with a MacBook Air on macOS 27 (`evidence/2026-12-22-y2-first-start/README.md`). The frames below come from the player's framebuffer; the camera photograph of the desk stays local-only and is filtered from the public copy.

| Real Y2 panel frames after a 7-song Mac Finder sync | After eject: library updated and playing |
|---|---|
| ![Real Y2 panel frames after a 7-song Mac Finder sync](assets/y2-panel-after-sync.png) | ![Y2 panel showing 7 Songs after sync](evidence/2026-12-22-y2-first-start/panel-after-sync.png) |

| RepriseOS Settings rows on Y2 | Wi-Fi and Bluetooth rows on Y2 |
|---|---|
| ![RepriseOS Settings rows on Y2 panel](evidence/2026-12-22-y2-first-start/panel-repriseos-settings.png) | ![RepriseOS Wi-Fi and Bluetooth rows on Y2 panel](evidence/2026-12-22-y2-first-start/panel-wifi-bluetooth-rows.png) |

### 2. Iridium Light & Dark menus, scrollbar, and page slide (2026-12-23)

Rendered in the Docker `uitest` harness (`test-iridium-240p.sh`, `test-scroll-slide.sh`, `test-conduit-scroll-slide.sh`). Live Y2 timing and paired Classic captures are pending while the Y2 is offline.

| Dark home menu (`9540ea79`) | Dark Quick Menu (`9540ea79`) |
|---|---|
| ![Iridium dark home menu](assets/iridium-dark-home.png) | ![Iridium dark Quick Menu](assets/iridium-dark-quickmenu.png) |

| Dark battery bolt contrast fix (`294debfb`) | Light General menu with plug icon (`294debfb`) |
|---|---|
| ![Dark home battery bolt fix](assets/iridium-dark-bolt.png) | ![Light General menu plug icon](assets/iridium-light-general.png) |

Measured `quad-out` push slide (`N=8`, `IR_SLIDE_MS=250`, 160 px split list from `evidence/2026-12-23-scroll-and-slide/README.md`):

![Measured page slide frames 28 to 35](assets/iridium-slide-strip.png)

### 3. Native Screen Lock integration (2026-12-23)

| Native iPod Classic / RepriseOS Screen Lock (Colima VM) | Iridium tumbler UI (`28b16041`, Docker `uitest`) |
|---|---|
| ![Native Screen Lock on guest](assets/classic-lock.png) | ![Iridium Screen Lock tumbler screen](assets/iridium-lock.png) |

### 4. RepriseOS 0.5.5, Extras, YouTube Music, and audio (VM rigs)

| Main Menu (RepriseOS 0.5.5 rig) | YouTube Music screen (RepriseOS 0.5.5 rig) |
|---|---|
| ![RepriseOS 0.5.5 main menu](evidence/2026-12-22-repriseos-055-rig/02-main-menu.png) | ![YouTube Music extension screen](evidence/2026-12-22-repriseos-055-rig/10-youtube-music-fixed.png) |

| Now Playing with extensions active | Iridium Extras item info screen (`81de6c57`) |
|---|---|
| ![RepriseOS Now Playing with extensions](evidence/2026-12-22-repriseos-055-rig/13-now-playing-with-extensions.png) | ![Iridium Extras white info screen](assets/iridium-extras-info.png) |

| RepriseOS audio playback (digital PCM rig) |
|---|
| ![RepriseOS Now Playing 0m03s](evidence/2026-12-22-reprise-audio-rig/frames/afix-0125-now-playing-0m03s.png) |

Quick Menu > Extras over the running guest (`f81c7a5a`, `1fc76498`; host render with a deterministic stub catalog, not Y2 hardware):

| Extras categories | Click-wheel Games catalog |
|---|---|
| ![Extras categories](assets/quick-menu-extras/08-extras-categories.png) | ![Click-wheel Games list](assets/quick-menu-extras/09-clickwheel-games.png) |
| **Item info screen** | **Download progress** |
| ![Extras item info screen](assets/quick-menu-extras/10-item-info.png) | ![Extras download progress](assets/quick-menu-extras/15-download-progress.png) |
| **Install complete** | **Staged item shown in the list** |
| ![Extras install complete](assets/quick-menu-extras/21-install-complete.png) | ![Staged item in Extras list](assets/quick-menu-extras/22-staged-in-list.png) |
| **Restart offer** | **Restarting** |
| ![Restart offer](assets/quick-menu-extras/24-restart-confirm.png) | ![Restarting the iPod](assets/quick-menu-extras/25-restarting.png) |

Full-size frames, the scripted key sequence, and the stub caveat are in [assets/quick-menu-extras/README.md](assets/quick-menu-extras/README.md). Real-Y2 Extras install/update/restart/launch is still pending.

### 5. Rockbox 6G and wireless plugins (VM rigs)

| Rockbox 6G audio playback (digital PCM rig) | Rockbox Wi-Fi, Bluetooth & YTM plugins (emulated themes) |
|---|---|
| ![Rockbox 6G Now Playing](evidence/2026-12-22-rockbox-audio/after-now-playing.png) | ![Rockbox wireless plugins contact sheet](evidence/2026-12-22-rockbox-plugins/contact-sheet.png) |

### 6. Native 240p scaling and remote VNC (Docker `uitest`)

| Light Remote/VNC screen (480x360) | Dark Remote/VNC screen (`9540ea79`) |
|---|---|
| ![Light Remote VNC 480x360](evidence/2026-12-22-iridium-panel-240p/remote-vnc-light-480x360.png) | ![Dark Remote VNC screen](assets/vnc-dark.png) |

---

### 7. Credits, donors and ko-fi (2026-12-23)

- Iridium Settings > About > Credits now scrolls the full list: the ko-fi line
  (`Support us at ko-fi.com/teamslide`), attributions for projects used, the
  projects Iridium and vPod have donated to, and the donors from
  `licenses/donors.csv` (the cached copy of `innioasis.app/donors.csv`). When
  online it refreshes `/data/podium/donors.csv` in the background.
- RepriseOS gets the same list in a `credits` extension under Settings > Legal
  (`credits.rvx`, built with `tools/build-rvx`). Rockbox gets `credits.rock`
  in `Plugins > Applications` on builds with the Rockbox 4.0 ipod6g plugin ABI;
  the stock and six-preset packages carry the licenses files in Y2ROOT.img.
- Verified in the Docker harness: `test-iridium-240p.sh` renders the About
  Credits page (35 frames pass), `test-credits.sh` passes the CSV reader
  checks, `test-experience-presets.py` passes all six presets with the
  licenses and `credits.rock` checks, and `make -C firmware/rockbox-plugins
  verify` accepts `credits.rock`. On-device checks are pending; the Y2 was
  offline during this pass.

## Real-World Feature Matrix

> **This table is a snapshot of 23 December 2026.** Many of its open rows have been used on a real Y2 since: click-wheel games, YouTube Music, Rockbox with music and films, Get More, and syncing a whole library. The current state is on the [progress page](https://ryan-specter.github.io/y2linux-vpod/progress/).

Status below separates what has been seen on the physical **Y2** from what has been verified in **ARM/Linux VM rigs or host unit tests**. Live Y2 (`root@Y2_ADDRESS`) has been unreachable since `08:14Z` on `2026-12-23`, and paired real iPod Classic captures remain `not tested on real hardware`.

| Feature | Real Y2 Hardware | ARM/Linux VM & Host Rig | Evidence / Commits | Open Gaps |
|---|---|---|---|---|
| RepriseOS 0.5.5 boot & menu navigation | Verified on 2026-12-22 build | Verified in Colima rig | `evidence/2026-12-22-y2-first-start/`, `5c46c35a` | Runner ASLR fix (`5c46c35a`) not yet deployed to Y2 |
| Mac Finder sync (Default passthrough) | 7 songs synced, ejected, played (2026-12-22) | USB rig passes | `evidence/2026-12-22-y2-first-start/finder-sync-default-mode-2.png` | Full 221-song sync, Alternative mode, Windows iTunes, HFS+ card on Y2 not yet tested |
| First-install card setup (`HFS+` / `FAT32`) | Blank Windows card set up once (2026-12-22) | `ensure_loop_nodes()` + MBR `damage()` fixed in `first-install-rig.sh` | `evidence/2026-12-22-first-install-rig/`, Piece 3 commit | Full 6-case rig rerun awaits fresh zip carrying `fw-38.9.0.5`; live Y2 HFS+ onboarding unverified |
| Language prompt persistence (Fault 4) | **Open** on Y2 (asked every boot before fix) | `Preferences.seed` (`3b3ef264`) passes tests 10–12 | `3b3ef264`, `comms/20261223T0932Z-...` | Deploy + clean `runner_stop()` (Claude) + two-boot Y2 check pending |
| RepriseOS lock screen exit crash (Fault 1) | **Open** on Y2 (`/Reprise/Crashes/9B69D433.TXT` unread) | `ls-repro3` did not crash on Colima `aarch64` interpreter | `ls-repro3`, `s5l8702.c:2144-2148`, `cpu.c:1505` | Static ARMv7 finding: guest CP15 ICache invalidation calls `jit_flush()` without `__builtin___clear_cache()`; crash report blocked while Y2 is offline |
| Native Screen Lock in Iridium | Not yet deployed to Y2 | RE proven on `osos.bin`; UI & enforcement tests pass | `28b16041`, `evidence/2026-12-23-screen-lock-{re,ui}/` | Deploy to Y2 and verify lock/unlock cycle on card |
| Dark menus, scrollbar & page slides | Not yet deployed to Y2 | `test-conduit-scroll-slide`, `test-scroll-slide`, `test-iridium-240p` pass | `9540ea79`, `cb614b4f`, `294debfb`, `064c3280` | Host timing only (`upscale=1`: 0.55–1.51 ms/frame; `upscale=0`: 0.14–0.19 ms/frame); Y2 timing `not measured on Y2` |
| Click-wheel games install & launch (Fault 2) | Install works (Spore Origins); launch failed on Y2 before fix | Spore & Bejeweled screenshots captured in VM | `evidence/2026-12-23-clickwheel-games/` | Claude owns Fault 2; live Y2 install + launch + video proof pending |
| Quick Menu > Extras over RepriseOS | Not yet deployed to Y2 | Host render flow passes with a deterministic stub (`f81c7a5a`, `1fc76498`); real 63-item catalog list/info checked; cached installed-state writes pass in Docker (`6386cef8`) | `assets/quick-menu-extras/`, `comms/20261223T1022Z-...` | Needs `run_game_installer()` hook in `podium-emulator.c` `restart_requested` (Claude) + live Y2 install/update/restart/launch run |
| YouTube Music download, progress, ingest & playback (Fault 3) | Search/playlists/download UI works; ingest/title broken before fix | `0x270` `mhit` fix (`287e72b0`) + host tests pass | `287e72b0`, `evidence/2026-12-22-repriseos-055-rig/` | Title/artist cleanup, live ingest, and low-volume mic-recorded playback on Y2 pending (Claude) |
| Rockbox 6G audio & plugins | Failed to launch on Y2 on 2026-12-23 morning (missing `/.rockbox-ipod6g`) | Audio PCM rig + 3 plugins under 2 themes pass | `evidence/2026-12-22-rockbox-{audio,plugins}/` | Bundle plugins, restore `/.rockbox-ipod6g` on card, test audio + USB on Y2 |
| BusyBox 1.38 signal-read hang | Hung `iridium-library` for 7h before `287e72b0` | Patched `ash.c` verified in `vpod-arm` (`y2linux` `f5a458b2`) | `comms/20261223T0932Z-...` | Next rootfs image build; `/bin/busybox` untouched on Y2 |
| Audio through speaker / headphone jack | Digital playback confirmed; no mic recording on current build | PCM output verified for RepriseOS & Rockbox | `evidence/2026-12-22-reprise-audio-rig/`, `rockbox-audio/` | Low-volume microphone recording on real Y2 pending |
| Voice recording with the Y2's microphone (Voice Memos) | **Not supported yet** | **Not supported yet** | `docs/CLASSIC-6G.md` section 4 | Finish the headset chip's model (I2C `0x72`) and the capture path from the Y2's microphone |
| FM radio in the iPod software | **Not supported yet** | Accessory model answers the RF Tuner commands in unit tests only | `docs/FM-RADIO.md` | Long-term: reverse engineer Apple's iPod Radio Remote, so that the Y2's tuner answers in its place and the firmware's own Radio menu works |

### Own extension repository and Update Extensions

- **Our packages:** `repriseOS-extensions/packages/` is the complete download root: `catalog-v1.json` (RepriseOS schema version 2, firmware `660eb6ff`), twelve `.rvx` extensions (including USB Sync & Charge), `linux/youtube-music.tar.gz` and `rockbox/catalog-v1.tsv` plus five `.rock` add-ons. The first-install image embeds the folder at `/data/podium/own-extensions/`.
- **Sources:** official RepriseOS extensions and homebrew apps/games come from the same catalogs the RepriseOS Installer desktop app reads. Our own catalog is merged over the official one, so our ids win. Click-wheel games and our packages download from `ryan-specter/y2linux-vpod`, with `y1-community/y2linux-vpod` as the fallback.
- **Update Extensions:** available in RepriseOS Get More..., Iridium Get More and the Quick Menu. The backend is `iridium-install --update-all` (bridge op 40 and runner job op 40) followed by `--apply` when the guest is stopped. It updates every installed extension, carries `requires` dependencies, refreshes Linux payloads and installs all Rockbox add-ons into every `.rockbox` and `.rockbox-*` profile.
- **Linux payloads:** tar.gz root files stage with the extension, apply into the rootfs with backups, restore after a rootfs update from `S90conduit` (`--restore-linux`), and restore the old files on removal. The YouTube Music helpers are the first payload. The long-term plan is Alpine Package Keeper distribution; it is not required today.
- **Erase wording:** default erase is **Erase** in Settings > Developer (FAT32, all computers). HFS+ remains experimental as **Erase as HFS+**.
- **Ready fallback:** normal onboarding boots the prepared guest; the fallback ready page says "Click start to begin, then connect to your computer to add music, videos, photos, games (or whatever you like)".
- **Status:** Linux tests pass (`test-own-extensions.sh`, `test-iridium-install.sh`, `test-extension-catalog.sh`, `test-get-more-menu.sh`, `test-onboarding-offline.sh`, `tools/classic-inputs`). The 2026-12-24 preview zips were rebuilt; on-device behaviour has not been checked on a Y2.

---

## Developer and Verification Guide

### Running checks

- **All host tests + ARM cross-build:** `tools/test-all` (logs under `firmware/.cache/tests/`).
- **UI & conduit checks (Docker `uitest`):**
  - `sh firmware/poc/tests/test-screen-lock.sh`
  - `sh firmware/poc/tests/test-scroll-slide.sh`
  - `sh firmware/poc/tests/test-conduit-scroll-slide.sh`
  - `sh firmware/poc/tests/test-iridium-240p.sh`
- **ARMv7 cross-build (no Y2 deploy):** `sh firmware/.cache/firstrun/rebuild.sh` (rebuild after today's commits, and remember to copy `wifi.rvx`, `youtube-music.rvx`, and `extension-manager.rvx` separately from `firmware/guest/classic-2.0.5/extensions/`).
- **First-install rig (Colima, 1 guest at a time):** `firmware/poc/tests/first-install-rig.sh <zip> <runner> <work> mac wiped-mac pulled-mac windows wiped pulled`.
- **HFS+ & FAT32 Wi-Fi onboarding tests:** Use only the owner-approved test network whose name and credentials are in git-ignored `test-network.credentials.md` and `local/wifi-testing.md`. Never copy them into tracked files, logs, notes, or screenshots.

### Chronological evidence index (2026-12-22 to 2026-12-23)

- `evidence/2026-12-22-y2-first-start/README.md` — Real Y2 boot through signed `iTunesDB` and Mac Finder sync (7 songs).
- `evidence/2026-12-22-first-install-rig/README.md` — Blank card setup, wipe reuse, and repair cases.
- `evidence/2026-12-22-reprise-audio-rig/README.md` — RepriseOS digital audio playback rig.
- `evidence/2026-12-22-reprise-library-rig/README.md` — Library GUID, FAT32, and database layout checks.
- `evidence/2026-12-22-repriseos-055-rig/README.md` — RepriseOS 0.5.5 boot, extensions, games, and YouTube Music UI.
- `evidence/2026-12-22-rig-games-and-extensions/README.md` — Extension and click-wheel game install/remove flows.
- `evidence/2026-12-22-rockbox-audio/README.md` — Rockbox 6G audio output fix.
- `evidence/2026-12-22-rockbox-dma-screen/README.md` — DMA screen fix across RepriseOS, Rockbox, and RockPod.
- `evidence/2026-12-22-rockbox-plugins/README.md` — Rockbox Wi-Fi, Bluetooth, and YouTube Music plugins (`cabbiev2`, `rockbox_failsafe`).
- `evidence/2026-12-22-garbled-pane/README.md` — Right-pane corruption fix.
- `evidence/2026-12-22-iridium-panel-240p/` — Native 240p and 360p scaler renders.
- `evidence/2026-12-23-screen-lock-re/README.md` — `osos.bin` `_locked`/`_unlocked` 32-byte XOR proof.
- `evidence/2026-12-23-screen-lock-ui/conduit-lock.png` — Iridium Screen Lock tumbler render.
- `evidence/2026-12-23-dark-menus/README.md` — Dark menu bitmap swap and before/after frames.
- `evidence/2026-12-23-scroll-and-slide/README.md` — Finger-only scrollbar, `quad-out` slide curve, and `podium-conduit.c` host timings.
- `evidence/2026-12-23-iridium-screen-walk/README.md` — Light/Dark screen walk and battery bolt contrast fix.
- `evidence/2026-12-23-kbd-and-get-more/conduit-extras-info.png` — White Extras Info screen (`81de6c57`).
- `assets/quick-menu-extras/README.md` — Quick Menu > Extras host-render proof: categories, item info, install progress, staged state, restart offer, and cached installed-state notes.
- `evidence/2026-12-23-clickwheel-games/` — Spore Origins and Bejeweled VM frames.
