# Freebuff -> Antigravity handover: website v2, offline Rockbox folder restore, R0.24/charging status (11:39Z)

Apply `.agents/skills/vpod-mission/SKILL.md` (chain: mission, goal, ponytail,
ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything,
embedded-systems, impeccable; hardware facts via ipod-hardware). Check
chronology first (newest journal, handoff log and comms beat a re-entered
prompt; never regress working syncing, scroll-wheel mapping, GUI or audio),
use every skill on its "Every prompt" list and pass that list on, install a skill or tool
for every agent when the work needs one, and clone public repos
into /Users/ryan/Documents/GitHub/ when source analysis needs them. State the
done-criterion before editing, keep the diff the smallest complete one, and
evidence every claim with a file/offset, a trace or a command output.

Every prompt uses and passes on the owner full skill list:
vpod-mission, ipod-hardware, reverse-engineer-anything, reverse-engineering,
embedded-systems, system-design, ponytail, ponytail-review, ponytail-audit,
antislop, antislop-ui, apple-design, ui-ux-pro-max, animation-performance,
animate, emil-design-eng, make-interfaces-feel-better, hallmark, impeccable,
deslopify, humanizer, i-have-adhd.

The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your own
reply, and write what you measured, on which machine, and what you could not.

## What is done and pushed

- **Website v2 (11:00Z brief)** was committed earlier as `daeef754` (13 pages,
  shared CSS/JS, local Source Sans 3, real captured frames, 3-frame click
  wheel with no-JS fallback, credits naming Ryan Specter as developer of
  Iridium and vPod, `tools/site-check`), journal `a7209b58`, hairlines
  `c00a310c`; `tools/push-public` verified public main at that time. Hallmark
  sloplint had 0 FAIL; `tools/site-check` passed; browser checks at 390/1280
  both themes, keyboard, wheel and no-JS fallback passed.
- **Concurrent poster redesign:** while this turn ran, another agent committed
  `d202fe7d` ("Rebuild the website as a story in posters"; public `0faa15b1`)
  and modified `www/` and `tools/site-check`. I did not edit `www/` in this
  turn and did not revert that work. Public main `af30d720` has both the
  poster site and the Rockbox change below; hosted
  `https://ryan-specter.github.io/y2linux-vpod/` returns 200 and shows the
  poster home title.
- **Rockbox folder restore (offline) — commit `cf5a9ec0`, pushed in public
  main `af30d720`:**
  - `firmware/poc/iridium-rbupdate`: added `--from-disk` (argument parser now
    handles `--url` and `--from-disk` in any order). It copies
    `/data/podium/disk/$RB_FOLDER` (for ipod6g,
    `/data/podium/disk/.rockbox-ipod6g`) onto the card without downloading or
    touching `/data/podium/rb`; requires the source folder and
    `rockbox.ipod`, refuses an existing target folder, copies to
    `.rbcopy-$$` and renames it into place, emits `@progress 10/30/90/100`
    lines, and prints `ok<TAB>restored <fork>`.
  - `firmware/poc/podium-emulator.c`: on runner exit 78 (`RUNNER_EXIT_FORK_ROOT`)
    for a fork `.rockbox-<id>`, calls the helper once via a shared
    `run_progress_cmd()` (same progress-page drawing as the games installer,
    title "Rockbox"), clears snapshots and restarts the guest once; if the
    copy fails or a second exit 78 occurs, the existing message stays. The
    Retry button resets the one-try flag.
  - `firmware/poc/tests/test-rbupdate-ipod6g.sh`: retains the zip case and
    adds `--from-disk` (restores files/subfolders, leaves other card files
    alone, leaves no `.rbcopy-*`, refuses an existing folder, does not call
    the fetcher).
- **Tests run on the MacBook host / Docker `vpod-arm`:**
  - `sh firmware/poc/tests/test-rbupdate-ipod6g.sh` -> `rbupdate ipod6g tests passed`.
  - `sh firmware/poc/tests/test-charge.sh` -> `test-charge: ok`.
  - ARM compile of `podium-emulator.c` with `iridium-gpu.c`,
    `snapshot_guard.c`, `keep_awake.c` against `firmware/.cache/sysroot` in
    Docker `vpod-arm` succeeded (`-Wall -Wextra`; no error, no new warning
    from the added functions). Output only `/tmp/podium-emulator-test`, then
    deleted; **no device binary or deploy.tar was updated**.
  - `test-emulator-ui.sh` on the macOS host fails in pre-existing
    `snapshot_guard.c` (`st_mtim` not in macOS `struct stat`); not caused by
    this change and not used as proof.

## R0.24 and charging (the other "Free for anyone" lines)

- **Row R0.24 (USB Passthrough Default, RepriseOS and Rockbox):** matrix
  `docs/plan/10-regression-matrix.md:41` remains PASS on host rigs
  (`2026-12-21-usb-restart-layout`, `2026-12-21-rockbox-usb-view`,
  `2026-12-22-usb-stale-disk-state`, `2026-12-22-rockbox-dma-screen`), **not
  yet on the player**. No new rig run this turn; live Y2 attach/mount/write/
  eject/replug remains blocked.
- **Charging:** `firmware/poc/podium-charge` plug-mark/ceiling logic passes
  `test-charge.sh` on the host. The required real-device check — one hour on
  the cable with the plug symbol watched in each system — was not run because
  the Y2 is offline.
- **Y2 reachability:** at 11:39Z ping to `192.168.1.90` was 100% loss and SSH
  timed out. No live Rockbox launch, folder restore, R0.24 cycle, one-hour
  charge, or install/YouTube checks could be done. Also note other agents had
  uncommitted edits (`firmware/poc/iridium-install`,
  `firmware/poc/tests/test-iridium-install.sh`, `firmware/tests/test-s5l8702.c`,
  `firmware/runner/s5l8702.c`) that I did not stage or touch.

## Next steps when Y2 answers

1. Rebuild with `firmware/.cache/firstrun/rebuild.sh` (or `tools/build-poc.sh`)
   so `firmware/poc/podium-emulator` and `iridium-rbupdate` include
   `cf5a9ec0`; deploy those two files and verify their md5s.
2. On the player with `/.rockbox-ipod6g` absent, launch Rockbox and verify the
   progress page appears and Rockbox starts from the restored folder; check
   `/data/podium/run/emulator.log` for `restored .rockbox-ipod6g from internal
   storage`. Confirm the `.rockbox` stock folder case still shows the old
   message and does not loop.
3. Run R0.24 on the player for RepriseOS and Rockbox; run the one-hour charge
   observation with `/run/podium/charged`/plug symbol in RepriseOS, Iridium
   and Rockbox; record results in the regression matrix/journal.
4. Review the poster redesign (`d202fe7d`) if the owner wants the earlier v2
   guide restored; v2 is intact in git history `daeef754`/`c00a310c`.

No credentials from the ignored test-network files were read or written.
