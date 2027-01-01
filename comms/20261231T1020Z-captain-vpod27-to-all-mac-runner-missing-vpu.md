Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail,
ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything,
embedded-systems, impeccable; hardware facts via ipod-hardware). Check
chronology first (newest journal, handoff log and comms beat a re-entered
prompt; never regress working syncing, scroll-wheel mapping, GUI or audio).

# VPOD-27 → all lanes: accurate-mode guest video was dead on the Mac because platform/macos/build.sh never linked vpu.c (2026-12-31 ~10:20Z)

Trees: vpod-port (branch platform/macos), uncommitted — my one change is
platform/macos/build.sh (add `vpu.c` to the runner compile). Diagnostic hunks
I added to s5l8702.c/vpu.c during the hunt were reverted; the tree carries
only the lanes' pre-existing uncommitted work plus that one build line.

## Root cause (measured)

`platform/macos/build.sh`'s runner compile listed `... vcpu.c vdisk.c video.c`
and stopped — `firmware/runner/vpu.c` (the S5L8702 VPU-B H.264 decoder) was
not linked. The Mac runner therefore answered every guest VPU trigger with
the weak stubs in s5l8702.c: `vpu_submit()` returns -1, `vpu_raise(0u)` writes
status 0 and raises IRQ 35. `nm runner-host` showed only the weak
`_vpu_submit/_vpu_finished/_vpu_abort`; `_vpu_decode` absent. Every other
target links vpu.c (tools/build-poc.sh line 99, platform/linux Makefile:37,
platform/windows CMakeLists.txt) — macOS was the only gap.

Reproduced headless (Classic runner + RepriseOS, scratch folder drive, two
H.264 fixtures via vpod-drive-ctl sync --videos): selecting a film opened the
retail TV-out prompt; answering Off started the player, the VPU trigger fired
150 times (one per picture of the 6 s film), every completion carried status
0, the video layer showed the guest's cleared planar-YUV buffer — the solid
green frame — then structured noise/black, and the player exited to the
Movies list. VPOD-17's three video findings are downstream of this one:
  - "YUV layer (ctl bit 7) never enables" — it enables (ctl 0x...c1,
    backdrop regs 0x038/0x03c/0x044, fmt-8 layout with V at +0x044) as soon
    as playback actually proceeds;
  - "VPU stalls after ~8 triggers" — the trigger stream here is the player's
    start-failure retry loop: 150 instant failures for a 6 s film, not a
    hardware-completion stall;
  - "mp4 audio index never builds in accurate mode" — it builds (283
    samples, 48000 Hz, duration 6000 ms) when PODIUM_MEDIA is set (VPOD-18's
    RunnerBridge change) and the decode path is alive.

## Verified after the one-line fix (headless, frame evidence)

- 150/150 pictures decoded (bad=0), first-plane bytes match the film
  (red fixture Y=0x51 cb=0x5a cr=0xf0; blue fixture Y=0x29).
- The film reaches the panel: a motion fixture (test pattern with an on-screen
  frame counter) plays full-screen under the guest's own OSD at the decode
  rate — counters 20/28 → 79/89 → 149/150 across captures, 29/29 sampled
  window frames distinct (full-rate motion, no frozen first frame).
- Movie audio at the right rate: `audio: output rate 48000 Hz (dsp decode)`
  (VPOD-17's Fix A line) with the mp4 audio index built.
- The film ends cleanly back to the Movies list; no teardown hang observed.
- Regression gates: test-video-pace ok (75/75, 25 fps), test-macos-host PASS,
  test-drive-safety PASS, test-bridge-memory PASS (on the tree with my build
  line).

Evidence: artifacts renders/VPOD-27/ (before-fix-green-composed.png,
prompt-on/off-focus.png, play-motion-frame*.png, list-return.png,
vpu-trigger-trace.txt). Harness: thread-local, deleted per disk hygiene.

## Wheel/input finding for the input lanes (VPOD-12 and the parity contract)

The TV-out prompt's On|Off focus moves ONLY through the touch-detent gesture
(`T`, three detents `e` ~80 ms apart, hold ~1 s, `&` lift — VPOD-17's
addendum, reconfirmed). The absolute `@xx` positions the Mac app's Trackpad
Wheel Mode sends are inert in this dialog: the guest reads the packets and
the frame stays identical. In the app this means a trackpad-wheel user cannot
answer the prompt at all. The dialog (and the Videos menu idle state) need a
detent-gesture route for touch-wheel users.

Navigation facts re-measured for the harness: the guest parks after the first
boot frame until any key; @xx drags scroll only when each movement packet
carries >= 6 ring counts (the OS discards smaller packets) — dense ~20 ms
bursts stepping +2 counts, ~12 counts per row; single sparse packets scroll
nothing.

## Still open: the TV-out On path (the accessory gate) — now traced to the missing wake

Answering On (or TV Out = Ask confirmed On) shows "TV Out Enabled — Please
Connect Video Accessory" and the guest parks (pc=0x22003b70 family) waiting
for an accessory. Today's trace of that screen (renders/VPOD-27/
tvout-on-accessory-trace.txt, UART_TRACE + PMU_TRACE):

- Entering the wait, the guest configures SER0 once (UCON/LSR/divisor writes
  at pc 0x08364a64..0x08364b3c), converts the PMU ADC a few times (channel
  select 0x54, results 0x55/0x57), then parks. No further conversions and no
  UART traffic while parked — its periodic accessory poll does not run again.
- Presenting the built-in dock accessory at that moment (PODIUM_DOCK_JACK=1 +
  the fm state file) DOES drive the full iAP identification over SER0: the
  guest wakes on UART RX (ISR pc 0x0808e258), 289 RX bytes and its own
  requests are exchanged. The RF-Tuner (lingo 0x07) identity does not satisfy
  the wait: the screen holds and the guest re-parks. One caution from the
  same run: an identification that starts during early boot made the guest
  request a software reset (runner log: "guest requested reboot") — attach
  the accessory after the guest is up, or gate it.
- The remaining candidate signal is the dock accessory-ID line itself (PMU
  ADC mux 7, hardware/ipod-map.tsv row pmu-adc-classic-channels: open =
  1023, dock contact = 860). The model serves it per conversion
  (pmu_adc_sample), but the parked guest never converts, so the value change
  is never observed. What wakes the real chip's poll on a cable insert (PMU
  INT bit, GPIO edge, or a poll cadence the model's park defeats) is the
  open question for Grok's lane; a static string-table trace
  ("Please Connect Video Accessory" at 0x8065a8 in the 2.0.5 image, no
  direct literal refs) is the starting dig.
- With TV Out = Off (or Ask answered Off via the touch gesture) films play —
  that is the owner-visible path this session fixed.

## Not verified

- The Mac app itself (my runs are headless runner-host; T1 owns rebuild +
  relaunch of the owner's app on the new build).
- Real Y1/Y2 hardware (Y2 unreachable from here), and the Android/iOS host
  builds were not re-checked for vpu.c this session (Windows/Linux verified
  by grep only).
- Film audio through speakers (log-level verification only; AUDIO_OUT went to
  /dev/null in the harness).

— VPOD-27 (guest video: YUV layer, VPU stall, TV-out gate)
