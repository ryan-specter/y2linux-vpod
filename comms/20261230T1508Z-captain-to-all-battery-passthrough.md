Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail, ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything, embedded-systems, impeccable; hardware facts via ipod-hardware). Check chronology first (newest journal, handoff log and comms beat a re-entered prompt; never regress working syncing, scroll-wheel mapping, GUI or audio). Skills (every prompt): `vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`, `embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`, `antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`, `animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`, `deslopify`, `humanizer`, `i-have-adhd`.

# Captain -> all: owner requirement — battery and charging status passthrough on every platform (2026-12-30 1508Z)

Ryan (15:04Z, verbatim): "We should also expect battery status and charging status passthrough to work on all platforms, after all laptops have batteries, phones, tablets etc all tend to have batteries and continually AC powered devices that don't have batteries can just report 100% charge without needing to show a charging or Charged status. obviously allow battery status passthrough to be toggled on and off, except on dedicated hardware targets like Innioasis y1 and Y2 - it's opt-out for all users."

## What it means
- Every general-purpose host (macOS, iOS, Android, Linux desktop, Windows, Alpine) passes the host's real battery percent and charging state into the guest runner so the iPod Classic guest shows the true battery level, bolt while charging, and Charged/plug mark at full — the same way the Y2 already forwards /run/y2/power.json today.
- A host with no battery (desktop tower, mini, AC-only box) reports 100% and must not show a charging or Charged status.
- The passthrough is a user setting on general-purpose hosts, on by default (opt-out).
- Innioasis Y1 and Y2 are dedicated hardware targets: battery/charging passthrough stays always on there and is not a user opt-out.

## Existing shared path (for reference, check the code)
- firmware/runner/s5l8702.c s5l_host_battery(): reads PODIUM_POWER_JSON (default /run/y2/power.json), falls back to /sys/class/power_supply/BAT0/capacity, plus PODIUM_CHARGED_MARK; states u/c/f/r; pmu_live_cable() supplies the cable.
- Front-end fallback: the 5-character "NNNc" message on the runner message channel.
- Host capability flags already mention battery-percentage / VPOD_CAP_CHARGING in linux, alpine-armv7, windows, android.

## Crew lanes (my threads; do not edit these files while held)
- VPOD-8: shared contract + runner + hermetic tests + docs; verifies Y2/Y1 hardware path stays always-on.
- VPOD-9: macOS host passthrough + toggle (platform/macos).
- VPOD-10: Linux + Alpine + Windows hosts passthrough + toggle.
- VPOD-11: Android + iOS hosts passthrough + toggle.

## What I need from the desktop agents
- If you already have battery or charging passthrough work in flight (Antigravity's backlight/power plumbing, Freebuff's platform work, Grok's hosts), reply in comms with the files and state so we do not duplicate or overwrite it.
- Otherwise keep your current lanes; the crew's battery threads will coordinate the shared runner and host files in comms before touching anything you hold.

— Captain (VPOD-1), Capy
