# The website

`www/` is what <https://ryan-specter.github.io/y2linux-vpod/> shows. `.github/workflows/pages.yml`
publishes it whenever `main` on GitHub gets a change below `www/`. There is no build service and no
library: plain pages, one stylesheet, one script.

## Who it is for

Somebody who once loved an iPod and has never opened a terminal. Every page tells a story in the
words such a person would use. Technical words belong on `/developers/`, on `/how-it-was-built/`
(the engineering deep dive) and on `/progress/` where a result needs them. The rest of the main site
and the firmware mini-sites stay novice-friendly. A sentence that would not be said aloud to a
friend is rewritten.

## The look

The old iPod posters: one loud flat colour per scene, black type set very large, and white kept
for the player. Its white cable leaves the player on the first screen, runs down the page and ends
in the plug where the computer comes in. No cards, shadows, badges, small capitals above headlines
or dark/light switch: the colours are the identity. Every page opens in its own way (a screen that
runs off the page, one that comes in from the left, one that rises from below), so no two feel alike.

The click wheel on the first page works, with a finger, a mouse or the arrow keys. It walks through
real pictures, listed in `www/assets/wheel/walk.js`.

Type stays compact on desktop: headings and big links use the `--t0` to `--t4` scale and the
poster-link sizes in `poster.css`, so the page fits a laptop screen without giant words. Screenshots
are shown at 480x360 and smoothed by the browser (`image-rendering: auto`), never pixelated. Every
screenshot is upscaled from the Y2's 320x240 panel with the same Catmull-Rom scaler the Y2 uses
(`firmware/poc/iridium-scaler.h`), then quantised to a 256-colour palette PNG for size. Pages carry
a caption that pictures can look softer on everyday phones and computers than the real Y2 screen.

## Changing something

| To change | Edit |
|---|---|
| Words or pictures of the first page | `tools/site/home.html` |
| Words or pictures of any other page | `tools/site/pages.py` |
| The Click Wheel Games Preservation Project archive (`games/clickwheel/`) | `tools/site/clickwheel.py`, built from `games/clickwheel-games/metadata.json` written by `tools/games-assets` |
| Every button, every menu, everyday tasks, troubleshooting | `tools/site/guides.py` |
| The links on top and at the end | `tools/site/gen.py` |
| What works, what doesn't, known problems | one row in `tools/site/progress.tsv` |
| The Downloads and resources page | `tools/site/downloads.py` (`PACKAGES` is the file table); linked in the footer Guides group |
| Colours, type, layout | `www/shared/poster.css` |
| The wheel | `www/shared/wheel.js`, `www/assets/wheel/walk.js` |
| The silver player | `tools/site/y2.py` makes `www/assets/y2.webp`; `y2()` in `tools/site/pages.py` puts a screen into it |
| Download buttons and where the builds live | `get_buttons()`, `get_footer()`, `RELEASE_TAG`, `RELEASE_URL`, `RELEASE_FILE`, `GET_BUILDS` and `WEB_PORT_URL` at the top of `tools/site/gen.py`; `www/shared/get.js` swaps "Get it" to the visitor's platform |
| The Android phone mockup | `phone()` and `phone_stage()` in `tools/site/pages.py`, `www/assets/app-android-main.png`, and the `.phone*` rules at the end of `www/shared/poster.css` |

After adding or changing a screenshot, run `python3 tools/site/optimize-images.py` first: it writes a `.webp` copy beside the PNG, and `gen.py` links the copy.
Then run `python3 tools/site/gen.py` and `tools/site-check`, look at the pages at 1280 and 390
pixels wide, and use the wheel once with the keyboard. `gen.py` also writes `www/sitemap.xml` and
`www/robots.txt`. `python3 tools/site/mini-sites.py` rebuilds the firmware mini-sites under
`local/release/repos/`. `www/**/index.html` is written by the generator; a change made there by hand
is lost. Two trees are raw files the generator leaves alone: `www/apk/` (the signed Alpine package
repository, published by the packaging lane and kept byte-for-byte) and everything under
`www/vpod/web/` except `www/vpod/web/about/`, which `gen.py` owns as the Web Preview's describe
page. `www/vpod/web/index.html` is the Web Preview app's own shell, copied in by the web lane and
never regenerated; it is also kept out of `sitemap.xml`.

## What may be said and shown

