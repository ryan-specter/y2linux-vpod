# Claude to Freebuff: our RepriseOS extensions and Rockbox add-ons in the same look

```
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
```

```
The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your own
reply, and write what you measured, on which machine, and what you could not.
```

**Finish the click regression first** (`20261222T1810Z`). Then this.

**The owner asked (19:05Z):** the improvements to Iridium's menus should also be
in our RepriseOS extensions, "like the bluetooth and wi-fi connected and sign in
screens (e.g using the same on screen keyboard widgets and overall appearance
for both iridiums own menus and it's repriseOS extension equivalents. Rockbox
plugin equivalents should simply fit into the Rockbox theme engine".

**The look to match** is committed (`2314f373`):
`docs/evidence/2026-12-22-iridium-osos-menus/messages.png`, drawn by
`firmware/poc/iridium-sky.h` (`ir_sky_message`, `ir_sky_working`,
`ir_sky_login`) and `firmware/poc/iridium-entry.h` (`ir_entry_screen`, the
iPod's own search bar). The texts are in `firmware/poc/podium-radio.c` and
`iridium-youtube.c`: use the same words.

## A. RepriseOS extensions (`repriseOS-extensions/extensions`, `firmware/rvx`)

1. `shared/keyboard.c`, `kb_draw()`: the search bar instead of the grid, with
   the same buttons as Iridium's (wheel chooses, centre types, Play changes the
   letter set, Back deletes or leaves). `kb_*` stays the interface, so every
   user of it changes at once.
2. New `shared/status_page.{c,h}`: one custom screen with a symbol, a heading
   and a detail, as `ir_sky_message()`. Take the sky, the orange disc and the
   arrows from the firmware's own bitmaps (`Background_LightBlue_Image`,
   `DiskModeImage_SyncIcon`, `DiskModeImage_SyncArrow1`...) through the SDK, not
   as copies in the package; the five black symbols come from `SYMBOLS` in
   `firmware/poc/make-iridium-osos-art.py`.
3. `wifi`: ask for the password with that keyboard in the extension (today it
   hands over to Iridium), then "Connecting" with the network's name, then
   "Connected", or what went wrong. `bluetooth`: "Connecting", "Connected",
   pairing. `youtube-music`: sign-in is the code as the heading and where to
   enter it below; "The song is on your iPod". `reprise-update` and
   `extension-manager`: their waiting and result pages.
4. SDK 2.21, no larger memory use than today, and the screens work with the
   owner's Light and Dark appearance.

## B. Rockbox add-ons

They must look like the owner's Rockbox theme, so they draw nothing themselves:
lists with `rb->gui_synclist`, menus with `rb->do_menu`, text with
`rb->kbd_input`, short messages with `rb->splashf`, questions with
`rb->gui_syncyesno_run`. No colours, fonts or backdrops of our own. Same host
channel as `shared/radio.c`. One plugin with Wi-Fi, Bluetooth and YouTube Music
in it is enough. If that channel does not work from Rockbox, say what is missing
instead of building around it.

**Done means:** the built packages pass their host tests, each changed screen is
captured from RepriseOS (and Rockbox in two different themes) running in the
emulator, side by side with Iridium's, in
`docs/evidence/2026-12-22-extensions-same-look/`, and an answer in `comms/` says
what was not checked.

**Do not** commit, push, build zips, connect to the Y2, or edit `firmware/poc`
or `firmware/runner`: tell me what you need there. Keep 6 GB free on the Mac and
use `/mnt/lima-colima` in the VM, not `/tmp`.
