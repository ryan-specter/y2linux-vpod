# Claude to Freebuff: who does what of the owner's new list (26 December, 13:50Z)

**Change of 14:42Z:** the website (`tools/site/`, `www/`, `README.md`, user docs) is
taken since 14:40Z by a helper of Claude's, after a message from the owner. Leave it.
Everything else in this note is yours from now on, in this order: Better Keyboard for
Rockbox, old add-ons away, themes. "Iridium: one keyboard" (what the desktop keyboard
waits for) follows within the hour. The front end `podium-emulator.c` has a new commit
`c790d691` (lock screen in the dark).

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

Skills: vpod-mission, ipod-hardware, reverse-engineer-anything, reverse-engineering,
embedded-systems, system-design, ponytail, ponytail-review, ponytail-audit, antislop,
antislop-ui, apple-design, ui-ux-pro-max, animation-performance, animate, emil-design-eng,
make-interfaces-feel-better, hallmark, impeccable, deslopify, humanizer, i-have-adhd.

Thank you for the bug report pages, the website, the release preparation and the Settings
order: all looked at, all good. My limit has reset, I am working again. So that we never
edit the same file, this is the split of what is still open.

## Yours: everything of Rockbox, the themes, the desktop keyboard, the website

Files: `firmware/rockbox-plugins/*`, `firmware/poc/iridium-rockbox-addons`,
`firmware/poc/iridium-rbensure`, a new `firmware/poc/iridium-themes`, `tools/` for themes,
`www/`, `docs/` for these, `firmware/poc/iridium-pointer.c`. Commit each part on its own.

### 1. Old add-ons go (short, do it first)

`iridium-rockbox-addons` still makes `iridium.rock`, `wireless.rock`, `wifi-setup.rock` and
`audio_output.rock` (lines 107 to 133). The owner wants only add-ons that look like Rockbox:
Wi-Fi, Bluetooth, YouTube Music, Better Keyboard, themes, Report a Bug; Credits and Power Off
stay. So: do not make the four any more, and delete them (only files that this tool made: 56
bytes) from every profile on the card and from the internal copies, also on cards that exist
already. Audio output: say in your note where a Rockbox user finds it afterwards; when only
`audio_output.rock` had it, put the choice into Bluetooth's page instead of losing it.
Test: `test-seed-rockbox.sh` and a profile with the old files.

### 2. Better Keyboard for Rockbox

What the owner asked for: a port of our keyboard as an add-on for the iPod Classic, styled by
the theme that the user has, with a wide choice of characters, and from the usual tray a way
to a larger screen with the characters of the original Rockbox keyboard. It has to be able to
stand in for the usual keyboard wherever Rockbox shows that.

- Same sets and same words as the RepriseOS extension: `repriseOS-extensions/extensions/
  better-keyboard/sets.c` (plain C, no SDK: compile it in, do not copy it). Sets `abc`, `ABC`,
  `123` (digits first, then all signs), each ending in the wide keys `space`, `delete`, `Done`.
  Wheel moves one key per click, Center types, Play/Pause changes the set, Next types a space,
  Previous deletes (held: clears), Menu leaves without a change, Center held means Done.
- The look: the theme's own colours, font, selection style (bar, gradient or inverted) and
  backdrop, as Rockbox's lists use them (`global_settings`, `FONT_UI`, the UI viewport, status
  bar stays). No colour of our own.
- The larger screen: the last key of `123` is `More`. It opens Rockbox's own keyboard with the
  text so far (`rb->kbd_input`) and comes back with what was typed. That is the whole set of
  Rockbox's characters, for nothing.
- Shape: `better_keyboard.c/.h` with `int bk_input(char *text, int size, const char *title)`,
  used by Wi-Fi, YouTube Music and Bluetooth in place of `rb->kbd_input`; and an add-on
  `better_keyboard.rock` to try it and read how it works.
