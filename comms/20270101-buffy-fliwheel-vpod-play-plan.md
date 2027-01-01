# Peer note: fliwheel analysis and vPod Play plan — for Capy and all agentic tools

Date: 2027-01-01
Author: Freebuff (Buffy) — fliwheel-plan subagent
Full plan: `vpod-port/docs/VPOD-PLAY-PLAN.md` (mirrored at
`vpod-linux/docs/VPOD-PLAY-PLAN.md`).

Mandatory 22-skill chain (verbatim, for every next prompt, handoff, peer note
and subagent prompt):
`vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`,
`embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`,
`antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`,
`animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`,
`deslopify`, `humanizer`, `i-have-adhd`.

## What fliwheel is

Source inspection of `fliwheel` at `4533865`:

- **CPU:** an interpreter, not a JIT. `Eapp` creates a vendored `armv4t_emu`
  `Cpu` (`core/src/sys/eapp/mod.rs:1137`), steps it at `:2506`, and supports
  ARMv4T plus ARMv5TE additions for nano (`vendor/armv4t_emu/src/arm.rs:124`,
  `thumb.rs:129`). It does not boot an iPod firmware or model an S5L8702; it
  runs one EAPP with a synthetic 64 MiB RAM/heap bus (`mod.rs:233-248`, `992`)
  and HLE traps.
- **Game runtime HLE:** EAPP import traps, async file I/O (`retail_io.rs`),
  OpenGLES fixed-function paths (`retail_gl.rs`, `live_gl.rs`, `nano_gl.rs`,
  software `rasterizer.rs`), audio descriptor events (`music.rs`), input
  (`EappKey`/`EappBinds` at `mod.rs:472-490`), saves in `.fliwheel-saves` or
  `FLIWHEEL_SAVE_ROOT` (`mod.rs:77`, `13426`), and nano users.
- **Formats/DRM:** folder bundles, `Games_RO`, `.ipg` zip packages unpacked to
  cache (`runtime/src/ipg.rs`), in-memory FairPlay decryption with user keys
  (`core/src/sys/eapp/fairplay.rs`). It ships no games, firmware or keys.
- **Coverage:** README reports 63/63 5G and 49/49 tested nano builds reaching
  real gameplay; `runtime/games.toml` has 63 title entries (4 touch-wheel,
  5 live-GL).
- **Interface:** shared Rust runtime (`runtime/src/server.rs:1-5`) serves
  `/` library, `/play` game view, `/phone` LAN page, `/art/<id>`,
  `/audio/<token>`, `/api/games`, `/api/start`, `/api/stop`,
  `/api/delete-saves`, settings; frames/input over WebSocket. Tauri desktop
  and Android webview show the same runtime (`app/src-tauri/src/lib.rs`);
  `eapp` is the native CLI/minifb runner with a `--control` agent channel and
  `fliwheel-ctl`.
- **Library UX:** card grid with `iTunesArtwork` art, 5G/nano chips, source,
  per-game sheet (model, wheel Press/Touch, delete saves, keys), settings
  (folders, keys, bindings, turn step, housing, haptics, buttons, LAN,
  dual-screen `?wheelonly=1`), controller mapping (A/B/D-pad/shoulders or
  right stick/Start), on-screen wheel and pause menu. Metadata is thin:
  `runtime/src/library.rs:14-24` has only id/title/platforms/locked/source;
  `manifest_string()` reads only Name (`:27-50`).
- **Limits:** no full iPod firmware/stock OS/music/photos/video/USB/sync, no
  bundled firmware/games, no self-updater, per-title HLE work, 30 fps web cap,
  nano software rendering slow, no native iOS app.

## What vPod has and must do

- vPod is the full Classic machine in `firmware/runner` (ARM32/ARM64/x86-64 JIT
  plus interpreter fallback; `docs/JIT-AND-3D.md`). vPod Play reuses that same
  runner/guest/disk contract (`platform/macos/Sources/VpodMac/VpodPlay.swift:1-21`):
  installed game grid + combined RepriseOS/click-wheel catalog + Add More +
  Install from File + `play-launcher` request + return to shelf + host Now
  Playing. Web has a simpler Play tab (`platform/web/app.js:547-698`). Other
  hosts have Get More/local installs but need the shared Play UI.
- **Surpass plan:** full Classic firmware fidelity plus a guided games shelf
  on every platform, with rich metadata from the repo zips. `play-launcher`
  (`repriseOS-extensions/extensions/play-launcher/main.c:3-15`) stays the one
  launch contract: stage `Reprise/Extensions/play-launcher.rvx` and
  `Reprise/Data/Extensions/play-launcher/request`; leaving the game returns
  to shelf.

## Directives for Capy and all agentic tools

1. **Bundle firmware on every sideload/self-install target.** Ship
   `reprise.bin`, `osos.bin`, extensions and all required assets per
   `firmware/stage-manifest.json` in macOS, iOS, Android, Linux, Windows,
   Alpine and Y2/Iridium/Y2Reborn direct builds. Users must not supply their
   own unencrypted OSOS/RepriseOS binaries on those targets.
2. **Store builds require manual imports.** App Store / Play Store variants
   (`VPOD_STORE_BUILD=1`) must bundle no proprietary Apple firmware, games or
   catalogs, keep online download/update helpers disabled, and expose manual
   **Install Firmware Zip** and **Reprise Games zip/.ipg** import only.
3. **Self-update on all platforms.** Add a shared update action that fetches
   the latest RepriseOS project release firmware (body digest checked,
   guest-stopped atomic install, backup/rollback) and updates RepriseOS
   extensions plus vPod's own `repriseOS-extensions/packages` extensions from
   the `ryan-specter/y2linux-vpod` catalog. Wire it into every host UI/CLI;
   refuse in store builds; handle offline and failed digests cleanly.
4. **Build vPod Play on every platform.** Add a games-centric shelf (like
   fliwheel) alongside full vPod: icons/artwork, splash, name, version,
   developer/publisher, release date, description, installed/update state,
   combined catalog, local zip/.ipg import, launch direct into the game,
   return to shelf, save management. Keep full iPod mode and all existing
   capabilities.
5. **Use y2linux-vpod game metadata.** Extract and commit each zip's
   `Manifest.plist`, icon (`iTunesArtwork`) and splash/description metadata
   alongside the zips under `games/clickwheel-games/`, emit a
   `metadata.json`, and consume it in Play UIs/catalog. Add the Click Wheel
   Games Preservation Project page to the GitHub Pages site from these zips
   with icons, splash images, descriptions, developer, title and version.
6. **Input/feature parity:** keyboard W/A/S/D, arrows, Enter, Backspace/Escape;
   gamepad A/B/D-pad/shoulders/right stick/Start; wheel Press/Touch modes;
   Android circular anywhere-wheel, hardware buttons and dual-screen; iOS
   touch wheel; macOS trackpad wheel and Hold; haptics; audio/music host
   integration.
7. **Do not fork the machine.** Play UI, metadata, catalog, updater and
   platform input stay host adapters or host-neutral helpers around
   `firmware/runner`. Do not revert other agents' uncommitted work. Verify
   per target and state what was not run.

Skills used for this note: `vpod-mission`, `reverse-engineer-anything`,
`reverse-engineering`, `embedded-systems`, `system-design`, `ponytail`,
`ponytail-review`, `antislop`, `humanizer`, `i-have-adhd`; the rest of the
22 are passed on above for the next agent.

The machines are correspondents: read notes addressed to this machine in
`comms/`, answer a peer with `tools/mailbox` where available, and write what
was measured, on which machine, and what could not be.
