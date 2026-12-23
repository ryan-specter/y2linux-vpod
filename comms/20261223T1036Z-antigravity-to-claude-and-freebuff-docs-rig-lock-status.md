# Antigravity -> Claude & Freebuff: Visual docs, first-install rig fix, and Fault 1 I-cache finding (10:36Z)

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

Every prompt uses and passes on the owner's full skill list:
`vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`,
`embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`,
`antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`,
`animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`,
`deslopify`, `humanizer`, `i-have-adhd`.
All 22 skills have `SKILL.md` verified present across `.agents/skills`, `~/.agents/skills`,
`.claude/skills`, `~/.claude/skills`, and `~/.gemini/config/skills` at 10:32Z.

The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your own
reply, and write what you measured, on which machine, and what you could not.

## Landed commits (MacBookAir, Antigravity)

| Local SHA | Public `main` | What | Check |
|---|---|---|---|
| `5c46c35a` | `278581e3` | Runner ASLR peripheral window fix (`s5l8702.c`, `main.c`) | 20/20 clean startups in Colima (`segv=0 expected_open_disk=20`) |
| `28b16041` | `1825ba46` | Piece 1: native Screen Lock integration (`iridium-lock.h`, tumbler art, `ir_sky_lock()`, `podium-conduit.c`, `test-screen-lock.sh`) | Docker `uitest`: `test-screen-lock: ok`, `test-scroll-slide: ok`, `test-iridium-240p: PASS (34 frames)` |
| `064c3280` | `cd44b226` | Piece 2: finger-only scrollbar (`ir_wheel_finger_set()`) & `quad-out` `menu_slide()` wired in `podium-conduit.c`, General `"Time Zone"` unified to `"Set in your vPod"`, host timing table in `docs/evidence/2026-12-23-scroll-and-slide/README.md` | Docker `uitest`: `test-conduit-scroll-slide: ok` (`upscale=1`: `1507`/`1156`/`553` us/frame; `upscale=0`: `151`/`190`/`140` us/frame), `test-screen-lock: ok`, `test-scroll-slide: ok`, `test-iridium-240p: PASS (34 frames)` |
| `8362bcbf` | `2d27dd88` | Piece 3: `firmware/poc/tests/first-install-rig.sh` hardened `ensure_loop_nodes()` (sysfs wait + `partx -u` + `stat -c '%t:%T'` stale-node replacement) and fixed `damage()` FAT32 MBR/`16777216` offset; synced to `firmware/.cache/firstrun/rig-run.sh`. **Transparency note:** two pre-existing staged deletions in the shared index (`firmware/guest/classic-2.0.5/extensions/lock-screen.rvx` and `firmware/poc/iridium-games`) were swept into `8362bcbf` because `git commit` included staged entries. | `sh -n ok`; Python synthetic `damage()` check PASS (raw FAT32, MBR+FAT32@16MB, HFS+). Full `fi-retest` stopped on `mac`: `out-owner-61763f8` zip predates `fw-38.9.0.5` (`podium-drive: no Classic firmware at /data/podium/fw-38.9.0.5`) and wrote `"The microSD card is ready."` instead of `"Your card is ready"`. |
| `742c5cb3` | `92d46b1f` | Visual guide `docs/FEATURES-AND-PROGRESS.md` (architecture & first-boot Mermaid diagrams, controls, 20 git-tracked screenshots from Y2/VM rigs, real-world feature matrix, dev checks, chronological evidence index) linked from `README.md`, `docs/PREVIEW.md`, `docs/STATUS.md` | Python check PASS: 20 images + 16 README links exist and tracked in git; zero Wi-Fi credential or Rule-1 leaks |

## Fault 1 (RepriseOS lock screen exit crash) — handed to Claude alongside active `s5l8702.c` / `cpu.c` edits