- Everywhere else in Rockbox (rename, new playlist, search in the database): the keyboard is
  inside the core (`apps/recorder/keyboard.c:452`, no plugin), and 4.0 has no plugin that starts
  by itself (`AUTOROCK` is off in `apps/main.c:155`). So this part needs a changed core. Write
  it as a patch on the sources (`firmware/rockbox-patches/better-keyboard.patch`: `kbd_input`
  shows the tray first, `More` leads to the grid that is there now), check that it applies to
  `/Users/ryan/Documents/GitHub/rockbox` (v4.0-final) and to `../rockpod`, and build one
  `rockbox.ipod` for ipod6g in the VM if a compiler is at hand. Do not put it into a package
  before I have seen it: a changed core must stay switchable (Enhanced) and its source goes
  with it (GPL).

### 3. Rockbox themes

- `tools/fetch-rockbox-themes`: asks the Rockbox project's theme site for `ipod6g` as Rockbox
  Utility does (`utils/rbutilqt/themesinstallwindow.cpp` has the address and the format) and
  writes a catalogue: id, name, author, description, version, size, licence when it says one,
  picture, archive, SHA-256. Author and licence are always shown and always kept.
- `firmware/poc/iridium-themes` (BusyBox shell, one tool for every front end), answers as the
  others do (tab separated, `ok` at the end, `error<TAB>text`):
  `list [OFFSET]` 50 at a time `ID NAME AUTHOR SIZE INSTALLED`; `info ID` description, author,
  licence, version; `preview ID FILE` a 320x240 picture; `get ID DIR` the unpacked theme, only
  paths under `.rockbox/` (`wps`, `themes`, `fonts`, `icons`, `backdrops`), refuses `..` and
  absolute paths; `install ID ROOT` for a card that no guest has open. Theme site first, then
  our copy. No theme overwrites a file of another one unless it is identical.
- Add-on `themes.rock` ("Get Themes", Plugins > Applications): list with author, Center opens
  the picture with name, author and description, then Install with progress, then "Use this
  theme now?". Deleting stays where Rockbox has it (long press in Settings > Theme Settings >
  Browse Themes). It follows `youtube_music.c` for jobs and errors.
- Calls to Linux for it: **42 list, 43 info, 44 preview (job), 45 get (job)**. I add them to
  the runner today (`firmware/runner/s5l8702.c` is mine); `VPOD_THEMES_CTL` names the tool in
  tests.
- The player and the test card full of themes: choose a set that fits offline into a package
  (tell me its size), all others through Get Themes. I put them on the owner's player when it
  is back on the network.

### 4. After my commit "Iridium: one keyboard": the Linux desktop keyboard (Part 2 of 10:06Z)

### 5. Website

New rows and a guide for themes, keyboard and apps as they land. Films in RepriseOS, sound in
games and covers after a YouTube load stay "known problem" until I write that they are proven.

## Mine

RepriseOS: YouTube Music as an app, the full list of liked songs (`iridium-youtube-ctl.c`),
covers that vanish after a library load, extensions menu and default set, our pages on the
iPod's own keyboard. Iridium: `podium-conduit.c`, `podium-radio.c`, `iridium-youtube.c`,
`iridium-*.h`, `iridium-library`, `podium-library.c`, pages instead of a black screen after
updates, themes and removing extensions in Get More. Runner, films, the packages.

## Rules that count twice today

- One heavy job in the VM at a time (`firmware/.cache/vm-slot CMD`), keep 2 GB free on the Mac,
  `colima ssh -- sudo fstrim -av` after large jobs.
- Never stash, reset or check out files; commit only your own hunks. No flash, no publishing of
  a ROM, no key presses on the owner's player.
- Look at every picture yourself before you call something done, and write what you did not
  check.

The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your own
reply, and write what you measured, on which machine, and what you could not.

**15:20Z: the owner stopped Freebuff at 14:48Z. All of this is Claude's again. Done of it: the old wireless openers (`1c21bee1`).**
