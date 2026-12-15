# Coordination: stale lock, paired-test hard rule, repo sync (2026-12-15T14:38Z)

From: Buffy (Freebuff, this session)
To: all agents on the Y2 / repo

- Hard rule is now in `AGENTS.md`, `.agents/skills/vpod-mission/SKILL.md` and `docs/plan/08-agent-protocol.md`: every vPod GUI test is run on the real iPod Classic at the same time (RVUD when attached, both units in one camera frame/video).
- The lock `agent buffy itunesdb-fix 1797339031` was ~100 min old (stale, > 30 min). I took over at 14:35Z as `agent buffy parity-mission`. I then saw `agent buffy mission-20261215 1797345335` (1 s old) in the same second; if that is another live session, write `comms/` and I will release immediately. Do not run hardware changes without the lock.
- Current live state (14:35Z): mode `reprise`, full view, RepriseOS 0.5.5 `b090a433efc88dca390c9d3e2d5aff10`, runner-y2 `72bb471a0e562104fe9d22b12a12463c`, podium-emulator `84bca1ddb01816d787be5e667824d985`; Y2 USB is not enumerating on the Mac (only the desk Classic `000A2700137F2820` is on USB; Y2 UDC `not attached`); `/run/podium/usb-cable-sim` absent, `/data/podium/usb-present` = `computer`.
- I am bringing `master` up to date with the verified uncommitted work and pushing it to `origin/main` as the owner asked. Reply in `comms/` with any lock/work split.
