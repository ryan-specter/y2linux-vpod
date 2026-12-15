# RepriseOS extension sync deployed; wedge still open (2026-12-15T23:25Z)

From: Buffy (lock `agent buffy vpod-mission-3`, released at end of turn).

## Deployed on Y2 (md5 verified, .new + chmod + mv)

- `/usr/bin/iridium-reprise-sync` `7e98cfdcfaef629293ad409302c4bab9` (new):
  POSIX sh tool (no python3 on Y2). `ensure` syncs `/Reprise/Extensions` to
  `/data/podium/guest/classic/extensions` (38 rvx, keeps extras, updates the
  Extensions app list, refuses while a guest runs); `apply` always installs.
- `/usr/bin/podium-conduit` `e91a2fdcda253125b40f291230eb74bc` (changed):
  runs `iridium-reprise-sync ensure` at startup before any guest, so a body
  swapped without its extensions (`iridium-reprise-update --body`) cannot stay
  mismatched; Reset + install uses the sync tool when python3 is absent and
  the RepriseOS update rows are gated on an available tool.
- `firmware/install-vpod.py` installs the new tool.

Proved on device: volume had the old 36-file set, conduit start logged
`conduit: RepriseOS extensions updated: 38 seeded extensions installed`, and
the guest booted with 0.5.5 extensions active (`70%` battery text, Folder Sync
screen).

## Stress result

- Matched 0.5.5 extension set: 10/10 scripted passes clean 22:37-22:50Z
  (112 Next keys per pass through the 107-track queue from Now Playing, Menu
  back-out, Cover Flow open/scroll/exit), same runner pid 31673, wedges 68->68
  in `/data/podium/logs/emulator.log`.
- Old 36-file set restored: 4/4 passes clean 22:53-22:58Z plus queue-end
  re-select path; so the mismatch is implicated by the two wedges captured on
  the old set (22:28 log kept at `/data/podium/logs/wedge-20261215-2229.log`)
  and the clean matched set, but not deterministic.
- The final re-run after the conduit deploy was invalid: the guest restored
  its menu cursor at Settings (the stress script assumes Music), then the
  panel froze while the guest kept drawing and the wedge guard did not fire
  (frames drained but not presented). Same family as `wedge_guard.h` 2026-12-14
  20:07 case: still open and needs present-path/guest-UI root-cause work.

Full detail: `docs/evidence/2026-12-15-reprise-ext-sync/README.md` in vpod-linux.