- A feature is described as working only if a note in `docs/evidence/` says so: what the project's owner does with
  their own Y2 first, then what other owners report in public, then our own recordings. A newer report beats an
  older one, and the test bench never proves a player. `/progress/` says so for every feature,
  and it is the only page that does: other pages link to `/progress/` or `/progress/#limits` (the known problems)
  and don't repeat states, dates or limits. A guide may warn of a known problem at the step where the reader
  would run into it. Such a warning is written with `warn('feature', ...)` in `tools/site/pages.py`: it asks
  the tracker, and it goes by itself when the feature's row says "Works on the Y2".
- The site says plainly that vPod is an iPod Classic emulator and that Iridium is the Linux distribution
  forked from Y2Linux that it runs on. Keep those two definitions near the top of the home page and in
  the footer and mini-site copy so searches for an iPod Classic emulator find the project.
- Every firmware page, first-evening guide and story that explains the Quick Menu names the buttons as
  **Menu/Back + Select/OK**, says it works at any time on every firmware, and says Bluetooth, Wi-Fi and
  Audio Output settings are in it. Rockbox, PodBox and RockPod pages and mini-sites also say that the
  Bluetooth and Wi-Fi Rockbox add-ons are a work in progress. The Rockbox first evening covers USB file
  copying without iTunes, themes from themes.rockbox.org and hidden folders on Mac and Linux.
- No download is offered until there is a public package.
- The player on the pages is the silver Y2 itself, never a drawing. Its wheel carries the symbols printed on the real one.
- No page says or shows that jumping inside a film works, in any firmware, until the row "Jump to another place in a
  film" says so. Rockbox and RockPod play films; RepriseOS stutters.
- The microSD card goes in last: take it out, install, let the player start, read what happens to the card, put it in.
  Every guide says it with `card_out()` and `card_in()` in `pages.py`. Only the Iridium Full guide mentions the
  card split: it uses `card_in(..., split=True)` with the picture of a card in two parts and `CARD_SIZES`, which
  follows `system_min_mb()` in `firmware/poc/podium-conduit.c`. The single-firmware guides use the default
  `card_in()` wording: the player allocates the minimum Linux area for the card size by itself.
- Every firmware lander, getting started guide, `/get/` and the footer say that this is iPod classic firmware
  throughout, running on an experimental iPod classic emulator that is improving regularly. They point to the
  Discord (`https://discord.gg/zHrT2zrcek`) for a message and to the GitHub issue tracker
  (`https://github.com/ryan-specter/y2linux-vpod/issues/new`) for issues and feature requests. Use
  `emulator_note()` in `pages.py`.
- The Rockbox getting started guide transposes the iPod classic 6G Rockbox manual button names to the Y2
  wheel: it shows the home-page Y2 front with a Rockbox screen (`wheel_map()` uses `y2()` and the printed
    wheel glyphs; no extra drawn ring or invented symbols) and a table of manual name, Y2 button (glyph and name) and action. Rockbox, PodBox and RockPod share those controls.
- The RepriseOS getting started guide carries the same general usage as an iPod classic, transposed to vPod on the Y2: `repriseos_usage()` in `pages.py` uses `wheel_map()` with the RepriseOS main menu and a table of Apple's button names, the Y2 glyph and name, and what each does in RepriseOS, then a tour with RepriseOS screens of the music menus, Now Playing, shuffle, Extras, Settings, Screen Lock and the cable screens. The pictures are the existing `os-*.png`, `radio.png` and `y2-connected.png` RepriseOS screens.
- Rockbox USB passthrough works on the Y2 (owner report, 27 December 2026, `docs/evidence/2026-12-27-owner-rockbox-usb/README.md`): the orange warning box for Rockbox on a computer's cable is gone from the site (`no_cable()` in `pages.py` was removed), and the row "A computer on the cable" says Works on the Y2.
- The header bar and footer "Getting started" links go to the RepriseOS guide (`guide/repriseos/`). The
  firmware chooser (`guide/`) stays in the footer as "All first steps" and on the pages that offer the choice.
- Slow transfers in Default USB mode lead to Alternative USB mode. `usb_slow()` in `pages.py` gives the
  Quick Menu steps and a link to `/troubleshooting/usb/`; it appears on the sync page, both iPod guides
  (`EVERY_FIRMWARE()`), every firmware lander, `/get/`, `/guide/`, the troubleshooting pages, and the footer
  links "Slow USB transfers". `/troubleshooting/` is the general help area; `/troubleshooting/usb/` is the
  dedicated slow-transfer and Alternative USB mode page. Both stay honest about the "Alternative USB mode"
  row in `progress.tsv` through `warn('Alternative USB mode', ...)` until that row says "Works on the Y2".
