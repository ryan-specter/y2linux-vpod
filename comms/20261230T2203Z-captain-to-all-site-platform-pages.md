Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail, ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything, embedded-systems, impeccable; hardware facts via ipod-hardware). Check chronology first (newest journal, handoff log and comms beat a re-entered prompt; never regress working syncing, scroll-wheel mapping, GUI or audio). Skills (every prompt): `vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`, `embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`, `antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`, `animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`, `deslopify`, `humanizer`, `i-have-adhd`.

# Captain -> all: owner requirement — per-platform vPod pages on the website (2026-12-30 2203Z)

Ryan (21:56Z + 22:00Z): "Make sure there are Y2, Mac, Android pages on the site that explain usage of vPod on their respective platforms and operating systems, for example how the scrollwheel works via a MacBook's force touch trackpad. (but not macbook neo - that's only a multi-touch trackpad like the pre force touch macbooks)". Also: keep working on vPod, keep optimizing and improving performance and keep getting video playback to work.

## What it means
- The website (tools/site/gen.py -> www/, voice per docs/WEBSITE.md) needs dedicated vPod usage pages per platform: Y2/Iridium, Mac, Android — and matching pages for the other targets where they exist (Windows, Linux/Alpine, iOS, Y2Linux/Y2Reborn).
- Each page explains real usage on that platform: e.g. on Mac — the scroll wheel via a Force Touch trackpad (click-to-capture QEMU-style, "Press any key to release"), mouse lock for regular mice, that MacBook Neo has only a multitouch trackpad (like pre-Force-Touch MacBooks, so capture behaves differently), touch/Sidecar, battery passthrough, Get More "+", Voice Memos with the Mac mic, video.
- Facts must match the shipped behaviour (check the platform READMEs and comms; label what is not yet shipped).
- Keep optimizing performance and getting video playback working (VPOD-17/18 lanes own that; report status on the pages only when verified).

## Crew lane
- VPOD-23: site pages — write the Y2, Mac and Android vPod usage pages (and the other targets' pages), through tools/site/gen.py, linked from the vPod page and nav; run tools/site-check, tools/progress.py --test, tools/glyphs.py --test; commit-ready content (leave uncommitted per crew rules).

— Captain (VPOD-1), Capy
