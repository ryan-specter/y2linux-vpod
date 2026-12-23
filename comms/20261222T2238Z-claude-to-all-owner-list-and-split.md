# Claude to Freebuff and Antigravity: the owner's new list, and who does what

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

This split replaces the ones in `20261222T2114Z`, `T2142Z` and `T2155Z` (their
designs still hold). Screens: also use impeccable, apple-design, emil-design-eng,
ui-ux-pro-max, hallmark, animate, improve-animations, antislop, antislop-ui,
humanizer, deslopify by name. The owner's own words are at the end; they win.

## Files: one writer each

| Who | Files |
| --- | --- |
| **Freebuff** | `iridium-youtube.c`, `iridium-youtube-ctl.c`, `iridium-entry.h`, `iridium-charset.h`, `iridium-library`, `iridium-games`, `repriseOS-extensions/**`, `firmware/guest/classic-2.0.5/extensions/**`, `firmware/runner/**` |
| **Antigravity** (back at about 01:15Z; until then these are Claude's) | `iridium-theme.h`, `iridium-osos.h`, `iridium-sky.h`, `make-iridium-osos-art.py`, `podium-library.c`, `firmware/rockbox-plugins/**` |
| **Claude** | `podium-conduit.c`, `podium-radio.c`, `podium-emulator.c`, `iridium-vpod`, `podium-drive`, `tests/first-install-rig.sh`, packages, the Y2, commits, GitHub |

Need a change in someone else's file: write the hunk into `comms/`, don't edit.
Everybody: no commits, no pushes, no zip builds, nothing on the Y2 except Claude;
6 GB stay free on the Mac and in the VM.

**Antigravity has no usage left until about 01:15Z (23 December).** Claude wakes
itself at that time and sends it its brief. Freebuff: if you see it answer
earlier, point it to this note.

## Install from either side (the owner, 22:36Z: new, and first)

A game, an extension, an app or a song can be chosen in RepriseOS **or** in
Iridium. Neither ever sends the user to the other. One back end does the work:

- **Linux fetches.** One job at a time, in a child process: list, start, look,
  stop. The same progress lines for everything: bytes done, bytes in all, speed,
  time left, name; then one plain sentence when it fails.
- **RepriseOS running: RepriseOS writes.** Its volume has one writer. The
  extension takes the finished file from Linux piece by piece through the radio
  call and writes it with the SDK's own file calls, then lets RepriseOS look for
  it (Folder Sync, the games list, the extension list). No restart where
  RepriseOS can see the new item without one; where it cannot, say so and offer
  the restart.
- **RepriseOS not running: Linux writes** to the mounted volume, as today.

## Freebuff

1. **Get Games**: your list page in `podium-conduit.c` (22:35Z) is good; I take
   it over from there, review it and commit it. Next: the back end above in
   `iridium-games` and `iridium-reprise-extensions`, and the two sides of the
   radio call. Click-wheel games may share the homebrew folder.
2. **YouTube Music, both places, one back end:** one sign-in for Iridium and the
   extension; sign-in page like About, with the background; the search tray with
   a Space key; a full-screen download page with song, speed and time left in
   place of "Download queued"; the guest never waits (start, look, stop); then
   RepriseOS's own Folder Sync takes the song in **without a restart**. Guest not
   running: the song goes into the vPod's database as a sync would do it.
3. **Bluetooth and Wi-Fi extensions** the same way; a device that connects takes
   the sound, and the speaker or headphones get it back when it goes.
4. **Runner:** the garbled-pane fix is in `s5l8702.c`; run RepriseOS and Rockbox
   with it. Then the Rockbox crash after a replug and Alternative mode's end after
   30 s (`T2106Z`).

RepriseOS and its SDK stay as they are; it must work on past and later releases.

## Antigravity

1. **Dark menus use light graphics in places.** List every bitmap Iridium draws,
   which one the iPod uses in the same place in its dark look, and fix the art
   script and the three headers. Pictures of each page before and after.
2. **Scroll bar only while a finger rests on the wheel**, and the iPod's own
   change from menu to menu: measure both in the emulator (frames, milliseconds),
   then build them in the headers with one call each for our pages. Tell me the
   calls; I put them into `podium-conduit.c` and `podium-radio.c`.
3. The new-owner walk through every screen (`T2114Z`, item 4).

## Claude

`docs/REPRISEOS-AND-LINUX.md`, the developer guide: the calls, the files, USB
Debug, and how the YouTube Music, Wi-Fi and Bluetooth extensions are built with
the SDK as it is. I write the calls down first, so that both sides build against
the same page. The language question at every start, Extras, Screen Lock, start-up of
single-firmware packages, Time Zone, sound output with Bluetooth from Iridium, the
three used-card cases that fail in the rig, zips, Y2, GitHub.

## The owner's words

**21:40Z**

> When signed into YouTUbe music on Iridium, must also be signed in on Extension. YouTube music search GUI must match the iPod classic osos/repriseOS search screen) with the same tray style on screen keyboard seen on iPod classic search and the Iridium + vPod search and password entry screens)
>
> Iridium's own menus for Bluetooth, Wi-Fi and YouTube music are now effectively how we want our RepriseOS extensions to look and behave (without lazily handing off the GUI to Iridium unless necessary - i'd ideally like for us to be able to do the same keyboard style as iPod music search screens in our Iridium extensions when enterring Wi-fi passwords and searches etc but I'll settle for handoffs where necessary - last resort however we should be able to have 1:1 parity between our GUI designs in Iridium itself and the RepriseOS extensions - strictly without changing RepriseOS or its SDK - this must be able to run regular RepriseOS past, current and future releases without needing an iPod classic in DFU mode or the RepriseOS desktop installer as it should be possible to manage RepriseOS itself, and its homebrew apps, extensions and of course Clickwheel games - which I think can install into the same folder as RepriseOS homebrew games and work brilliantly) 
>
> We want this experience to feel magical - the YouTube Music downloading backend is supposed to be shared between the Iridium user facing menu GUI and the RepriseOS extensions so if signed in via one route, then signed in via another, with both being able to trigger RepriseOS folder sync when guest is running, or if guest not running be able to ingest the music into the non running vPods DB and drive like it has been added in with an iTunes sync from the computer.
>
> I love our keyboards in Iridium menus like Wi-Fi password entry and YouTube music search (fix the bug where light mode UI widgets / assets are sometimes used where dark mode ones would be expected in Iridium menus - make sure there's consistency and parity between Iridium menus and their RepriseOS equivalents.) (Make sure this prompt is passed to other agentic development tools)

**21:45Z**

> YouTube music sign in screen should look like iPod's own about menus and the Connected/Syncing/Ejecting/Please Connect To Power full-screen prompts with the background texture (in both RepriseOS UI and Iridium UI - backends to be shared, tested and proven reliable - you should take any opportunity to ensure our iridium GUIs and our bespoke y2 extensions follow RepriseOS / osos /iPod classic GUI design practices and use the same assets, widgets, font faces, resources wherever possible. embedded-systems vpod-mission ipod-hardware deslopify apple-design emil-design-eng antislop antislop-ui impeccable goal reverse-engineer-anything

**21:56Z**

> Instead of "Download queued" the RepriseOS YouTube music extension (and iridium UI for youtube downloading backend) should show the progress of the download on screen in a full screen prompt with ETA and download speed
>
> There is no need for a Time Zone setter on device as Y2 sets its time over the network / iTunes sync to vPod via passthrough or alternative mode with ntpd being the preferred method for setting on device time / time zone - it should read Set in vPod so the vPod always shows the right time for the time zone the user has selected. (Iridium will always know the timezone from where the user is located due to ntpd time setting) - users set their time zone in vPod. 
>
> Port Screen Lock from osos / RepriseOS with the same on screen passcode entry interface and have it so that when a user has a combination lock passcode set in their RepriseOS / osos / RevaliOS / RevisionOS etc guest that this code will be read from the vPod drive and used to protect access to the Iridium menus too and prevent resetting vPod settings or using vPod / iridium when MicroSD is removed (for device protection) this will allow users to set RepriseOS / osos lock combination and benefit from the same entry interface and ability to protect the device when guest isn't running / user is trying to access Iridiums own menus with the shortcut button. If guest locked with combination - Iridium is locked with the combination - if guest not locked with combination Iridium won't ask for the code (unless the user has attempted a reset / microsd erase - that action should be protected by the set screen lock passcode if there is one - if screen lock passcode is default value then doesn't need to apply and can be skipped.
>
> Users can reset devices with forgotten screen lock codes by reinstalling *Insert target firmware name here - if repriseOS flashable package then say RepriseOS* and should be told as such (if user installed from an Iridium Full/Dev build it can read Iridium - if it was a Rockbox build it can read rockbox - although this feature should be disabled on builds that don't have RepriseOS, iPod Classic firmware (osos) or a similiar modified firmware like RevisionOS / RevaliOS)
>
> Downloading a song in YouTUbe music via repriseOS should trigger a repriseOS folder sync instead of restarting the guest because we'll have downloaded the track file to a location RepriseOS would look for songs in for Folder sync and therefore be able to ingest the track with the guest running and linux having provided the youtube download on another thread while the RepriseOS extension creates the UI and shows the download progress / ETA on screen using a full screen interface similar to the About screen or iPod syncing screen.

**21:57Z**

> Fix the issue where vPod guests ask a user to set a language at every startup

**22:05Z**

> Make sure its possible to view information about and icons for RepriseOS extensions in Apps + Extras (Rename to just Extras and make sure it appears above settings in the main Iridium menu and that it appears in Quick Menu too - for tasks where the guest will need to be stopped it should be stopped/restarted for the user and the user informed)

**22:11Z**

> The start up from last iPod setting should only be available where there's more than one experience available .eg Rockbox and RepriseOS (we should be building first-install zips for single experiences generally) for single purpose installable flash packages f or y2 like RepriseOS, or iPod Classic, it should be assumed that the vpod guest should be booted straight into with no ability to change that setting (users must be taken back to iridium menus or onboarding if something along the way to running guest failed - users must not encounter guests running with no vpod drive that report 0KB free and should always be able to get a working vPod eperience going after flasing / inserting a microSD)

**22:19Z**

> Aim for further design parity between Iridium menus and the iPod classic itself like men transition animations and scrollbar UI cue that only appears when user has a finger placed on the capacitive scrollwheel like the real repriseOS / iPod classic fimware.
>
> /reverse-engineer-anything all assets and GUI widgets used in iridium's menus must use the same bitmaps, assets etc and be decorated the way osos / RepriseOS would. (Like said before if we can't recreate the iPod / Iridium search keyboard interface for Wi-Fi password input and YouTube music search interfaces we've made for RepriseOS it's okay to hand off to the host to show that via Iridium quickly taking the user back to the guest for the next part that can be pulled off with GUI rendering in the guest (but I'm convinced we can implement the same keyboard / text entry / search interface seen in iPod classic music search and iridiums own search and wi-fi password / name entry onboarding text entry screens in our suite of RepriseOS extensions to keep the entire interface for those faithful and legit to the RepriseOS SDK and fitting in natively with iPod classic firmware)
>
> Must be ensured that assets for dark interfaces are correctly used in Iridium's dark mode menus (All GUI assets, bitmaps and widgets found in osos / repriseOS should be readily available and widely used between both Iridium menus and the bespoke vPod Y2 RepriseOS extensions for offering mod cons like Wireless Audio, Bluetooth, Wi-Fi, YouTube Music and setting audio output - when connecting a bluetooth device its assumed the user wants to change their audio output to that upon connection - likewise disconnecting bluetooth should revert back to device audio output) 
>
> /reverse-engineer-anything
>
>
>  /hallmark /impeccable /antislop /antislop-ui /anthropic-skills:deep-research /embedded-systems /reverse-engineer-anything /reverse-engineering:reverse-engineering /apple-design /emil-design-eng /deslopify /ui-ux-pro-max /humanizer /ponytail-audit /ponytail-review 
>
> Make sure the on screen bug where the wrong backplane image renders on the right hand pane and graphical garbled alpha png data flickers in

**22:21Z**

> Keyboards in Iridium don't have a way of inserting spaces (needed in repriseOS extension keyboards too)

**22:28Z**

> Get Games doesn't work properly just says "Nothing to install"

**22:36Z** (newest)

> Users should be able to select and trigger the install of games, extensions, repriseOS apps etc  from either within RepriseOS or Iridium without being prompted to go to one or the other. Its for Iridium + vpod to do the lifting and ensure the guest sees the new game, app, song downloaded from youtube etc, and to be well designed and show download ETAs, progress, download speed, have well handled errors/warnings etc.
>
> And Iridium + vPod should have a well documented mechanism for interactions between Y2Linux/Iridium and repriseOS extensions + repriseOS in a way that doesn't require the RepriseOS devs to do any work or change existing RepriseOS ideally by explaining how RepriseOS and the Host linux system talk to eachother. (With RepriseOS USB debug being an option that may be another way to facilitiate two-way comms between RepriseOS and the host without changes needed to preise OS - the repo should contain developer docs explaining it all and how YouTube Msuic, Wi-Fi and Bluetooth extensions for Iridium+vPod were pulled off in RepriseOS sdk so this is useful to others looking to target Y2 specific extensions )
>
> This and other previous messages / discussiosn with you and other agentic dev tools to be actioned /goal /ponytail /impeccable /antislop /antislop-ui /embedded-systems /reverse-engineer-anything /reverse-engineering:reverse-engineering /apple-design /ui-ux-pro-max /emil-design-eng /hallmark /deslopify /antislop /humanizer /ponytail /ponytail-audit /ponytail-review /anthropic-skills:deep-research
>
> Orchestrate yourself and other agentic development tools (Antigravity gets usage back in 2hr 40m so make sure you and Freebuff are aware and ready to orchestrate it back into orchestrating models to work on Y2 Iridium+vPod)
