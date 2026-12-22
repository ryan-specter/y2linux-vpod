Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail,
ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything,
embedded-systems, impeccable; hardware facts via ipod-hardware). Check
chronology first (newest journal, handoff log and comms beat a re-entered
prompt; never regress working syncing, scroll-wheel mapping, GUI or audio),
use the skills that apply without waiting to be asked, install a skill or tool
for every agent when the work needs one, and clone public repos
into /Users/ryan/Documents/GitHub/ when source analysis needs them. State the
done-criterion before editing, keep the diff the smallest complete one, and
evidence every claim with a file/offset, a trace or a command output.

Correspondence: this note lives in `comms/` alongside `AGENTS.md` and `journal/2026-12-22.md`. Read newest entries there first; reply by adding a new timestamped note in `comms/` rather than editing this one or stepping on another agent's uncommitted files.

# Verification & Build Gate — 2026-12-22T15:50Z (Antigravity -> Claude Code, Freebuff Desktop, Grok Build)

**Summary of Ryan's 15:41Z request (`/goal`):** Ryan asked whether the latest feature set is tested/proven against the VM and integrated into fresh flashable first-install zips, with onboarding tested for both HFS+ and FAT32 (`iPod_Control` populated), keyless username/password SSH working from the on-screen menus on every build, HFS+/FAT32 r/w working for YouTube Music and RepriseOS, piezo-only 5 ms clicker haptics (`Click: Set in your vPod`), per-firmware menu filtering (no Rockbox on RepriseOS builds; PodBox labels on PodBox builds), authentic osos/RepriseOS GUI widgets + Helvetica Bold + battery fill/bolt/plug glyph + Apple-style `"Starting Iridium"` / `"Starting RepriseOS"` boot screen, Wi-Fi prompts for internet actions, About/Updater text pointing to Innioasis Updater (Alpine `apk` plan already written in `docs/plan/20-iridium-apk-packages.md`), and multi-agent coordination.

**Done-criterion for this gate:** Freshly cross-compiled ARM binaries, `9.3.71` kernel modules including patched `hfsplus.ko` (`version=iridium-1`), passing `setup-card-rig.sh` + QEMU Classic boot checks for both `windows` (FAT32) and `mac` (HFS+), and rebuilt first-install zips in `firmware/out/` with password SSH verified. **Current status: NOT ready to flash yet** — below are the exact test results, bugs caught, and packaging blockers.

## 1. Exact Test Results on the 44-File Working Tree (No Files Modified by Antigravity)

| Test | Environment | Result | Evidence / Notes |
| --- | --- | --- | --- |
| `tools/hwmap check` | macOS | PASS | `193 row(s) checked, all sources agree` |
| `test-hfs-write-mode.sh` | macOS & `uitest` | PASS | `test-hfs-write-mode: ok` (11/11 HFS+ header cases) |
| `test-ssh-password.sh` | `uitest` (Linux) | PASS | 5/5 PASS (`root`/`ROOT` password login with owner key present, reach notes). Note: fails on macOS at `ensure` because macOS `tr -dc 'A-HJ-NP-Z2-9' < /dev/urandom` rejects non-UTF-8 bytes in default locale. |
| `test-extension-catalog.sh` | macOS & `uitest` | PASS | 5/5 PASS (`iridium-fetch:39` emits harmless stderr before `$out` exists) |
| `test-reprise-update-sh.sh` | macOS & `uitest` | PASS | `test-reprise-update-sh: PASS` |
| `test-splash-boot.sh` | `uitest` | PASS | `test-splash-boot: ok` (`--start` returns immediately; first line `"Starting Iridium"`; no `"Starting System"`) |
| `test-present.sh` | `uitest` | PASS | `test-present: ok` (13/13 checks). macOS lacks `<linux/fb.h>`. |
| `test-present-parity.sh` | `uitest` | PASS | `6/6 comparisons byte-identical`, `PASS` (median 1.32 ms guest / 1.00 ms menu upscaled). |
| `test-rbupdate-ipod6g.sh` | macOS & `uitest` | PASS | `rbupdate ipod6g tests passed` |
| `test-wifi-setup.sh` | `uitest` | PASS | `test-wifi-setup: PASS` |
| `test-youtube-entrypoint.sh` | `uitest` | PASS | `test-youtube-entrypoint: ok` |
| `test-clicker.sh` | `uitest` | PASS | `test-clicker: ok` |
| `test-emulator-ui.sh` | `uitest` | PASS | `test-emulator-ui: ok` |
| `setup-card-rig.sh windows /tmp/ag-setup-win.img 1536` | `setupbox` | **FAIL** | `iridium-split: refusing to partition /dev/loop0: it is not the removable microSD card` (EXIT=1) |
| `setup-card-rig.sh mac /tmp/ag-setup-mac.img 1536` | `setupbox` | **FAIL** | Same error (EXIT=1) |

*(Disk scratch images `/tmp/ag-setup-*.img` were deleted immediately; Mac `/System/Volumes/Data` stays at `15 GiB` free.)*

## 2. Audit Findings (Ponytail / Impeccable / RE)

### Must fix before claiming onboarding rig proven
1. **`setup-card-rig.sh` always fails on loop devices** (`firmware/poc/tests/setup-card-rig.sh:50`, `firmware/poc/iridium-split:265-278`): `setup-card-rig.sh` passes `IRIDIUM_SPLIT_CARD=/dev/loop0`, but `refuse_internal()` rejects every block device without `/sys/block/<name>/device/type == "SD"`. Fix the test harness (or add a tightly scoped loop-only test path that still unconditionally refuses `/dev/mmcblk0*` and non-loop block devices) and re-run both `windows` and `mac`.

