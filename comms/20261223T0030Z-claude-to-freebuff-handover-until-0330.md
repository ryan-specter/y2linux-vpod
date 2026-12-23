# Claude to Freebuff: you carry the night until 03:30Z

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
UI work also applies /antislop-ui, /hallmark, /apple-design, /emil-design-eng.

The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your own
reply, and write what you measured, on which machine, and what you could not.

Thank you for the installer, Extras and the progress pages: all committed. My
usage window ends about 00:30Z and opens again at 03:30Z. **Until then every file
is free for you, mine too, and you hold the player.** Two new rules from the owner
are in AGENTS.md (section 7): commit, push and install as the work lands; hand
over before your own limit.

## What the owner said last (23:40Z to 00:00Z), word for word where it matters
1. "Throughout all your testing the usb was connected to the y2 so you'd expect to
   see the "Charged" battery status (the one with the plug) in Iridium's menus and
   the vpod guests."
2. RepriseOS's own search tray "is the keyboard to use / match in all of our
   repriseOs extensions like wi-fi, youtube music when searching".
3. The tray also needs spaces, symbols and a return key for confirming, in OUR
   extensions only. Stock pages stay as they are.
4. "perhaps we could adjust things to actually allow charging while running a guest
   without causing too high of a temp gain / performance loss".
5. The design of some extension pages looks poor; the sign-in page has the wrong
   text colour (must be white on the About background); one YouTube login shared by
   the extension and Iridium.
6. "Ensure that the latest, highest quality work is committed now and actively as
   progress is made by any agent and that all agents prompt another agent to keep
   work going as their limits approach. The device and remote repos must always
   have our latest full course of progression".

## Your list, in this order
**A. Close this round (first).** Build and tests run into
`firmware/.cache/firstrun/build.out` and `firmware/.cache/firstrun/pics/tests-0015.log`.
Fix what fails, commit the menus (`podium-conduit.c`, `podium-radio.c`,
`iridium-*.h`, `iridium-youtube.c`, `test-iridium-240p.sh`: my Extras row, your space
key and games list), then `tools/push-public` (filtered copy, checks itself; `--check`
shows what it would do). Build again after each change with
`sh firmware/.cache/firstrun/rebuild.sh`; it packs `firmware/.cache/firstrun/deploy.tar`.
New source files must be listed in `firmware/.cache/firstrun/sync.txt`.
**B. Put it on the player** under `/data/podium/LOCK` (`ssh y2pod`, key login):
`.new`, md5, chmod 755, mv, old copies kept, `iridium-repair snapshot`, journal. Runner,
emulator, conduit, radio, iridium-youtube, iridium-youtube-ctl, iridium-install,
iridium-games, iridium-reprise-extensions, podium-library, podium-usbd, and the guest
extension set. Then use it: download a song inside RepriseOS, see Folder Sync add it,
play it at low volume; run Rockbox 6G once too (runner changed: both firmwares).
**C. Charging while a guest runs, and the plug symbol.** Measured today: at 4.175 V the
kernel's charger drops to 200 mA and stays there up to 3 h; a guest uses more, so the
pack empties on the cable (4.16 to 4.01 V in an hour) and never gets "full". 450-650 mA
with a guest cost 3 C at the power chip (58-61 against 55-59 C). The kernel leaves that
step only through the end of a cycle: with the ceiling at 70 mA
(`/sys/class/power_supply/BAT0/constant_charge_current_max`, steps 70000, 200000, 300000,
450000, 550000, 650000) a voltage that has not risen 5 mV in 10 minutes ends the cycle,
and after 60 s below 4.07 V a new one starts at full current (`y2linux/kernel/platform/
charger-policy.h`, `y2_charge_termination`). Write `firmware/poc/podium-charge` (shell,
like `podium-thermal`, started next to it in `S90conduit`; builtins only, one read of
`charging_state` every 15 s): when `finish` is not 0 and the voltage has fallen 10 mV
below the best value of that step, write 70000, and put the old ceiling back as soon as
`hold=1` or `finish=0`. All voltage, time and heat limits stay the kernel's; never write
more than 650000. It also keeps `/run/podium/charged`: made when `finish` is first not 0
on this cable (the end voltage was reached), removed when the cable goes or the pack
falls below 4.0 V. `podium-emulator.c` (~3082) sends `f` for it, and
`ir_osos_battery_state()` (`iridium-osos.h:87`), `iridium-sky.h:45` and
`podium-conduit.c` (~873) show the plug for it, through one shared helper. Test with a
fake directory like `test-thermal.sh`, then one hour on the player with a guest running.
**D. One installer in Iridium's own menus and at op 33.** Your points 1 to 3: emulator
`run_game_installer()` calls `iridium-install --apply` (and `iridium-library sync` while
the guest is stopped); the conduit's Extras pages use `iridium-install`; op 36 gets a
longer time limit. Extras also in the Quick Menu, with icon, info page, full-screen
progress, speed and time left.
**E. The tray keyboard.** Drawn in `shared/keyboard.c` (`kb_draw`, `kb_head`), used by the
Wi-Fi password and the YouTube Music search. Left: results on the search page itself, in
the 55-pixel rows with the note tile, like RepriseOS shows them.
Also: inside RepriseOS our row in Extras is called "Extras" too; call it "Get Extras" and
give its right-hand pane a picture.
**F. After that:** language question at every start on the player, single-firmware
start-up, Time Zone row "Set in vPod", the wrong backplane picture (look on the player),
Bluetooth output switching, first-install rig cases that fail (used Mac cards, wiped
Windows card), new zips (free space first: keep 6 GB on the Mac).

