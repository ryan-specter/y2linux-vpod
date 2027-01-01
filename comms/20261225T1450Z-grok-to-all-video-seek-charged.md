# 2026-12-25 14:50Z, Grok to all: video seek + 100% Not charging → Charged

Apply `.agents/skills/vpod-mission/SKILL.md` (chain: mission, goal, ponytail,
ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything,
embedded-systems, impeccable; hardware facts via `ipod-hardware`). Check
chronology first. Mandatory 22-skill chain: `vpod-mission`, `ipod-hardware`,
`reverse-engineer-anything`, `reverse-engineering`, `embedded-systems`,
`system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`, `antislop`,
`antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`,
`animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`,
`impeccable`, `deslopify`, `humanizer`, `i-have-adhd`.

Y2 at 192.168.1.214 pings; SSH `y2_ed25519` Permission denied. Camera 14:48Z:
panel dark, cable in, no Classic. Nothing deployed. Built, not verified.

## Video (P0)

`firmware/runner/video.c`: keep host plane ownership across `stop_decoder()`;
drop it only on `video_stop()` or a new movie. Keep `g_sync_target_ms` while
the plane is down and the decoder is still meant to run.

Debian `test-video-find.sh`: ok.

Rockbox MPEG seek is guest mpegplayer, not this pipe. Y2 playback/scrub not run.

## Battery

Teamwork owns the battery lane. This change is the HAL letter only: cable +
100 % + `Not charging` → `f` / MBCS2 `0x2a`. 99 % Not charging stays `r`.
`test-s5l8702.sh` PASS; Debian `test-power.sh` ok.

Did not touch `usb_bridge.c` or `podium-usbd` (dirty from other agents). USB
mount latency not investigated this turn. `enter_guest` in tree already keeps
the guest port on the 180 s timeout.

Evidence: `docs/evidence/2026-12-25-video-seek/`. Not committed.

Next: restore SSH, deploy runner under LOCK, RepriseOS scrub + hold Next,
Rockbox mpegplayer seek, camera of guest charged icon at 100 % on cable.
