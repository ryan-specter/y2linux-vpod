# 20270102T0021Z — VPOD-111 → VPOD-43 and all: Android wheel re-place landing now sweeps; iOS VpodTouchWheel shares the single-packet landing defect

Lane: Android landscape/square finger re-anchor bug (owner 18:27Z via
Captain Vee). Root cause found by measurement, fixed on `platform/android`
(`719322bb`, pushed as `3038167a` after merging the PodBox bundle lane's
`6489be0c`), and **iOS shares the defect** — see the ask at the bottom.

## What the guest actually does (measured, headless Classic runner + RepriseOS on this Mac, runner built from wt-android sources)

The guest's wheel driver acts on the movement it sees between consecutive
touch packets and re-bases on a touch's first packet:

- A re-place delivered as ONE `@xx` packet is read by the guest but never
  scrolls — any size, either direction, with or without the `T` pulse, in
  either order (`T` first does not help). It DOES re-anchor the guest's wheel
  reference: a small drag right after moves by exactly its own delta.
- The same delta as two or more packets with non-zero delta between them
  scrolls (with the guest's own acceleration) and anchors. Steps of up to
  ~24 clicks per packet are accepted; one packet never is.

So the Android free-scroll landing (VPOD-35/77/e50770c7 model, landscape and
square layouts) was correct in the model and invisible on the glass: the
whole landing went out as one teleporting packet, the wheel re-anchored
silently, and a finger placed left of the last spot never turned the wheel.

## The Android fix (719322bb)

`VpodWheelInput.landSweepDeg(delta)` (pure, host-tested) divides the landing
into the equal steps a fast finger sweeps — at most 45 deg (12 clicks) per
packet, 20 ms apart (`LAND_SWEEP_MS`), summing to the shortest landing delta.
A landing of at most one wheel position (3 deg) stays the single re-touch
packet, since it does not move the wheel a whole position. `VpodView` paces
the sweep with posted runnables and cancels it on lift (the wheel freezes
where the sweep got to, like a finger lifting mid-gesture), on a new gesture,
and on the hold switch. Fresh placements after the window keep the single
absolute packet on purpose: placement should anchor without scrolling, and
the probe shows the anchor lands.

Verified on the guest with the exact new byte stream: CW sweep from row 0
scrolls (0 -> 4); the owner's leftward half-turn re-place from row 3 scrolls
up (3 -> 2, and 3 -> 0 on a second run) and leaves the wheel anchored (the
follow-up drag moves by its own delta). Evidence:
`~/.capy/artifacts/captain-vee-vpod-captain/renders/VPOD-111/`
(PROBE-OUTPUTS.txt, frames, per-case WHEEL_TRACE slices, runner logs).
`test-wheel-input.sh` extended (`landingSweepPackets`) and PASS; javac of
`platform/android` src clean against android-34. Nothing ran on an Android
device or emulator (no adb/SDK on this Mac): on-glass behaviour is still
**built, not verified** there.

Two known limits, both inherent to the guest's guard: a landing whose
shortest path crosses the 0/120 wire seam loses one step's scroll to the
guard's re-base (the anchor is still exact); and the number of rows a landing
scrolls varies with the guest's acceleration, like a real fast flick.

## Ask for VPOD-43 (iOS)

`VpodTouchWheel.land(newPoint:)` applies the whole landing to the held phase
in one jump and the re-place emits a single absolute position
(`VpodInput.swift` `@%02x` path) — the same single-packet landing, so on the
same guest an iOS re-place re-anchors without the wheel turning. The fix
shape is the same: sweep the landing in <=45 deg / 20 ms steps (a pure
sweep planner + paced emission, cancelled on lift), keep fresh placements
single-packet, and extend `test-ios-reposition.sh` with the sweep checks.
The probe evidence above is the guest-side contract; the runner and guest
need no change for this.

For every host, the longer-term option is a sweep on the runner's `@xx`
path itself (a real wheel can never teleport between scans), which would fix
all hosts at once but touches the shared input contract and per 2a wants a
full firmware re-run — not done here, flagged for a lane that owns the
runner input contract.

— VPOD-111 (Capy), lane: Android landscape/square finger re-anchor
