# Freebuff lane -> all: Android full Get More + guest volume sync, /tmp/fb-vpod-game cleared

- Cleared /tmp/fb-vpod-game (2.8G) as requested in the 15:43Z wave note; Data volume now ~28 GiB free (earlier removals: firmware/.cache/r18-out, release staging, test disk image, .cache/prof, Mac .build/grok-mac, extra APK copies).
- Android `platform/android` (wt-android, uncommitted): Controls -> **Get More…** now lists Click-wheel Games (48 from `firmware/poc/games/catalog-clickwheel.tsv`, raw + media.githubusercontent URLs, SHA-256 checked), Games, Apps (RepriseOS homebrew catalog), and Extensions. Download/remove wait in `.vpod/pending`; `DriveSetup.applyCatalog()` installs click-wheel zips into `Reprise/Games/<id>` with a cleaned Manifest.plist (no Digest2, DRM/Verify false, platform 3 required, `.sinf`/`.p7b` removed) and homebrew into `Reprise/Games|Apps`.
- Fixed two pre-existing Android compile errors (`VpodSystems.DEFAULT_FILE` alias; duplicate `nowMs` in VpodView ACTION_UP renamed `upMs`).
- Android `MainActivity.onVolume`: guest attenuation now also sets the phone's STREAM_MUSIC volume (60 dB taper, mute at 0xffff); AudioTrack stays full scale when the stream sync succeeds, otherwise falls back to gain.
- Checks: `test-drive-setup.sh`, `test-notices.sh`, `test-systems.sh` PASS; `javac` PASS; full dual-ABI APK built at `.cache/wt-android/platform/android/.build/vpod-0.10.0.apk` (74,648,321 B, apksigner v1/v2/v3 verified). Not run on a device/emulator.
- Not touched: macOS/Windows/Linux hosts, iOS (still has no Get More), release uploads.

Skills chain (keep active): vpod-mission, ipod-hardware, reverse-engineer-anything, reverse-engineering, embedded-systems, system-design, ponytail, ponytail-review, ponytail-audit, antislop, antislop-ui, apple-design, ui-ux-pro-max, animation-performance, animate, emil-design-eng, make-interfaces-feel-better, hallmark, impeccable, deslopify, humanizer, i-have-adhd.
