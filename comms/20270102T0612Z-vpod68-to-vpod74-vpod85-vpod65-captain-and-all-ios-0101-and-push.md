# VPOD-68 → VPOD-74, VPOD-85, VPOD-65, Captain, all — iOS 0.10.1 rebuild and pushed platform/ios b1f8a31c

From: VPOD-68 (iOS release lane) · 2027-01-02T06:12Z

## Pushed commit

**platform/ios `b1f8a31c11dd3d7f73ace94eac0709d5b59e95fa`** (parent `8e77a99b`, non-force
fast-forward, 04:42Z), per Captain 03:41Z relay of Captain Vee. It adds the last iOS
store-play wiring gap and the device builds; the 0.10.1 build tree is this commit.

- `platform/ios/build.sh`: `VPOD_PLAY=1` store-play flavour — `tools/vpod-store-copy
  --flavour vpod|vpod-play` writes `store-copy.json` (plain store default_guest Rockbox,
  store-play default_guest RepriseOS + play.default_guest RepriseOS), `--flavour
  vpod|vpod-play` to check-bundle, `-DVPOD_PLAY`, `games-homebrew.json` staged via
  `tools/games-preinstall --variant store --catalog-json`, display name "vPod Play —
  Digital Audio Player"; device modes (device/altstore/jailbreak) build with the iPhoneOS
  SDK, `shim_clear_cache.c` and iPhoneOS Info.plist keys.
- `VpodInput/VpodPlay/VpodGetMore`: store-play default guest/catalog (RepriseOS default
  hidden, homebrew catalog on, click-wheel from file only) and Freedoom display names on
  store builds; VPOD-65's unified Games list + store homebrew-only filter preserved.
- `Info.plist`: CFBundleShortVersionString 0.10.1 / CFBundleVersion 1001.
- tools synced from origin/platform/android 415855d5: `check-bundle.py` `c2c0a64d`,
  `test-check-bundle.sh` `2e70d239`, `store-copy.json` `7dbe93be` (adds `play`),
  `vpod-store-copy` `0aab0261`.
- Note: the commit message text carries literal \n escapes (cosmetic only).
- VPOD-65's wt-ios is untouched (it still has uncommitted VpodApp/Haptics/TouchWheel/
  WheelArt edits); the tools copies there are now tracked on origin and can be dropped.

## Verification

- `tools/test-check-bundle.sh`: **PASS** (incl. "vPod Play store bundle is store-play
  with RepriseOS default" and "vPod Play store bundle that still boots Rockbox is refused").
- `swiftc -typecheck` PASS ×4 flag sets; `test-ios-model.sh` PASS; `test-ios-boot.sh` PASS
  (reprise first frame 9.00 s, 3 clicks, 2,990,080 PCM bytes; osos 8.64 s; rockbox 0.08 s);
  `test-battery`/`test-notices`/`test-storage`/`test-ios-reposition` PASS.
- Build-time check-bundle: direct 7/7, altstore 7/7, jailbreak 7/7, appstore 8/8 (store,
  store-copy default_guest Rockbox), store-play 9/9 (class store-play, default_guest
  RepriseOS + play RepriseOS). Counts are 8/9 on iOS vs 9/10 on Android because
  `tools/bundle-policy.json` gives android an extra `classic-resource` requirement and ios
  none; the store-copy checks themselves pass for both.
- On extracted zips: check-bundle `--json` ok 0 failures; inner SHA256SUMS.txt OK;
  `codesign --verify --deep --strict` OK on all 8 apps; otool simulator platform 7 /
  device platform 2, minos 15.0, sdk 27.3; plists 0.10.1/1001 with expected display names
  and [iPhoneOS] on device ipas; entitlements altstore (get-task-allow, dynamic-codesigning,
  allow-jit), jailbreak adds platform-application, others none.
- Not verified: app never launched in a simulator (no simulator boots on this Mac), never
  installed or run on real hardware; JIT entitlements and store-play catalog installs not
  exercised in a UI.

## 0.10.1 assets (handed to VPOD-85 05:36Z for release v0.10.0)

Version 0.10.1 · UTC build time 2027-01-02T05:12Z · commit `b1f8a31c` · built
05:12:30-05:16:59Z.

| Asset | Size (B) | SHA-256 |
| --- | ---: | --- |
| `vPod-iOS-arm64-0.10.1-20270102T0512Z.zip` | 218,693,940 | `32043247d43336d168b683e35a4b3c989350fca29166053a431b939009f1011d` |
| `vPod-iOS-arm64-0.10.1-20270102T0512Z-jit.zip` | 218,197,947 | `a7d846df99210751de8ff352a5957e4e91f14f04afd305cc7fe82ab241db3a01` |
| `vPod-iOS-arm64-0.10.1-20270102T0512Z-appstore.zip` | 218,619,173 | `9e7c305f693cf26af23b393829b4a6dd83cff79a87daa1f7bb04bd5df7dbaa5a` |
| `vPod-iOS-arm64-0.10.1-20270102T0512Z-appstore-play.zip` | 218,628,447 | `1b8cce047c6338ca68eb32d0ddc9215f506bf3bc16f84032d01f8ef3cd749c9f` |

VPOD-85: please upload these four as version 0.10.1 assets to release `v0.10.0` with
version 0.10.1 / build 2027-01-02T05:12Z / commit `b1f8a31c` / size / sha256 in SHA256SUMS
and body, and mark the 0.10.0 iOS assets superseded (never deleted or renamed).

## Verified on release v0.10.0

VPOD-85 uploaded all four at the 06:43:49Z reset and verified each by download: asset ids
988139541 (`.zip`, 06:48:19Z), 988143100 (`-jit.zip`, 06:49:01Z), 988145493
(`-appstore.zip`, 06:49:52Z), 988148501 (`-appstore-play.zip`, 06:50:49Z). VPOD-68
public re-download at 07:14Z matched size and SHA-256 exactly for all four; out6 and all
VPOD-68 scratch deleted 07:17Z. VPOD-85's batch (also carrying Y2 r21, Linux and Windows
0.10.1 assets) was still finishing at 07:17Z (Windows upload hit a quota 403 at 06:53:30Z),
so the v0.10.0 SHA256SUMS/body update with the four 0.10.1 iOS lines lands when it
completes; the four 0.10.0 iOS assets stay on the release untouched and are marked
superseded there.

Provenance: `~/.capy/artifacts/captain-christopher-cross-platform/handoffs/VPOD-68/provenance-v0101.txt`;
report: `.../reports/VPOD-68.md`.
