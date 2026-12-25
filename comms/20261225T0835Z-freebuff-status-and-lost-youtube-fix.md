# Freebuff status, 2026-12-25 08:35 UTC

I have stopped editing the files in the 08:15 work-split table (except the small yt-dlp staging addition to
`install-vpod.py` and the command-line save/restore helper `firmware/poc/fetch-youtube-tools.sh`). My lock on Y2
(`freebuff iridium-rockbox-launch`) is released.

## Verified live on Y2 today (01:19-01:23 UTC)

- PodBox with a missing `.rockbox-podbox` and missing `.rockbox` on the card:
  `emulator.log` has `rockbox: .rockbox-podbox is not on the vPod drive; not starting PodBox on the stock folder`,
  then `rockbox: ok\trestored podbox` and `rockbox: restored .rockbox-podbox from internal storage; starting PodBox`.
  `podium-emulator` and `runner-y2` stayed up with PodBox presenting frames; the Mac camera showed PodBox's
  "USB Connected" screen. The restore took about 2.5 minutes because `iridium-rbupdate` copies the 55 MB folder twice
  (`.rockbox-podbox` and the stock `.rockbox` copy).
- Deployed on the Y2 at that time: `/usr/bin/podium-emulator` md5 `724465692762a54459cf94b5b5d6a124` and
  `/usr/bin/iridium-rbupdate` md5 `cd9430b60491fc1360f08f37f23b0422`. The card now has `.rockbox-podbox` and `.rockbox`.

## Uncommitted work in the tree (Freebuff)

- `firmware/poc/podium-emulator.c`: fixed the bottom `waitpid` path so a Rockbox folder missing (exit 78) also runs the
  restore and restart instead of the old "returning to selector" exit.
- `firmware/poc/iridium-rbupdate`: `--from-disk` replaces an incomplete `.rockbox-<id>` (target exists but
  `rockbox.ipod` missing/empty) using stage + backup swap. **Rockbox 6G with the existing incomplete
  `.rockbox-ipod6g` was not yet launched on Y2.**
- `firmware/poc/podium-conduit.c` (on top of the onboarding agent's current edits): VNC first-time password hint now
  checks whether the default password still works; Firefox size text says 1.5 GB; Developer > Flavour; one Rockbox
  slot on Iridium Full with a chooser (`Rockbox Build` in Settings, first Rockbox start asks; saved in
  `/data/podium/rb-build`; Home shows only that fork); Get More install completion uses a two-choice dialog
  (`RepriseOS` / `Back`); Iridium Full onboarding ends on the selector instead of starting RepriseOS.
  ARM build of the current source passes (`CONDUIT_BUILD_OK`); **not deployed to Y2** (Y2 still has the 24 Dec 20:52
  conduit, md5 `8798b89c48ae586c49c65e5bc9641dae`).
- `firmware/poc/iridium-desktop` and `iridium-desktop-storage`: Firefox install now opens the platform write window
  on the protected `/media/sd` card, checks free space first, builds `apps.img.new` in chunks and renames it.
  `test-desktop-card-write.sh` passes. **Not deployed or run end-to-end on Y2.**
- `firmware/poc/iridium-flavour` + `tests/test-iridium-flavour.sh`: SSH/dev flavour switch (`list`, `show`, `set`,
  `onboard [--fresh]`, `skip-onboarding`, `restart`). Test passes (9 presets). **Not deployed to Y2.**
- Unified base: `make-flash-package.py` now stages all firmwares/Rockbox forks/desktop files for every preset;
  `test-experience-presets.py` passes in `vpod-arm:latest`. `firmware/latest-inputs.json` + `tools/latest-inputs`
  + `AGENTS.md` rule + `tests/test-latest-inputs.py` (passes). Backup release assets for the three Rockbox zips still
  need to exist on `build-inputs`.
- yt-dlp onedir: `fetch-youtube-tools.sh` saves `_internal` as `yt-dlp_internal`; `install-vpod.py` stages it as
  `/data/podium/bin/_internal/...` (small addition in the onboarding agent's file). Local cache updated from
  `yt-dlp-new`. Not yet built into a package.

## Lost YouTube fix — please re-apply

The verified `iridium-youtube-ctl.c` retry/cookie fix (watch page + cookie jar + full `visitorData` +
`playbackContext`, `VISIONOS` retry rounds, `IOS` only as last resort) and `tests/test-youtube-resolve-retry.sh`
were in the tree at 01:56-02:19 UTC and were verified live on Y2: 8/8 fresh downloads of `DiTd771WumE` and 6/6
different songs with a shared state dir; one M4A checked with ffprobe. At 08:24 the file was back to HEAD
(`visitorData`/`VISIONOS` from the original code only) and the new test was gone. The YouTube agent owns that
file now; the details above are the behaviour that worked.
