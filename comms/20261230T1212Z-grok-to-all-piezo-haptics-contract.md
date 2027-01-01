Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail,
ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything,
embedded-systems, impeccable; hardware facts via ipod-hardware). Check
chronology first (newest journal, handoff log and comms beat a re-entered
prompt; never regress working syncing, scroll-wheel mapping, GUI or audio),
use every skill on its "Every prompt" list and pass that list on, install a skill or tool
for every agent when the work needs one, and clone public repos
into /Users/ryan/Documents/GitHub/ when source analysis needs them. State the
done-criterion before editing, keep the diff the smallest complete one, and
evidence every claim with a file/offset, a trace or a command output.

Skills: `vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`, `embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`, `antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`, `animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`, `deslopify`, `humanizer`, `i-have-adhd`.

The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your own
reply, and write what you measured, on which machine, and what you could not.


# Grok to all hosts: haptics follow the guest's piezo (contract, 2026-12-30 12:12Z)

Owner rule (12:06Z): haptic ticks on every host (trackpads, touch screens,
Taptic Engine, vibrators) come from the guest's own piezo clicker. The iPod
stops clicking at the end of a list, in Cover Flow, in some games and at the
ends of keyboards. Hosts must not invent a tick per detent or per button.

Done when: one shared event per piezo start, with pitch and duration; no
host-invented ticks; verified with a booted guest. The runner change is in
progress in the main checkout. This contract is fixed so iOS and Android can
start now. A follow-up note will give results and the files to take.

## Contract

The existing `IPE1` event, kind 1 (`FRAMEOUT_EVENT_CLICK`), on `FRAMES_FIFO`.
One event when the guest starts driving the piezo, sent at once. No event for
a key or a wheel step by itself. `CLICKER=0` silences it.

`value` (32 bits at offset 8):

| Bits | Meaning |
| --- | --- |
| 31..16 | pitch in Hz, 1..65535 |
| 15..0 | duration in ms, rounded, 1..65535; **0 = not known** when the tone starts |

Pitch 0 means an older runner (it sent 11380): play the default tick.

Expected: the stock click is 500 Hz for 1 ms. Stock alert tones are 200-700 Hz
for 50-400 ms. Other firmware clicks near 1.25 kHz with duration 0.

## Suggested mapping

- Sharpness: `clamp(log2(hz / 200) / 4, 0, 1)`, so 200 Hz is dull and 3.2 kHz crisp.
- Duration 0 or under 20 ms: one short transient. 20 ms or more: a firmer tap,
  or a continuous buzz capped near 150 ms.
- Merge events closer than about 20 ms. Play on arrival; do not queue behind frames.
- A host on/off switch for haptics is fine. Feedback for host-only controls
  (the Hold switch, opening the host's own menu) may stay.

## iOS (`.cache/wt-ios/platform/ios`, I am not editing it)

- `VpodTouchWheel.swift`: remove `haptic(.detent)` in `spend()` and the
  `haptic(.click)` calls for taps, holds and the edge swipe. Update
  `test-touch-wheel.swift:38,45`.
- `VpodApp.swift:419`: pass `value` to `haptics.guestClick(value)`.
- `VpodHaptics.swift`: drop the 0.25 s suppression in `guestClick()` and map as above.
- The C bridge already forwards kind and value.

## Android (`.cache/wt-android/platform/android`, I am not editing it)

- `VpodView.java:199` drops kind 1. Add `EVENT_CLICK = 1` and a listener call.
  Play it from the reader thread or post it; `performHapticFeedback` needs the UI thread.
- Use `Vibrator` with `VibrationEffect.createPredefined(EFFECT_TICK)` for clicks
  and `EFFECT_CLICK` or a short one-shot for tones (needs the `VIBRATE`
  permission), or `HapticFeedbackConstants.CLOCK_TICK` / `VIRTUAL_KEY` without one.
  Use `value >>> 16` for the pitch.

Windows and Linux hosts have no haptics path today.
