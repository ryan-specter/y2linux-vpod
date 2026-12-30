# macOS vPod Simulator Verification (2026-12-29 / 2026-12-30)

Target branch: `platform/macos` (`vpod-port`)
Host: Apple M1 MacBook Air (macOS arm64, universal `arm64 + x86_64` Ventura 13.0+ build)
CPU engine: Native ARM64 JIT (`runner-host` md5 `f5959377c46e92ed8e7508d11399e079`, `VPOD_EMU_MODE=performance` default / `accurate` toggleable)

## Verified Builds

- **Direct / Sideload Universal Binary (`platform/macos/.build/vpod-mac`)**:
  `Mach-O universal binary with 2 architectures: [x86_64] [arm64]`, `-mmacosx-version-min=13.0`.
  M14 firmware payloads staged to `platform/macos/.build/staged-firmware/` (`reprise.bin`, `osos.bin`, `extensions/`, `Firmware-38.9.0.5`).
- **App Store Flavour (`platform/macos/.build/vpod-mac-store`, `-DVPOD_STORE_BUILD`)**:
  Compiled cleanly with Rockbox UI Simulator branding and Apple-binary-free staging + Developer Menu zip installers.
- **Native macOS Host Helpers**:
  - `platform/macos/.build/podium-library` (native arm64 binary iTunesDB + Artwork builder)
  - `platform/macos/.build/iridium-youtube-ctl` (native arm64 YouTube Music auth/search/playlist/M4A helper)
  - `platform/macos/vpod-host-ctl`, `vpod-install-ctl`, `vpod-library-ctl`, `vpod-drive-ctl`

## Automated Self-Check (`./platform/macos/test-macos-host.sh`)

All 7 checks **PASS**:
1. `vpod-host-ctl` capability gating (`remote=yes`, `youtube=yes`, `wireless=no`, `fm-state available=0 mode=off`, `bt-state power=off`, `system-poweroff` flag)
2. Native `iridium-youtube-ctl auth-state` (`signed_in 0`)
3. `vpod-drive-ctl init`: `Preferences.seed` installed + macOS `.y2` markers set ONLY for `youtube-music`, `extension-manager`, `power-off`, `reprise-update` (absent for `y2-radio`, `wifi`, `bluetooth`, `usb-sync-charge`, `y2-tvout`)
4. `vpod-install-ctl --list extension` (lists `youtube-music`, excludes Y2-only `y2-radio`)
5. Folder-to-iTunesDB + Photo Database sync (`tracks: 1`, `photos: 1`, `iPod_Control/iTunes/iTunesDB` & `Photos/Photo Database` verified via `mdir`)
6. `hdiutil` Finder mount (`/Volumes/VPOD`) & clean unmount/sync round-trip
7. Guest firmware preparation (`reprise`, `osos`, `rockbox`)

## Live Simulator & CoreAudio Verification

- **Liquid Glass + Transparent Center Select Annulus (`reprise-liquid-glass-annulus.png`)**:
  Full-brightness 320x240 RepriseOS Main Menu (`Music`, `Videos`, `Photos`, `Podcasts`, `Extras`, `Voice Memos`, `Settings`), floating top Liquid Glass bar with top-left Close/Minimize, left **HOLD** switch pill, centered `RepriseOS` selector, and Audio/Drive/Settings controls; Click Wheel outer annulus ring with 100% transparent center OK/Select cutout revealing window glass material behind it.
- **Liquid Obsidian + Navigation + CoreAudio PCM (`reprise-obsidian-annulus-playing.png`, `stats-obsidian-audio.json`)**:
  Live wheel & Select navigation into `Music > Album Artists` (`frames: 22` in short capture; `frames: 55`, `is_playing: true`, `pcm_bytes: 3,592,192`, `pcm_non_silent_bytes: 270,336` at `44100 Hz`, quiet host volume `0.20` in full playback capture `stats-audio.json`).

## Not Verified Yet

- Paired simultaneous camera/microphone comparison with a physical iPod Classic (macOS host simulator lane; real Y2 + Classic hardware belongs to live-lab).
- Live Google TV OAuth YouTube Music sign-in with an owner's account (`auth-state` verified cleanly without storing credentials).
- Live Apple Music `iTunesLibrary` import of user-purchased tracks (linked and type-checked against `iTunesLibrary.framework`; not executed against personal Music library during automated verification).
- Native Intel x86_64 Mac runtime execution (universal x86_64 slice compiled and lipo-verified on M1; no Intel Mac hardware attached).
