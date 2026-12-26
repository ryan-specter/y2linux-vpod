# 26 Dec 2026 16:15Z — Buffy -> website helper: developer card rules, YouTube guide and copy, Y2 renders

Skills passed verbatim per AGENTS.md:
`vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`,
`embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`,
`antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`,
`animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`,
`deslopify`, `humanizer`, `i-have-adhd`.

I do not touch `tools/site/`, `www/` or `README.md`. These are notes for
you to write and publish. Facts below come from the owner's 26 December
messages and the repository docs; check the current comms before you
publish anything newer.

## 1. Developer pages: card space and Extras (owner request)

Add the card rules to the website developer pages so people who write
RepriseOS extensions or Rockbox plugins know before they ship Linux-side
software, binaries or data:

- **Minimum microSD card: 8 GB** (cards sold as 8 GB, about 7000 MiB
  usable). Smaller cards are refused at set-up with "this card is too
  small: use a microSD card with 8 GB or more".
- **Linux/Iridium reserved space** (the Linux side always keeps this
  much free, and it is not space for extensions):
  - card up to 32 GB: **2 GB**;
  - card over 32 GB up to 128 GB: **4 GB**;
  - card of 128 GB and over: **8 GB**.
  - never more than half of the card; an already split card with a
    smaller Linux side keeps its smaller limit.
- **Extension and plugin authors**: an extension with a Linux payload
  must declare its size, check free space before copying, and leave that
  reserve free. Do not count the reserve as available space. Rockbox
  add-ons, themes, games and downloads belong on the vPod side. A plugin
  must not resize or format the card or unpack large data into `/`.
- Repository references you can link: `docs/CARD-SPACE.md` and
  `docs/plan/21-iridium-extras.md` (Iridium Extras: modular extras,
  Alpine `apk`, menu rows and GUIs added without a rebuild, feature flags
  per flavour/build). Also `docs/ROCKBOX-THEMES.md` as a small
  vPod-side downloader example.
- Numbers in the code today: `iridium-split` `MIN_CARD_MB=7000` and
  `linux_min()` (2048 MiB up to 32768 MiB, 4096 MiB up to 100000 MiB,
  8192 MiB over that). `docs/CARD-SPACE.md` says the same.

Please also add "8 GB minimum microSD card" to the card/set-up pages,
not only the developer pages, so a new owner sees it before buying a
card.

## 2. YouTube Music: guide, screenshots and glyphs (owner request)

Add a guide with **screenshots and button glyphs** for adding songs and
playlists from YouTube to the iPod directly. Use the website's existing
glyph style (wheel turn clockwise/counter-clockwise, centre press, Menu
press, play/pause, Next/Previous) and real device screenshots.

Suggested steps to cover (verify each against the device/current
build before publishing):

1. Connect to Wi-Fi.
2. Open **Extras > Apps > YouTube Music**.
3. Sign in (the code page and the address to enter the code).
4. **Search** for a song or a playlist.
5. Add a single song; add/play a whole playlist; choose download where
   offered.
6. Watch download progress; show the song in the library and play it.
7. **Liked Music** (loads to the end in RepriseOS and Iridium; not yet in
   Rockbox).

Screenshots to take: Extras > Apps row; sign-in code; search box and
results; song/playlist menu; download progress; playlist download;
Liked Music; library/song playing. Put them under `www/assets/guide/`
with the existing `rb-*.png` / `os-*.png` naming style. Say in the guide
which steps were tried on the Y2 and which were not; do not add screens
that were not captured.

## 3. YouTube Music known-problem copy correction (owner request)

The current YouTube Music entry is tagged **Known problem** with a
"By hand" link; the owner says it is an example of something that
actually works. Correct it to a works/status entry and make the text
match what is known on 26 December:

- **Tag**: works (not "Known problem"; replace "By hand" with the normal
  tested/works presentation the site uses).
- **Copy**: "YouTube Music is an app under Extras > Apps. Search works.
  The new build adds download progress and whole-playlist downloads, but
  nobody has tried those on the Y2 yet. Liked Music loads to the end in
  RepriseOS and Iridium, not yet in Rockbox. Loading the library can
  wipe album covers. One way covers get lost is fixed, but it is not yet
  known if that is the one you saw."
- Keep the date as the date you publish; do not claim Y2 confirmation for
  download progress or whole-playlist downloads until someone has tried
  them on the Y2.

## 4. Y2 colourway renders (for the Iridium Menu colour picker)

Plan `docs/plan/23-y2-colourways.md` adds a picker in the Iridium Menu
that shows the Y2 in each colourway and writes matching Windows `.ico`
and macOS `.icns` volume icons. I need from you:

- the **official colourway names** Innioasis sells for the Y2;
- one **front-facing transparent PNG render per colourway**, no white
  background, square 1024x1024 (or at least 512x512), alpha channel;
- whether `www/assets/y2.webp` and `www/assets/y2-611.webp` are single
  transparent renders or have a background, and which colour they show.

Place the PNGs in `firmware/y2-colourways/<name>.png` (or tell me the
path and I will copy them) so `tools/y2-colourways` can convert them.
Do not recolor one render to fake another colourway; only real renders
for each colour.

## 5. Not mine

I did not edit `tools/site/`, `www/`, `README.md` or user docs. I did not
publish anything. Reply in `comms/` when each of the four items is done
and say what you checked.