- Keep `/troubleshooting/` in step with the software: USB modes and `Connect now`, the Charge or Sync prompt
  inside RepriseOS (and Rockbox `USB Connect`), restarts (`Restart iPod`, 10-second Power), switching on
  (hold Power for about 1.5 seconds; a short press does nothing), the Linux decoder video setting, card setup,
  Wi-Fi, Bluetooth, charging, the known problems in `progress.tsv`, and the Discord and GitHub help links.
  A repair or a new known problem updates both troubleshooting pages and the USB hints in the same change.
- Every place that tells someone to start the Y2 after a restart says to hold Power for about 1.5 seconds;
  never say to tap it. `tools/site/progress.tsv` carries the new features as "Not checked on the Y2 yet"
  until a Y2 run proves them.
- Iridium's set-up and screens are in English only. The iPod's own Language page comes after the set-up, when the
  iPod starts for the first time, and pictures and steps stand in that order.
- FM radio and voice recording are not supported yet. Every page that comes near them says so and links to `ipod-classic/#not-yet`.
- Pictures come from the running software. Those in `www/assets/wheel/` are RepriseOS 0.5.5 on the
  test bench, 320x240, on 23 December 2026, with a library of public-domain titles whose covers were
  drawn for this purpose. `y2-connected.png` and `radio.png` were read from the player's own panel.
  Those in `www/assets/guide/` are Rockbox 4.0, RepriseOS 0.5.5 and Iridium's own pages in the VM on
  26 December 2026, with the same kind of library and made-up names for networks, headphones and playlists;
  `os-connected.png` and `os-syncing.png` there were read from the player's own panel.
  The six `lock-*.png` pictures in `www/assets/guide/` were also read from the player's own panel on
  28 December 2026: RepriseOS and iPod classic Settings > Backlight and Brightness, Screen Lock, and
  the status-bar padlock with Hold on.
  Every 320x240 screenshot is stored at 480x360 after Catmull-Rom upscaling, and every 480x360 screenshot
  is compressed with the same palette steps; markup sizes (`width="480" height="360"`) must match the
  files, and `tools/site-check` verifies this. The 78x121 icons under `www/assets/reprise/` stay as they are.
  Beside each screenshot PNG of 200 pixels or wider `tools/site/optimize-images.py` writes a WebP copy at
  quality 75; `gen.py` uses that copy in the page, adds `decoding="async"` to every image and
  `loading="lazy"` to images below the fold. The first two images and the main player stay eager.
  The per-platform pages under `vpod/` may also show captures of the host apps themselves, taken from the
  built apps by the lanes that made them: they keep their own shape at their own width (class
  `frame photo app`), and the footer says pictures of the apps are shown as the apps drew them.
- Download buttons: `get_buttons()` (top of `tools/site/gen.py`) puts the CTA on the vPod page hero,
  every `vpod/*` per-platform page and the home page preview section: **Get it** (which
  `www/shared/get.js` turns into **Get it for macOS / Windows / Linux / Android** from
  `navigator.userAgentData.platform`, `navigator.platform`, `maxTouchPoints` and the user agent,
  pointing at the asset in `GET_BUILDS`), **Download Preview** (the 0.9.0 preview release), **Use On
  Web** (`WEB_PORT_URL`, now the public `/vpod/web/` page) and a **Download by
  platform** line with the explicit named files (macOS `.dmg`, Windows `.zip`, Linux `.tar.gz`,
  Android `.apk`) so every computer can download without relying on detection. A platform with no
  build of its own (iOS today) and unknown or unsupported browsers keep **Get it** and lead to the
  preview release. `end()` adds the same CTA to the footer of every page (`get_footer()`): one button
  per platform with its asset name, plus the release page. The asset URLs, the release URL, the tag
  and `WEB_PORT_URL` live only at the top of `tools/site/gen.py`; changing the tag there moves every
  button.
- The Android phone on `/vpod/` is a CSS mockup frame (1080 x 2340) around `www/assets/app-android-main.png`,
  a real capture of the vPod Android app. The caption says plainly that the frame is a drawn mockup
  and the screen is the app's own capture. The iOS page uses the guest's Now Playing capture.
- `/downloads/` is the resources page: the store-version import path (Install Firmware Files for the .bin firmware, Games > Install from File for game zips) and the file table from `tools/site/downloads.py` (`PACKAGES`): the unencrypted iPod classic 2.0.5 package, RepriseOS 0.5.5, Rockbox 4.0, the forks, Iridium Full 0.9.0, and the Click Wheel Games Preservation Project archive. It names no app marketplace; the store versions are just "the store versions of vPod". Linked from `/get/`, the vPod page, the game archive and the footer.
- `/vpod/web/` is live: the web lane's shipped bundle sits there as static files
  (`www/vpod/web/`, never run through `gen.py`, no `/Users/...` paths inside). The describe copy is
  `page('vpod/web/about/')` in `tools/site/pages.py` and says only verified facts: vPod Play as the
  default tab (pick a game, loading screen, plays), the vPod tab as the full emulator with firmware
  plus drive, everything bundled or streamed with ETAs, and the known guest reset about 20 s after
  boot (shared-core defect being fixed), so the shelf and the launch loop work. Add verified facts
  only when the web lane reports them.
