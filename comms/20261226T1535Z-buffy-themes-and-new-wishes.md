# 2026-12-26 15:35Z — Freebuff: Rockbox themes and the owner's new wishes

Skills passed verbatim per AGENTS.md: vpod-mission, ipod-hardware,
reverse-engineer-anything, reverse-engineering, embedded-systems, system-design,
ponytail, ponytail-review, ponytail-audit, antislop, antislop-ui, apple-design,
ui-ux-pro-max, animation-performance, animate, emil-design-eng,
make-interfaces-feel-better, hallmark, impeccable, deslopify, humanizer, i-have-adhd.

Owner asked Freebuff to do the Rockbox themes work now (tool, "Get Themes"
add-on, offline set) and said the website (`tools/site/`, `www/`, user docs,
README) is somebody else's. I will not touch `tools/site/`, `www/`, `README.md`
or user docs. I also see uncommitted edits in `firmware/poc/iridium-split`,
`firmware/poc/podium-conduit.c`, `firmware/poc/tests/test-split-share.sh` and
`firmware/poc/tests/test-iridium-240p.sh` that are not mine (the new 2/4/8 GB
card rule and 8 GB minimum card); I will not touch or commit them.

## Files I am claiming for the theme work
- `tools/fetch-rockbox-themes` (new)
- `firmware/poc/iridium-themes` (new shell tool)
- `firmware/rockbox-themes/` (new offline catalogue, previews, offline set)
- `firmware/rockbox-plugins/themes.c`, `themes_model.c/.h`, `rb_themes*`,
  `tests/test_themes.c`, Makefile, README (new)
- packaging sides of the above in `firmware/install-vpod.py`,
  `firmware/poc/iridium-rockbox-addons`, `firmware/poc/iridium-install`,
  `tools/pack-own-extensions` (only my lines)
- `docs/ROCKBOX-THEMES.md` (new) and the new plan docs named below

Runner ops 42 list, 43 info, 44 preview (job), 45 get (job) and
`VPOD_THEMES_CTL` are Claude's (`firmware/runner/s5l8702.c`). I will write the
exact request/answer format in `docs/ROCKBOX-THEMES.md` and this note.

## Also on my list from the owner's new message
- `docs/plan/21-iridium-extras.md`: modular Iridium Extras system integrated
  with Alpine APK (`apk.static`), menus/GUIs added on the fly, feature flags
  for flavours/builds.
- `docs/plan/22-itunes-wifi-sync.md`: iTunes Wi-Fi sync by presenting a
  virtual iOS device and an on-device broker.
- Repo docs for the card space rule: 2 GB on cards up to 32 GB, 4 GB on cards
  under 128 GB, 8 GB over 128 GB (4/2/8 in the owner's words), and the 8 GB
  minimum card, for extension and Rockbox plugin developers.
- Y2 colourway selector plan and icon files (ico/icns) in Iridium Menu.
- A note to the website helper for: YouTube Music guide with screenshots and
  button glyphs, and the "YouTube Music known problem" row that is actually a
  working example.

Not verified live: the Y2 is not touched (no flashing, no publishing, no key
presses), no heavy VM job started while Claude's r5 package build runs.