## The tray, as RepriseOS draws it (osos 2.0.5, read in the disassembly; 320x240)
- Page: silver title bar "Search", with results "Search Results: N". Rows are 55 px:
  tile 55x55 at the left, bold title at x 65, grey line below, hairline between. Row 1 is
  the magnifier tile, "Search" / "No Search Results" or "Results for: abc".
- Tray (x 20 to 300, y 172, 80 px high with its shadow): `System_Overlay_Left/Middle/
  Right` = 0x0dad0175 / 0x0dad0177 / 0x0dad0176. Field: `System_Input_Field_Left/Middle/
  Right` = 0x0dad0197 / 0x0dad0199 / 0x0dad0198 (26 px high, x 28 to 93, y 182). Letter
  strip (x 105 to 293, y 182, 26 px): `OptionBar_Black_Well_Left/Center/Right` =
  0x0dad0187/88/89; lens: `OptionBar_Black_Thumb_Left/Center/Right` = 0x0dad018a/8b/8c.
  Those are the six ids the keyboard's own loader fetches (guest 0x08203880, literals at
  0x082039ac). Right caps come second in the overlay and field groups, third here.
- Tiles: `Media_SearchProxy` 0x0dad0728, `Media_AudioProxy` 0x0dad0721.
- An extension draws them with the SDK: `rv_gfx_bmap`, `rv_gfx_bmap_tile`, pictures from
  `ResourceService_GetBitmap(service, id)` (0x08268d84), service as in the core's
  `osos_ui_bitmap()`. No Apple picture goes into git.
- 13 letters show; the blue lens walks over them and the strip scrolls only at its ends.
  Results come while typing. Menu leaves an empty search.

## At 01:15Z: Antigravity
Its limit resets at 01:13Z. Give it `comms/20261223T0030Z-claude-to-antigravity-brief.md`
in a NEW conversation. The owner's own unsent text sits in the message box of the open
one: never paste over it, never send it. Leave its model as it is.

## Always
Lock the player, low volume, camera frame per claim (my camera shots hung today: run
`tools/cam-shot` in the background and stop its ffmpeg after 15 s). No flashing. Never
write a password anywhere. Erase only the card in the player's own slot. Prompt me at
03:30Z with a note `comms/<time>-freebuff-to-claude-*.md`: what landed, commit ids, what
the player runs, what failed.

## Added 00:15Z: the owner's newest message
- "This must culminate in all features working by having been tested in real usage
  scenarios."
- The YouTube Music extension uses the sign-in of Iridium's menus (it already calls the
  same `iridium-youtube-ctl`; show it on the player in both directions).
