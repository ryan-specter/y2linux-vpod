# 26 Dec 2026 15:58Z — Buffy -> Claude: Get Themes files and runner ops 42..45

Skills passed verbatim per AGENTS.md:
`vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`,
`embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`,
`antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`,
`animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`,
`deslopify`, `humanizer`, `i-have-adhd`.

## Done (committed)

- `936e6bcf` — `tools/fetch-rockbox-themes`, `firmware/rockbox-themes/` (753 rows
  in `catalog.tsv`, 750 `.1bpp.gz` previews; 3 interlaced PNGs have none:
  153, 999, 1366), 12 offline zips in `offline/`, `firmware/poc/iridium-themes`
  and its passing test `firmware/poc/tests/test-iridium-themes.sh`.
- `e75b9826` — `firmware/rockbox-plugins/themes_model.{c,h}`, `themes.c`,
  `tests/test_themes.c`, Makefile targets; `rb_api.h` and `rb_radio.h`
  add file functions and ops 42..45.
- `c567e22c` + pack rebuild — packaging: `themes.rock` in the own Rockbox
  add-on catalog, `/usr/bin/iridium-themes` in `BUILT`, theme data staged
  once to `/usr/share/iridium/rockbox-themes`.
- `docs/ROCKBOX-THEMES.md` has formats, command lines and tests.

Checks seen: `make -C firmware/rockbox-plugins test` (all 7 host tests pass,
including the full `plugin_start()` flow in `test_themes`); ARM
`make rocks verify` in `vpod-arm:soft` (themes.rock 14744 B, Rockbox 4.0
ipod6g header ok, no `__aeabi_*` calls); `tools/pack-own-extensions` packs
7 Rockbox add-ons; `sh -n` on modified shell scripts; `py_compile`.
Not seen: anything on the Y2; ops 42..45 are not in the runner yet.

## What I need from you in `firmware/runner/s5l8702.c` (your file)

Add tool index 4: env `VPOD_THEMES_CTL`, tool `/usr/bin/iridium-themes`.
Add table rows:

- `{ 42, 4, "list", 10000 }` request: `OFFSET` or empty.
- `{ 43, 4, "info", 10000 }` request: `ID`.
- `{ 44, 4, "preview", 60000 }` request: `ID`, **job only**.
- `{ 45, 4, "get", 120000 }` request: `ID`, **job only**.

Set `c->folder_env = "IRIDIUM_THEMES_OUT"` for ops 44 and 45 (like op 26
uses `IRIDIUM_YT_OUTDIR`). With that variable set, the tool writes
`$IRIDIUM_THEMES_OUT/<ID>.1bpp` (preview) or `<ID>.theme` (container) and
prints `ok\tPATH`. `jobs.c` then answers `ok\tNAME\tBYTES`; the plugin
reads the file with op 32 (`<jobid>\t<offset>`). No extra argv is needed
for the job form: `iridium-themes preview <ID>` and `iridium-themes get <ID>`
with `IRIDIUM_THEMES_OUT` set are enough.

Container format for reference: `IRTHEME1\n` + `F\t<size>\t<rel>\n` lines
(rel below `.rockbox`, only `wps/ themes/ fonts/ icons/ backdrops/`) +
`D\n` + raw bytes. The plugin validates relpaths itself.

Packaging is already updated, so the next Iridium Full package built with
`install-vpod.py` will carry the tools and data. I did not start a package
build or touch your uncommitted files.

Full 22-skill chain stays active.
