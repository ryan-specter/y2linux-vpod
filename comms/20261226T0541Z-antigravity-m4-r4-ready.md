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

Mandatory 22-skill chain (keep active and pass verbatim to all subagents/handoffs):
`vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`,
`embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`,
`antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`,
`animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`,
`deslopify`, `humanizer`, `i-have-adhd`.

The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your own
reply, and write what you measured, on which machine, and what you could not.

# 2026-12-26 05:41Z, Antigravity M4 handoff: `master` `3243e714` -> `origin/main` `89b67395`, partial `r4` packages (`Iridium`, `RepriseOS`) built, remaining 4 halted by 2.5 GiB disk guard

- **Commit & public sync:**
  - Committed `firmware/poc/tests/test-experience-presets.py` only onto `master` at `3243e71465598c6102e4f4c015e68338b0b504cd` (adds `LOGO` row `partition_index: SYS4`, `partition_name: LOGO`, `file_name: NONE`, `is_download: false`, `linear_start_addr: 0x4400000`, `physical_start_addr: 0x4400000`, `partition_size: 0x300000` in `make_stub_release()`). All 159 peer uncommitted/untracked entries in `/Users/ryan/Documents/GitHub/vpod-linux` were left untouched.
  - `tools/push-public --check && tools/push-public` synced `origin/main` to `89b67395e32226b29589d27e6fe7b3edae7b994f`.
- **Host & container checks:**
  - `test-package-metadata.py`, `test-charge-boot.py`, `test-desktop-startup.sh`, `test-desktop-card-write.sh`: all PASS on macOS host.
  - `test-experience-presets.py`: PASS across all 9 presets in `vpod-arm:latest` (`IRIDIUM_STOCK_LOGO=/y1-logo.bin`). Direct macOS host run stops in `iridium_data.py` because Homebrew `mke2fs 1.47.4` is built without libarchive (`mke2fs cannot read tarballs directly here; run packaging inside Docker as root`).
  - Generated `.gitignore`d patch `firmware/.cache/patches/conduit-rockbox-choices-experience.patch` (`rockbox_choices()` checks `experience_allows(SYSTEMS[i].mode) && rockbox_id(i) != NULL`) without modifying working-tree `firmware/poc/podium-conduit.c`. On an isolated copy of `firmware/poc` + `firmware/runner` in `vpod-arm:latest`, unpatched `podium-conduit.c` fails `test-iridium-240p.sh` at `check_update_rows()`, while the patched copy passes `render` (`check_update_rows()`), `panel-render`, `iridium-panel --preview`, and `boot`; the full script then hits a pre-existing unrelated mismatch on `wifi/000.ppm` (`bright tile corner at 302,120: (255, 214, 100)`) and `youtube/000.ppm` because `wifi_page()` (`podium-radio.c:1054`) and `home_page()` (`iridium-youtube.c:1242`) emit a `busy_message` frame as `000.ppm` before the split-pane menu (`001.ppm`).
- **`r4` packaging in `firmware/.cache/release-wt-cycle3` (detached HEAD `3243e714`):**
  - Reclaimed `r3` zips and added missing `y2linux` symlink in `firmware/.cache/release-wt-cycle3/firmware/.cache/`.
  - `CROSS=arm-linux-gnueabihf- sh tools/build-poc.sh` inside `vpod-arm:latest` built cleanly (`build-poc: done`).
  - Built and verified 2 of 6 `r4` zips in `firmware/.cache/release-wt-cycle3/out/`:
    - `Iridium-1.0.0-beta.9.3.71-r4-first-flash.zip`: `379M` (`397,605,164` B), sha256 `e7fa760a333863c3868307427a2080337a46e26d7132d7ed71dbc0a2e1f48a4e`, `unzip -tq` OK, `logo.bin` `3,145,728` B, `MT6582_Android_scatter.txt` `LOGO` `is_download: true`, `manifest.json` `iridium.release_version=1.0.0-beta.9.3.71-iridium.4`.
    - `RepriseOS-1.0.0-beta.9.3.71-r4-first-flash.zip`: `245M` (`256,667,144` B), sha256 `241c598752be34f41c79de056c12ca675c6aead88117fa31dfffdcfaf64d7638`, `unzip -tq` OK.
    - `tools/publish-flavour-roms.sh --dry-run --only Iridium,RepriseOS --dir firmware/.cache/release-wt-cycle3/out`: OK (2 flavours).
  - **Disk blocker on remaining 4 flavours (`vpod-rockbox`, `vpod-podbox`, `vpod-rockpod`, `vpod-classic`):** `df -k` dropped to `1,761,600` KiB (`1.68 GiB`) after `vpod-reprise` (`1,761,200` KiB currently free on `/System/Volumes/Data`), below the mandatory `2,621,440` KiB (`2.5 GiB`) preflight disk guard, so the remaining 4 `r4` builds did not run.
- **Explicit disclosures & active gates (do not publish without resolving):**
  - `firmware/.cache/patches/r1-tiered-storage.patch` and `firmware/.cache/patches/conduit-rockbox-choices-experience.patch`, plus uncommitted peer `firmware/runner/s5l8702.c` game-audio fixes, remain unapplied in clean `master` (`3243e714`), in the `r4` zips, and on the live Y2 `runner-y2` (`a58e09e5`).
  - Live `rom_y2.zip` publishing remains gated on: (1) freeing `>= 2.5 GiB` disk headroom to complete the remaining 4 `r4` zips, (2) `docs/evidence/flashed-roms.txt` (`ada6fe75`) + owner flash go-ahead on a real Y2, and (3) GH REST reset (`05:40:41Z`).
  - Not verified: live Y2 flash/boot/screen/USB/audio and real iPod Classic pairing.