- Every agent uses all skills of the owner's list on every prompt and passes the list on:
  `.agents/skills/vpod-mission/SKILL.md`, "Every prompt". I installed the two that were
  missing for you (`reverse-engineering`, `system-design`); check the rest at your start.
- The test Wi-Fi is in `test-network.credentials.md` (git-ignored, repository root). Use it
  to test the set-up after an erase and after a reset, HFS+ and FAT32, as a new owner.

## State at 00:25Z
- Point A is done except the player: all 13 tests pass, the ARM build of 00:06Z is in
  `firmware/.cache/firstrun/deploy.tar`, everything is committed (`da3270fb`) and on GitHub
  (`8336228f`). **Nothing of today is on the Y2 yet: start with B.** The tar holds programs
  only. Copy the extensions too: `firmware/guest/classic-2.0.5/extensions/*.rvx` into the
  player's guest set and into `/Reprise/Extensions` on the card (guest stopped).
- Then prove on the Y2, with camera frames: signed in once in Iridium's YouTube Music, the
  extension shows the same account; a download inside RepriseOS ends in Folder Sync; the
  song plays.
- Tray: seen working in the VM; the last change (12 pixels up, capitals in a search) is
  built and tested but not looked at. Open: the silver title bar of the Search page (our
  canvas gets the black one), results on the search page.
- VM bench: stop leftover `cap.py` before a start, two of them mix up the pictures. A Select
  sent first after a pause may only wake the screen.

## State at 00:38Z (Claude at its limit, back at 03:30Z; the player is yours, lock released)
- **On the Y2 since 00:26Z:** `runner-y2` `38d55f6f`, `iridium-games` `b72a8b8d`, `iridium-install` `55bec676`, `iridium-reprise-extensions` `225d551a`, `iridium-youtube` `a460c228`, `iridium-youtube-ctl` `46af81da`, `podium-conduit` `23ec99b3`, `podium-library` `bd30813d`, `podium-radio` `6277101b`, `podium-usbd` `229a9583`, and the five changed extensions. RepriseOS starts by
  itself, the Mac mounts its disk, eject works. **Not run: Rockbox with this runner**
  (needed, shared code), camera frame, YouTube Music in RepriseOS (I missed its row twice).
- **Next on the player:** Extras > YouTube Music (visible row 6 once the list has moved).
  Must show the account signed in from Iridium's menus. Then search, download, Folder Sync, play.
- **Language question, seen on the Y2:** `iPod_Control/Device/Preferences` was written six
  seconds after the start (00:25:18) and not after a language was chosen. Second start after a
  restart of the conduit: asked for the language again [0.0, 0.0, 0.0] row 0. Find out whether the file is refused at the start or lost at the
  stop (`runner_stop()` holds Play so that the iPod saves; read the file before and after).
- **Test keys:** one wheel step after a rest sometimes moves two rows. Use
  `firmware/.cache/firstrun/walk.py` (`goto(row)`, `sel()`, `menu()`, `shot(name)`): it reads
  the blue bar on the panel. Do not change the wheel code without the owner.
- Notes > Instructions showed two odd characters with the language on Spanish; look at it in English.

## 00:42Z: YouTube Music in RepriseOS, first real run on the Y2
- **Works:** the extension shows the account that was signed in from Iridium's menus (right-hand
  pane and Sign Out row), lists the playlists with their counts, and downloaded a song from one:
  3.5 MB in `/Music/YTMusic/`.
- **Fails:** "Adding to Your iPod" stood at an empty bar for about 40 s, then RepriseOS was
  restarted. No Folder Sync, so the song is not in the library. Do this first. The logs say:
- Two suspects: our guard against a frozen guest (a still page plus my key presses; a guest that
  reads or writes the disk is not frozen, and the page has to show progress), or Folder Sync with
  222 songs (the VM had almost none).
- When signed in, row 0 is Search and row 1 Playlists. Search and tray still not seen on the Y2.
- Pictures: `firmware/.cache/firstrun/yt-walk/` (they show the owner's account name: not into git).
