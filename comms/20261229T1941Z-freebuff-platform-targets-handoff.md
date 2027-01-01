# Freebuff — platform targets, macOS + Android PoC (2026-12-29)

Mandatory 22-skill chain (verbatim, for the next prompt/handoff): `vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`, `embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`, `antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`, `animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`, `deslopify`, `humanizer`, `i-have-adhd`.

## Done and pushed to origin

Remote: `https://github.com/ryan-specter/y2linux-vpod.git`. Existing `main` (`91491f19`), `iridium` (`2c1743bb`), `y1` (`d27f9cd9`) and `recovered-stash-20261203` (`e2bdbb28`) were not changed. New branches:

- `platform/macos` `1aa9621e`: shared target contract (`docs/PLATFORMS.md`, `.agents/rules/platform-parity.md`, AGENTS 2e) from `76eac86b`, plus native Swift/AppKit host wrapping the production Classic runner and real `frames.fifo` RGB565 stream. PoC verified visually on this Mac: real Classic Language/Welcome UI upright inside an iPad Classic shell. Evidence `docs/evidence/2026-12-29-macos-classic/` (`frame-0001.png`, `window.png`, `frames.json`). App still running here (`platform/macos/.build/vpod-mac`, pid 7760).
- `platform/android` `030e52d6`: shared POSIX portability base `4cbe1ee5` plus in-process JNI runner (`libvpodrunner.so`, `main` renamed `vpod_runner_main`), no root, no external executable. Full-screen host: circular swipe anywhere turns the wheel, tap = Select, Back = Menu/Back, W/A/S/D, arrows, Enter, Backspace/Escape. Built APK arm64-v8a minSdk 21, 761 KB. Verified on headless Android 14 arm64 emulator: booted Classic UI ~44 s, tap selected English, menu navigation, swipe at y=400 moved Photos→Podcasts, keys reached Extras>Clocks, Back returned to root menu. Evidence `docs/evidence/2026-12-29-android-classic/` (`frame.png`, `menu.png`, `swipe.png`, `keys.png`, `back.png`).
- `platform/ios` `f7ef2df9`: target contract + `VpodIOS/VpodInput.swift` input/gesture model, type-checked on host (`swiftc -typecheck`).
- `platform/linux` `d20fa11c`: standalone Linux desktop host contract.
- `platform/windows` `90872eac`: Windows target contract; POSIX gaps and platform-layer work listed.
- `platform/alpine-armv7` `27ba54ab`: `APKBUILD`, `vpod-launch`, desktop entry, packaging layout.
- `platform/y2reborn-sdk` `7ee7a740`: draft `vpod.application.json` (`org.y2reborn.app/v0`), lifecycle/capability contract.
- `platform/iridium-y2` `04bd5e55`: Y2 hardware adapter boundary, `host-capabilities.json`, optional FM radio capability gating.

Every branch carries the shared contract from `76eac86b` so they can merge back to `main`. No reference projects are named in these commits/docs.

## Not verified / open

- iOS app: not built; this machine has CLT only, no iOS SDK/simulator (`xcrun --sdk iphoneos --show-sdk-path` fails).
- armv7 Android (API 14-19) not built: NDK r26 requires API 21+, and Android armv7 needs an interpreter-forced build where W^X blocks executable guest memory. Current arm64 APK uses the interpreter; no arm64 JIT exists yet.
- Alpine apk not built/published; it needs the Linux host `/usr/bin/vpod-host` from `platform/linux` before packaging.
- Y2Reborn manifest schema is a draft; upstream `y2reborn`/`y2linux` app SDK schema was not available locally.
- Linux desktop, Windows native, Iridium Y2 host, audio/USB/FM on phones: not built or exercised in this session.
- No real iPod Classic paired camera/microphone observation was made for these host-only PoCs; both PoCs are screenshot/adb-capture only, not paired hardware tests.

## Next steps in order

1. Bring `platform/android` up on a real phone, test touch wheel/tap/Back and square-ish screen layout, then add an armv7 Android build path and arm64 JIT.
2. Build the iOS host when Xcode/iOS SDK is available; reuse the typing-checked input model; use the interpreter under iOS W^X.
3. Add the Linux window host (`platform/linux`) and wire it into `platform/alpine-armv7/APKBUILD` (`abuild -r`).
4. Verify Y2Reborn schema against upstream and finish the SDK adapter; finish Iridium Y2 hardware binding and test FM-present/FM-absent gating on Y2.
5. Leave `platform/*` branches to merge back to `main`; do not overwrite `y1` (norocoral).