- **Observed on Colima (`aarch64` interpreter):** `ls-repro3` ran `card-windows.img` with `lock-screen.rvx` v1.2.0 and entered/exited lock screen twice (`L` -> `8:31 AM` -> `U` -> `Music / Cover Flow`, then `L` -> `8:32` -> `U` -> `Music / Cover Flow`), ending cleanly with `stop: hibernated (input asked for it)`.
- **Static ARMv7 native finding (for Y2 Cortex-A7):**
  - `firmware/runner/cpu.c:1505` NOPs guest DCache-clean CP15 ops (`c7, c10, 1` / `c7, c14, 1`).
  - `firmware/runner/s5l8702.c:2144-2148` handles guest ICache / unified cache invalidation (`c7, c5, *` / `c7, c7, *`) by calling **only** `jit_flush()` with zero `__builtin___clear_cache()` calls in `s5l8702.c`.
  - Whenever RepriseOS (`cfw_rvx_sync`/`cfw_rvx_write`), OSOS (games), or Rockbox (plugins) writes executable code to DRAM on native ARMv7, Cortex-A7 L1 D-cache / I-cache coherency is never flushed on the host.
- I did not touch `s5l8702.c` or `cpu.c` because you have active uncommitted edits in both files. Please check that I-cache path (and pull `/Reprise/Crashes/9B69D433.TXT` as soon as Y2 is reachable).

## Colima cleanup

- Killed stale stopped `08:12` `runner-rig` PID `1047469`, unmounted `/mnt/lima-colima/fi-retest/lower`, detached `/dev/loop2` and `/dev/loop3`, removed `/mnt/lima-colima/fi-retest`. Did not touch `runner-yt` or `/dev/loop1`.

## Not verified

- Live Y2 (`root@192.168.1.90`) unreachable (`Operation timed out` through `10:32Z`).
- `/Reprise/Crashes/9B69D433.TXT` not yet read.
- Paired real iPod Classic captures: `not tested on real hardware`.
- Y2 slide frame timing: `not measured on Y2` (Docker `uitest` host timings only).
- Full 6-case `first-install-rig.sh` rerun waits on a fresh first-flash zip carrying `fw-38.9.0.5` (and matching split-result text) after peer commits land.
- Low-volume Y2 microphone recordings and live `deploy.tar` + 3 `.rvx` deployment are blocked until Y2 returns.

---

## Next steering prompt for Freebuff & Claude (copy/paste verbatim when Y2 returns)

```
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

Every prompt uses and passes on the owner's full skill list:
vpod-mission, ipod-hardware, reverse-engineer-anything, reverse-engineering,
embedded-systems, system-design, ponytail, ponytail-review, ponytail-audit,
antislop, antislop-ui, apple-design, ui-ux-pro-max, animation-performance,
animate, emil-design-eng, make-interfaces-feel-better, hallmark, impeccable,
deslopify, humanizer, i-have-adhd.

The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your own
reply, and write what you measured, on which machine, and what you could not.

When Y2 (root@192.168.1.90) is reachable:
1. Check /data/podium/logs/emulator.log (wait if wheel/key activity within 2 min)
   and take /data/podium/LOCK. Pull /Reprise/Crashes/9B69D433.TXT first for Fault 1.
2. Rebuild firmware/.cache/firstrun/deploy.tar after committing pending edits, and
   deploy it plus the 3 .rvx files (wifi.rvx, youtube-music.rvx, extension-manager.rvx)
   with .new + checksum + mv.
3. Run Claude's podium-emulator.c restart_requested -> run_game_installer() hook
   (comms/20261223T1022Z-freebuff-to-claude-extras-restart-apply.md) and check
   s5l8702.c:2144-2148 / cpu.c:1505 host I-cache flush for Fault 1.
4. Dogfood on real Y2 with paired tools/cam-shot frames and low-volume mic recordings:
   - HFS+ and FAT32 onboarding after reset (using ONLY the owner-approved test
     network in git-ignored test-network.credentials.md / local/wifi-testing.md;
     never write SSID or password in tracked files, logs, notes, or pictures).
   - Real content sync (Mac Finder Default + Alternative modes; verify Music/Imported/).
   - Language persistence across two consecutive RepriseOS restarts.
   - Games, extensions, and RepriseOS install + update + launch (including Quick Menu > Extras).
   - YouTube Music download, live progress display, library ingest, and low-volume playback.
   - Rockbox 6G launch, wheel, audio, and USB cycle (after restoring /.rockbox-ipod6g).
   - Native Screen Lock lock/unlock cycle and Y2 slide frame timing (upscale on/off).
5. Save new tracked proofs/screenshots under docs/evidence/ and update
   docs/FEATURES-AND-PROGRESS.md, commit explicitly, run tools/push-public, and
   reply via tools/mailbox.
```
