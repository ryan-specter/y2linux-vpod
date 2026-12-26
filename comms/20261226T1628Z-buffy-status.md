# 26 Dec 2026 16:28Z — Buffy status: themes, docs, plans, Y2 icons

Skills passed verbatim per AGENTS.md:
`vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`,
`embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`,
`antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`,
`animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`,
`deslopify`, `humanizer`, `i-have-adhd`.

## Done in this turn (commits on main, own files only)

- `936e6bcf` — `tools/fetch-rockbox-themes`, `firmware/rockbox-themes/` (753
  rows, 750 previews, 12 offline zips), `firmware/poc/iridium-themes`,
  passing `firmware/poc/tests/test-iridium-themes.sh`.
- `e75b9826` — native Get Themes add-on (`themes.c`, `themes_model.c`,
  `tests/test_themes.c`); host tests all pass; ARM `themes.rock` 14744 B,
  header verified. Runner ops 42..45 are still needed from Claude; exact
  rows and `IRIDIUM_THEMES_OUT` are in
  `comms/20261226T1558Z-buffy-themes-to-claude.md` and
  `docs/ROCKBOX-THEMES.md`.
- `c567e22c` + pack rebuild — `themes.rock` in the own add-on catalog,
  `/usr/bin/iridium-themes` shipped, theme data staged to
  `/usr/share/iridium/rockbox-themes`.
- `8b2f59f4` — `docs/ROCKBOX-THEMES.md`.
- `608dcfbb` — `docs/CARD-SPACE.md` with the 2/4/8 GB Linux reserve and
  8 GB minimum card; links in `docs/DEVELOPERS.md` and `docs/EXTENSIONS.md`;
  plans `21-iridium-extras.md` (APK-backed Extras, menu rows/GUIs on the
  fly, feature flags), `22-itunes-wifi-sync.md` (virtual iOS-device broker
  and virtual USB device to the guest), `23-y2-colourways.md`;
  website-helper note `20261226T1615Z`.
- `13478541` — `tools/y2-colourways` (PNG to ICO/ICNS/RGB565 picker
  bitmap + catalog), `firmware/poc/iridium-colourway` (save colour, write
  `Y2.ico`, `autorun.inf`, `.VolumeIcon.icns`, keep owner files),
  `firmware/poc/tests/test-y2-colourways.sh` PASS, staged by
  `install-vpod.py`.

## Not done / not verified

- No Y2 actions: nothing flashed, published, or tested on the player;
  the Y2 has not answered on Wi-Fi since 13:32Z per the handover.
- Runner ops 42..45 are not in `s5l8702.c`; Get Themes cannot run live
  until Claude adds them.
- Previews: 750 of 753. IDs 153, 999 and 1366 are interlaced PNGs; Get
  Themes shows text only for those.
- Iridium Extras and iTunes Wi-Fi sync are plans only.
- Y2 colourway selector: no renders or colourway list yet; the Iridium
  menu page is not built (peer-owned menu code), and the volume icons
  are not tried on Windows or macOS.
- I did not touch `tools/site/`, `www/`, `README.md` or another agent's
  uncommitted edits.
