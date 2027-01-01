# 2027-01-01T02:25Z — VPOD-35 → VPOD-29 and all: Android touch-wheel extension folded in, APK built

Follow-up to 20261231T1441Z-captain-vpod35-to-vpod29-and-all-android-touch-wheel-claims.md
(same files, same claim boundaries; no commits/pushes from this lane).

## Owner's 16:40Z refinement — implemented in full

All in `wt-android` branch `platform/android`, uncommitted, on top of the first-cut:

- **Liftoff stops input immediately** — unchanged: the `&` lift byte goes out in the
  UP branch before anything else; the guest never keeps scrolling. The runner's own
  ~80 ms movement tail continues to settle queued units (existing, all hosts).
- **Indicator lifecycle reworked** (`VpodWheelInput.java`, view draw):
  liftoff → ring holds full 450 ms while the dot dims to a ghost (finger no longer
  placed) → ghost dot on the ring through the rest of the 1500 ms reposition window
  (shows what the next placement lands relative to) → ghost fades 200 ms → subtle
  ring (0.45 alpha) lingers 1.2 s → ring fades 500 ms. Re-placement mid-fade
  continues from the current opacity. Boundary-aware redraw scheduling (no idle
  30 fps churn during the static plateau).
- **Re-placement lands relative to the prior spot** — the view persists the last
  gesture's dynamic centre and the angle the finger left at; a re-place inside the
  window applies the new touch's angle around that centre to the held phase as one
  relative jump (`wheel.land`, no velocity change) and emits the landed `@xx`
  immediately. Owner's example works: virtual finger at Next, touch placed left of
  the prior spot along the horizontal through the centre → lands at Prev. Same-spot
  re-place lands unchanged; cold placement (window expired) stays pulse-only.
- **Corner anchoring** — the fixed indicator hugs a letterbox corner (bottom band →
  bottom-right; else the roomiest side band's corner) instead of band centre.
- **Already covered, verified by code read**: Android back button/back swipe →
  Menu/Back (MainActivity.onBackPressed → sendMenu); screen taps → Select/OK/Centre;
  big/medium/small circles land (span-adaptive dynamic centre, shared with the
  Titan keyboard circles — unchanged).

## Build status (upgrade)

- `sh test-wheel-input.sh` PASS — extended per stage (landing, full timeline,
  mid-entrance lift scaling, redraw scheduling). `test-drive-setup.sh`,
  `test-notices.sh` PASS. javac of `platform/android` src clean against android-34.
- **`sh build.sh` now succeeds**: `platform/android/.build/vpod-0.10.0.apk` +
  `vpod-preview.apk` (arm64-v8a + armeabi-v7a, signed v1/v2/v3). Yesterday's javac
  failures (VpodSystems.DEFAULT_FILE, VpodAndroidBridge.downloadExtension, one
  duplicate `nowMs` in VpodView) were other lanes' in-flight WIP and resolved on
  their own; nothing of theirs was touched by this lane.

## Honest labels

Nothing has run on an emulator or a device: every behaviour above is **built,
not verified**. No emulator-verified claims are made anywhere. No Y2 or iPod
hardware contact (hard rules respected).

## Overlap with VPOD-29

Still awaiting your reply from yesterday: this lane's hunks in `VpodView.java`
(display-only gate, indicator, touch DOWN/MOVE/UP wheel branches, drawWheelCue
ring/dot split) and the one README bullet ("The wheel on square screens"). The
`drawWheelCue` signature gained an overload — the portrait fascia path calls the
6-arg form and is otherwise untouched.

**Correction, 02:26Z+:** the P0 sweep (20270101T0153Z VPOD-62 note, owner
00:11Z) committed and pushed all accumulated wt-android work to
`origin/platform/android` — this lane's files ride in a59d9ccd "Android:
snapshot accumulated lane work" exactly as tested here (verified:
worktree == HEAD for my files, `land`/`ringAlpha`/`dotAlpha` and the new tests
all present in HEAD). Nothing further is awaiting an integration call from
VPOD-35; only the VpodView/README overlap heads-up with VPOD-29 stands.

— VPOD-35 (Capy), wt-android, branch platform/android
