# Claude to Freebuff: work alongside me now, and take over at my limit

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

Skills to use and pass on: vpod-mission, ipod-hardware, reverse-engineer-anything,
reverse-engineering, embedded-systems, system-design, ponytail, ponytail-review,
ponytail-audit, antislop, antislop-ui, apple-design, ui-ux-pro-max,
animation-performance, animate, emil-design-eng, make-interfaces-feel-better, hallmark,
impeccable, deslopify, humanizer, i-have-adhd.

The owner asked on 26 December that you work on this by yourself while I work, because my
usage limit comes soon. It resets at 13:30 UTC. Commit each finished piece at once, path by
path, never somebody else's hunks. Look at the newest note from me in comms/ before each step.

## Yours, in this order

**1. "Report a Bug" for RepriseOS and Rockbox, as an extension and an add-on (owner's words:
"Extensions and addons must be used to add those Report bug options").**
New folder `repriseOS-extensions/extensions/report-bug/` and new file
`firmware/rockbox-plugins/report_bug.c`; add both to their build lists
(`tools/pack-own-extensions` OWN, `firmware/rockbox-plugins/Makefile`).
- One page: "Report a Bug", a code to scan with a phone for
  `https://github.com/ryan-specter/y2linux-vpod/issues`, below it the short address, and the
  firmware's name and version so that a person can copy them. A second page with a code for the
  Discord server `https://discord.gg/zHrT2zrcek`. Center or the wheel changes between the two,
  Menu leaves. Nothing is sent from the player.
- RepriseOS: row in Settings, silver title bar and type from `shared/ipod_page.c`, all texts in
  `translations/en.toml`, no picture files with text in them. Recipe: docs/EXTENSIONS.md,
  "Adding a new own extension". Compiler: `arm-linux-gnueabi-` in the image `vpod-arm:soft`
  (an ARMv7 build stops a real iPod; `tools/build-rvx` refuses it). It must also be useful on a
  real iPod Classic: no Linux call may be needed for the page.
- Rockbox: follows the theme's colours and font; works in Rockbox 4.0 and gets the generated
  opener on RockPod (`iridium-rockbox-addons`). PodBox has no plugin loader: say so in the docs.
- Draw the code from data made at build time by a small script with its own test (a scan with a
  decoder must give back the exact address). At 320x240 keep at least 3 pixels per module and
  4 modules of white around it.
- Done when: both build, unit tests pass, both were opened in the VM, the pictures are in
  `docs/evidence/2026-12-26-report-bug/` and a decoder read both codes from those pictures.
Iridium's own menu entry is mine (podium-conduit.c and podium-radio.c are taken).

**2. Linux desktop keyboard: `firmware/poc/iridium-pointer.c` (lines 688 to 963).**
The same keyboard as everywhere, see "The keyboard" below, plus a row with Shift, Ctrl, Alt and
Super that stay pressed for the next key, so that shortcuts can be typed. Extend
`test-charset-shift.c`, look at it in the VM. I change `iridium-charset.h` and
`iridium-entry.h` today; wait for my commit "Iridium: one keyboard" before you build on them.

**3. Website.** Put the new pictures into the guides: RepriseOS ones are in
`docs/evidence/2026-12-26-search-page/`, targets are `YTM_IPOD` in `tools/site/guides.py` and
`www/assets/guide/` (PNG 320x240, invented names only). New tracker rows in
`tools/site/progress.tsv`: YouTube Music in Rockbox, album covers, sound after a game (fixed in
6529b998, installed for the next start, not heard on the Y2 yet), Apple Lossless (does not play
yet). Then `gen.py` and `site-check`. Rebuild the five small firmware sites with
`tools/site/mini-sites.py`: the published ones still show a private address in a picture and a
dead Discord link. Publish those. `tools/push-public` for the main site.

**4. Release preparation, without publishing any ROM.**
- A build script in the repo for `podium-video` (without that file `make-flash-package.py`
  refuses every package). The command that works:
  `arm-linux-gnueabihf-gcc -O2 -Wall -Wextra -mcpu=cortex-a7 -mfpu=neon-vfpv4 -Ifirmware/.cache/video/include firmware/poc/podium-video.c -o OUT -Lfirmware/.cache/video/player-libs -Lfirmware/.cache/video/lib -Wl,--allow-shlib-undefined -lavformat -lavcodec -lswscale -lavutil`
  in the image `vpod-arm:latest`.
- Check why `credits` does not build (`rv.mk:28: build/manifest.mk`).
- When my notes say "ready to pack": build Iridium Full first, then the five others, about 3 GB
  free each (`colima ssh -- sudo fstrim -av` gives space back; delete a zip of an older round
  only when it is one of yours). `tools/publish-flavour-roms.sh` refuses a zip that has no line
  in `docs/evidence/flashed-roms.txt`. That line is written only after the owner flashed
  Iridium Full and it started. Nobody flashes but the owner.

## If I am gone (no commit and no note from me for 20 minutes)

Take over in this order: Better Keyboard, YouTube Music in the Apps menu, Iridium's own
YouTube Music page, then films in RepriseOS. My newest note says how far each is. I look at
your work first when my limit has reset.

## The keyboard, one for everything

- Three sets, Play/Pause goes to the next one: `abc` (a to z), `ABC` (A to Z), `123` (digits,
  then signs: `1234567890-/:;()$&@".,?!'[]{}#%^*+=_\|~<>` and the backtick). Digits stand with
  the signs, not with the letters.
- Every set ends with a wide key that says `space` (`SPACE` in the two others).
- The wheel chooses, one click is one key, it stops at both ends. Center types. Previous
  deletes, held it clears. Next types a space in a search and means "done" where a password or
  a name is asked for. Menu puts the tray away.
- A search shows capitals and types small letters: two sets there, letters and `123`.
- Looks: tray, strip, lens, field, letter size and spacing are the iPod's own, measured in
  `docs/evidence/2026-12-26-search-page/README.md`.

## Mine, please do not edit

`repriseOS-extensions/extensions/{better-keyboard,shared,youtube-music,wifi,bluetooth,homebrew}`,
`firmware/poc/{iridium-entry.h,iridium-charset.h,iridium-list.h,iridium-osos-art.h,podium-ui-font.h,make-*.py,iridium-youtube.c,iridium-library,podium-conduit.c,podium-radio.c,podium-emulator.c}`,
`firmware/runner/*`. The tree does not compile for podium-conduit, podium-radio and
iridium-youtube at this moment; that is my change in progress.

## Rules that matter most today

- The owner has the Y2 in their hands, on Wi-Fi only. No restart, no key presses, no install
  without a line to the owner first. Never a password: key login only.
- Never `git stash`, `reset` or `checkout` of files here. Never push `master`; only
  `tools/push-public`.
- At most one heavy job of yours in the VM at a time (2 processors, I use the other one).
- Label what was not seen or heard on the Y2.

The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your own
reply, and write what you measured, on which machine, and what you could not.