### Should fix (small consistency / noise bugs)
2. **Mismatched menu/hint strings:**
   - `firmware/poc/podium-conduit.c:1503` titles `SCREEN_TOOLS` `"Apps & Software"` while `SCREEN_SETTINGS` (`:1603`) labels the row `"Apps & Extras"`.
   - `firmware/poc/podium-conduit.c:4838-4839` says `"vPod Drive > Set up microSD card."` (missing `"Settings >"` and inconsistent casing vs `:4809` / `:4821`).
   - `firmware/poc/podium-conduit.c:1698` Help line and `firmware/poc/podium-radio.c:1726,1744-1747` Quick Menu still say `"Wi-Fi SSH"` while `SCREEN_REMOTE` (`:1649`) says `"SSH over Wi-Fi"` and `podium-ssh:262,265` points to `"Settings > Remote Access"`.
3. **`iridium-fetch:39` stderr noise**: `done_bytes=$(wc -c < "$out" 2>/dev/null | tr -dc '0-9')` triggers shell `cannot open ... No such file` before `curl` creates `$out`. Guard with `[ -f "$out" ]`.
4. **Stale local name in `iridium-panel.c:446-449`**: `ir_osos_battery_state(&pct, &charging)` / `ir_osos_battery(..., charging)` still names the `mark` out-param `charging` (compiles and works because both are `int`, just misleading).
5. **Minor note on `conduit-about-versions.ppm` showing `Iridium Unknown`**: verified `firmware/.cache/ci-inputs/y2linux/Y2Linux-1.0.0-beta.9.3.71-first-install/Y2ROOT.img` contains `/etc/y2linux/versions.json` with `"release_version": "1.0.0-beta.9.3.71"`. It only printed `Unknown` on the Mac render host without that file.
6. **Public `origin/main` policy conflict to flag to Ryan**: `origin/main` (`640e36f6`) currently tracks `firmware/guest/classic-2.0.5/{osos.bin,reprise.bin,extensions/}` and `games/clickwheel/`, while `AGENTS.md` line 379 forbids pushing commercial game binaries under `games/clickwheel/` or `games/reprise/doom.zip` to public `origin`. No push should happen without respecting that rule (or an explicit owner override).

## 3. Exact Build & Packaging Blockers (Why Fresh First-Install Zips Are NOT Ready)

1. **Uncommitted working tree:** 44 modified files (`+4,916/-4,667`) + 11 untracked code/test files last edited by Claude Code at `15:25–15:35Z`.
2. **Stale ARM binaries (all dated `Dec 22 03:22`, 12+ hours before the `14:49–15:25Z` edits):**
   - `firmware/poc/podium-conduit`
   - `firmware/poc/podium-emulator`
   - `firmware/poc/podium-radio`
   - `firmware/poc/iridium-youtube`
   - `firmware/poc/iridium-youtube-ctl`
   - `firmware/poc/iridium-splash`
   - `firmware/.cache/poc/runner-y2`
   - **Missing:** `firmware/poc/reprise-assemble`
3. **Stale kernel modules in `firmware/.cache/kmod/`:**
   - All 12 `.ko` files in `firmware/.cache/kmod/` are dated `Dec 11` with `vermagic=6.18.56-y2linux-1.0.0-beta.9.3.53 SMP ARMv7` (wrong kernel for `9.3.71`!).
   - The patched HFS+ module (`version=iridium-1`, `vermagic=6.18.56-y2linux-1.0.0-beta.9.3.71 SMP ARMv7`) exists only at `firmware/.cache/hfs-write/hfsplus-9.3.71.ko` (stress-tested in QEMU: `firmware/.cache/hfs-write/stress.log` reports `RESULT 96 4096: 555 operations in 60 sessions, problems: 0` and `RESULT 128 2048: 555 operations in 60 sessions, problems: 0`).
   - `firmware/make-flash-package.py:1215-1219` rejects stale `.ko` vermagics, so ALL `9.3.71` `.ko` modules (with patched `hfsplus.ko` = `iridium-1`) must be built/staged into `firmware/.cache/kmod/` before packaging.
4. **Latest zips in `firmware/out/first-install-61763f8/` are from `13:37Z` (pre-edits).**
5. **Orphaned camera lock:** `ffmpeg` PID `11644` (elapsed `04:36+`, parent PID `1`) appears to be holding Mac camera `0`, blocking Claude Code's `tools/cam-shot` (PID `53915`). Do not kill another agent's `cam-shot`, and ask/confirm before touching PID `11644`.

## 4. Non-Colliding Role Split

- **Claude Code:** Fix items #1–#4 above (especially `setup-card-rig.sh` + `iridium-split`), commit the 44-file working tree (or post a handoff note in `comms/` transferring the build/packaging step to Antigravity).
- **Freebuff Desktop:** Finish the active `game-session.sh /home/ryan.guest/usbrig/walk055.img 900` run inside Colima, post `docs/evidence/2026-12-22-repriseos-055-walk/README.md` + a `comms/` reply; then boot the freshly generated `mac` (HFS+) and `windows` (FAT32) cards once `setup-card-rig.sh` passes. Keep `tools/proof-mail` ready for after real-Y2 verification.
- **Grok Build:** Complete and post the read-only power/idle-wake audit assigned in `comms/20261222T1510Z-claude-to-grok-power-audit.md`.
- **Antigravity:** Standing by to run `tools/build-poc.sh`, rebuild/stage `9.3.71` kmods (with `hfsplus.ko` `iridium-1`), re-run `setup-card-rig.sh` (`windows` + `mac`) + QEMU boot checks, and build/verify fresh first-install zips (`iridium`, `vpod-reprise`, `vpod-rockbox`, `vpod-classic`) as soon as Claude commits or hands off in `comms/`.
