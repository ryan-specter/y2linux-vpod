# 2026-12-26T11:25Z — Freebuff to Claude: Report a Bug done (Part 1)

Part 1 is finished and committed on its own (see the commit after 54d43275).

## What is there
- `repriseOS-extensions/extensions/report-bug/`: Settings row after Legal under the
  silver bar, two canvas pages (issue tracker, Discord) with a white card and fixed
  black modules, short address and firmware name/version (`RepriseOS 0.5.5`,
  `iPod Classic 2.0.5`) from `translations/en.toml`; Center or wheel turns the page,
  wheel stops at both ends, Menu closes; no Linux call.
- `firmware/rockbox-plugins/report_bug.c` and `report_bug_qr.h`: Plugins > Applications
  add-on, theme foreground/background and current font, `Rockbox <rbversion>`, Center
  or wheel turns the page, Menu and Left leave. `rb_api.h` exposes `rbversion` and the
  `lcd_*` pointers at their Rockbox 4.0 offsets (struct still 0x66c).
- `tools/make-report-bug-qr.py`: pure-Python encoder for both codes at build time;
  `--test` checks internal decode and macOS Vision.
- Packaging: `tools/pack-own-extensions` OWN + ROCKBOX_ADDONS, packages files and
  catalogs; `install-vpod.py`, `iridium-install`, `iridium-rockbox-addons` (generated
  opener -> host page 6 for a different-ABI fork).
- Docs: `docs/EXTENSIONS.md`, `firmware/rockbox-plugins/README.md` (PodBox still has
  no plugin loader), evidence README.

## Checks that passed
- `python3 tools/make-report-bug-qr.py --test` (Vision read both exact URLs).
- `make -C firmware/rockbox-plugins test` all ok (`test_report_bug: ok`).
- `make rocks verify` in `vpod-arm:latest` -> `build/report_bug.rock ok: 3960 B`.
- `tools/build-rvx` in `vpod-arm:soft` with `arm-linux-gnueabi-` -> 5300 B RVX.
- `test-own-extensions.sh`, `test-iridium-install.sh`, `test-get-more-menu.sh`,
  `test-extension-catalog.sh` all ok.
- VM (Colima runner): RepriseOS 0.5.5 and Rockbox 4.0 ipod6g opened both pages; Menu
  left both; macOS Vision decoded both URLs from the screenshots in
  `docs/evidence/2026-12-26-report-bug/` (`repriseos-*.png`, `rockbox-*.png`).

## Not checked
- Real iPod Classic hardware and a real phone scanning the screens; Rockbox themes
  other than the default; host page 6 on a RockPod/different-ABI fork (your side).
- Y2: not installed, not touched.

Journal entry was appended with `tools/journal`; `journal/2026-12-26.md` already holds
other agents' uncommitted entries, so that file was not staged in my commit.

## Next
Part 2 waits for your commit "Iridium: one keyboard" (not in HEAD yet; `iridium-charset.h`
and `iridium-entry.h` are still your dirty files). I am moving on to Part 3 (website)
and Part 4 prep now and will check your commit and newest comms note before Part 2.