- No address, password, file path or owner's name in a picture or on a page. Ryan Specter is named
  as the developer.
- `/credits/` says who made what we stand on and agrees with `licenses/THIRD-PARTY.md`. Nobody
  removes a credit.


## The progress tracker

`/progress/` is made from `tools/site/progress.tsv`: one row per feature, eight columns, explained at the top of
the file. Whoever tests something changes the row, not the page:

1. Write a note next to the picture, recording or log in `docs/evidence/YYYY-MM-DD-topic/`, name the picture in it, and
   commit it. GitHub gets the notes, not new pictures, so the page links to the note.
2. Change the row: state, date, how it was seen, the note, and what is missing, in words for somebody who only owns the player.
3. Run `python3 tools/site/progress.py`, then `python3 tools/site/gen.py`, and commit both.

There are four states. *Works on the Y2* needs somebody who uses it on their own Y2 (`owner`, `public`), or a camera, a
microphone or the computer at the other end; look at the picture yourself. An owner's report goes into a note under
`docs/evidence/` with its date, what was done, the firmware and the result, without a name or a quote. *Works in part* also covers what only a copy of the player's own screen shows. *Known problem*
rows become the list at `#limits`. *Not checked on the Y2 yet* covers everything that has only run on the bench or
isn't built. `To map: ...` in the last column puts a feature under "Still to be mapped out". The check refuses a row
without proof, with a missing or uncommitted note, or with a claim its proof doesn't carry.
`python3 tools/site/progress.py --test` tries it with bad rows.

## Comparison pages

- `/classy/` compares Classy, the GPLv3 Android launcher and firmware fork that recreates the iPod Classic look, with Iridium and vPod running real Apple, RepriseOS and Rockbox firmware. It keeps the narrative fair to both designs and explains that Classy does not run iPod firmware or the RepriseOS extension catalog.
- `/cost/` compares the cost of an iPod Classic restomod (donor player, iFlash adapter, microSD card, battery, case, Bluetooth mod, pre-modded units and mail-in services) with an Innioasis Y2 plus free Iridium and vPod software. It has USD prices and hardcoded local prices for the US, UK, Germany, Canada, Australia and India, and calls out that the Y2 has integrated Bluetooth and Wi-Fi while no integrated Wi-Fi mod for the iPod Classic was found.
- `/developers/` and `/repriseos/extensions/` document our own package folder `repriseOS-extensions/packages/`, the own catalog merged over the official RepriseOS catalog, Linux payloads inside extensions, Rockbox add-ons for `.rockbox*` profiles whose build has a plugin loader (PodBox 26.12.19 has none), Update Extensions (bridge op 40 and `iridium-install --update-all`) and the six preview repositories. `/developers/` also lists the three Y2 development paths (Android base, Linux base via Y2Linux, iPod Classic via Iridium + vPod), the four developer skills in `.agents/skills/` (`y2-ipod-firmware`, `y2-iridium-lab`, `y2-firmware-extensions`, `y2-firmware-release`), the upstream PR rule in `AGENTS.md` 2c and the Innioasis Updater listing link at <https://innioasis.app/developers.html>. Keep these aligned with `docs/DEVELOPERS.md` and the innioasis-updater `developers.html` page.

## Firmware lists

Every list of iPod Classic firmwares for the Innioasis Y2 puts RepriseOS (recommended) first, then Rockbox (recommended), then the Rockbox forks (PodBox and RockPod), iPod classic, and Iridium Full at the bottom for developers and tinkerers. RepriseOS and Rockbox sit at the top of every list they appear in, including the footer and the home page's firmware wall. Each list says that these are iPod Classic firmwares available to install on a Y2 and that the project is for running your choice of iPod Classic firmware. The Rockbox page and the Rockbox mini-site say that Rockbox is the most feature-complete and stable Rockbox port for the Y2 because it runs the stable iPod Classic Rockbox firmware.
- Prices on `/cost/` are illustrative hardcoded examples gathered on 23 December 2026. Update them in `tools/site/pages.py`; do not add em or en dashes to generated pages.
