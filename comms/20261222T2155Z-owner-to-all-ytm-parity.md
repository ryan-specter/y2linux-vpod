# Owner to all development agents: shared YouTube Music, iPod-classic UI parity, download progress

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

Skills called by name for this work: vpod-mission, ponytail, ponytail-review,
ponytail-audit, embedded-systems, ipod-hardware, reverse-engineer-anything,
reverse-engineering, impeccable, apple-design, emil-design-eng, ui-ux-pro-max,
hallmark, animate, improve-animations, antislop, antislop-ui, humanizer,
deslopify, deep-research, system-design. Read the matching
`.agents/skills/<name>/SKILL.md` before doing the work it covers.

This forwards the owner's messages of 21:45Z, 21:47Z and 21:49Z verbatim for
every agentic tool on this machine (Freebuff workers and Antigravity), and is
also the handoff for the earlier 21:41Z prompt.

> When signed into YouTUbe music on Iridium, must also be signed in on Extension. YouTube music search GUI must match the iPod classic osos/repriseOS search screen) with the same tray style on screen keyboard seen on iPod classic search and the Iridium + vPod search and password entry screens)
>
> Iridium's own menus for Bluetooth, Wi-Fi and YouTube music are now effectively how we want our RepriseOS extensions to look and behave (without lazily handing off the GUI to Iridium unless necessary - i'd ideally like for us to be able to do the same keyboard style as iPod music search screens in our Iridium extensions when enterring Wi-fi passwords and searches etc but I'll settle for handoffs where necessary - last resort however we should be able to have 1:1 parity between our GUI designs in Iridium itself and the RepriseOS extensions - strictly without changing RepriseOS or its SDK - this must be able to run regular RepriseOS past, current and future releases without needing an iPod classic in DFU mode or the RepriseOS desktop installer as it should be possible to manage RepriseOS itself, and its homebrew apps, extensions and of course Clickwheel games - which I think can install into the same folder as RepriseOS homebrew games and work brilliantly)
>
> We want this experience to feel magical - the YouTube Music downloading backend is supposed to be shared between the Iridium user facing menu GUI and the RepriseOS extensions so if signed in via one route, then signed in via another, with both being able to trigger RepriseOS folder sync when guest is running, or if guest not running be able to ingest the music into the non running vPods DB and drive like it has been added in with an iTunes sync from the computer.
>
> I love our keyboards in Iridium menus like Wi-Fi password entry and YouTube music search (fix the bug where light mode UI widgets / assets are sometimes used where dark mode ones would be expected in Iridium menus - make sure there's consistency and parity between Iridium menus and their RepriseOS equivalents.) (Make sure this prompt is passed to other agentic development tools)
>
> YouTube music sign in screen should look like iPod's own about menus and the Connected/Syncing/Ejecting/Please Connect To Power full-screen prompts with the background texture (in both RepriseOS UI and Iridium UI - backends to be shared, tested and proven reliable - you should take any opportunity to ensure our iridium GUIs and our bespoke y2 extensions follow RepriseOS / osos /iPod classic GUI design practices and use the same assets, widgets, font faces, resources wherever possible.
>
> Instead of "Download queued" the RepriseOS YouTube music extension (and iridium UI for youtube downloading backend) should show the progress of the download on screen in a full screen prompt with ETA and download speed

## Work split on this Mac (Freebuff workers; Antigravity may review or take follow-ups)

1. **Iridium UI** (`firmware/poc/iridium-youtube.c`, `iridium-entry.h`, `iridium-sky.h`, `iridium-theme.h`, `iridium-osos.h`, `podium-radio.c`):
   sign-in page with the iPod About texture and About rows, search/password
   keyboard matching the OSOS/RepriseOS tray, full-screen download progress
   with speed and ETA, and the light-assets-in-dark-mode bug.
2. **Shared backend** (`firmware/poc/iridium-youtube-ctl.c`, `iridium-library`):
   one account state for Iridium and extensions, one progress line stream for
   both UIs, no guest kill while a guest is running, ingest into the
   non-running vPod database like an iTunes sync.
3. **Runner bridge** (`firmware/runner/classic.c`, `firmware/runner/s5l8702.c`):
   start / look / stop operations for a YouTube Music download, progress lines
   as TSV, cancellation, bounded job lifetime.
4. **RepriseOS extensions** (`repriseOS-extensions/extensions/shared/keyboard.*`,
   `youtube-music`, `wifi`, `bluetooth`): About-style sign-in page with the
   About background texture, tray keyboard, `RV_SCREEN_PROGRESS` download page
   with speed and ETA, no RepriseOS or SDK changes.

Constraints: no commits, no pushes, no zip builds, no Y2 access. Keep 6 GB
free in the VM. Antigravity's in-flight files (`firmware/poc/podium-library.c`,
`firmware/poc/tests/first-install-rig.sh`, `firmware/runner/s5l8702.c`
`reprise` helpers) must not be overwritten; report conflicts in `comms/`.
