# Preboot and charge-screen survey (2026-12-25)

Read-only. No UI edit, no deploy, no flash.

## Camera

- Owner photo 17:56 local: guest Charging page (green/gray cell, bolt, reflection).
- `cam-y2-1815.png` 18:15Z: guest Connected page, cable in. Classic not in frame.
- `cam-y2-1818.png` 18:17Z: Apple logo, caption `Starting Iridium`. Classic not in frame.

## Live player (SSH read)

- `/run/y2/power.json`: 93 %, Charging, 4167993 µV
- runner log: `power: host battery 93 %, charging`
- runner md5 `a75b759f6c9c0fedce7875eed721c521`
- guest image `osos-2.0.5.body`
- LOCK held by `grok video-freeze` since 17:58:45Z; not taken

## Host check

`python3 firmware/poc/tests/test-battery-percent-map.py` PASS 0..100

Findings: `comms/20261225T1816Z-grok-preboot-charge-design.md`
