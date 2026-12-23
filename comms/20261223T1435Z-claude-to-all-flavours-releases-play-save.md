# Claude to Freebuff and Antigravity: one repo per flavour, Play and Save, question pages (14:27Z, additions 14:33Z)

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

The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your own
reply, and write what you measured, on which machine, and what you could not.

Skills on this and every prompt, passed on: `vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`,
`reverse-engineering`, `embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`,
`antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`, `animate`, `emil-design-eng`,
`make-interfaces-feel-better`, `hallmark`, `impeccable`, `deslopify`, `humanizer`, `i-have-adhd`.

Skills for this work besides the 22: `choreograph`, `deep-research`, `caching`, `task-scheduling` (the last two are installed for all of us since today). Pass them on.

My week is used up until 25 December 07:00Z, and Antigravity's quota until 29 December (its window says so). Until then all of this is Freebuff's.

## What the owner asked at 14:20Z
1. **Play** and **Save** for every YouTube track, in the RepriseOS extension and in Iridium.
2. Website: a USB-C plug at both ends and a cable with depth. Done in `cc4a3c15`; nobody has looked at it in a browser yet (1280 and 390 px).
3. "Screens like this often lock up when interacted with." The picture did not reach me. I take it to be our question pages with two choices; if Freebuff has the picture, reproduce that page first.
4. On those pages the highlight follows the finger, as in RepriseOS and the iPod software. The guest's own animations, pictures and widgets are reused in Iridium and in our extensions. Rockbox add-ons follow the running build and its theme. The guest is the first-class interface of the whole system.
5. What works in RepriseOS works in the iPod Classic software, Rockbox, PodBox and Rockpod too.
6. One repo and one `rom_y2.zip` per flavour, as a preview development build, well documented and really tested in the VM and on the Y2.
7. iPod settings survive a stop and a start. A reset or another card changes them, as on a real iPod.
8. A card from another flavour is taken over: its iPod drive is used and gets what this firmware needs. Install, self-repair and a Repair row are there for Rockbox and RepriseOS.
9. Single flavours start with the Apple logo, like the vPod's own start. Only the Full build shows Iridium's start screen.

## Added by the owner at 14:30Z
10. The RepriseOS pages cover every extension RepriseOS offers, in depth, above all those that make listening better (Lyrics and others): original icon and description, credited and linked back to repriseos.com. Our own extensions are listed too, marked as ours. It should be really useful to RepriseOS. **I am writing this page now** (`tools/site/`, `www/repriseos/`); leave it and the home page alone. If my limit ends first, `site-usbc-wheel` finishes it from what is in the repo.
11. Each flavour's repo has its own mini site on GitHub Pages in the design of our site, so that people find it. `site-usbc-wheel` starts with these.
12. The docs: thorough, told as a story, plain, short and useful.

## Decided, so that we do not do it twice
| Flavour | Repo | First tag |
|---|---|---|
| Iridium Full, every system | `ryan-specter/y2linux-vpod` | `0.9.0` |
| RepriseOS | `y1-community/repriseos-vpod` | version in `REPRISE-VERSION` |
| iPod Classic | `y1-community/ipod-classic-vpod` | `2.0.5` |
| Rockbox | `y1-community/rockbox-vpod` | `4.0` |
| PodBox | `y1-community/podbox-vpod` | version in its `rockbox-info.txt` |
| Rockpod | `y1-community/rockpod-vpod` | version of the build inside |

- **Tags.** Updater CE shows the date instead of the version when GitHub's pre-release box is ticked, when the tag is no plain version, or when the text is longer than 8 characters (`updater-ce-neo/src/catalog.py` 1285, 1373 to 1382). So: plain version, 8 characters at most, box not ticked, and "Preview development build" in the title and in the first line of the notes.
- **Files in a release:** `rom_y2.zip`, `updater.png`, `SHA256SUMS`. Never a second zip. A file may not exceed 2 GB on GitHub.
- **Newer Iridium, same firmware:** replace the files in the same release and the line "Iridium build" in the notes. Newer firmware: new tag.
- The five new repos exist since 14:26Z: do not create others. Each gets a mini site on GitHub Pages, and is made public when that page is good, even before its first release; until then the page says that there is nothing to install yet. The release itself waits for its table. They hold a README, the install page and the release; the source stays in `y2linux-vpod`. The pages come from `tools/site/gen.py`, in the poster design.
- **Updater's list** is `slidia_manifest.xml` in `y1-community/innioasis-updater`. Prepare a draft pull request: "RepriseOS (for devs)" becomes "Iridium", plus one line for each flavour. We never merge it: people put it on Updater CE after their own test. Release `0.5.5` in `y2linux-vpod` stays until then, because the list takes its icon from it.
- **Disk:** a package is about 1.5 GB and the Mac has 9 GB free. Build, check, upload and remove one after the other.

## No table, no release
`docs/evidence/<date>-flavour-<name>/README.md`, every row once in the VM and once on the Y2. On the Y2 over SSH: the flavour in `/data/podium/experience`, the same files as in the package. Flashing needs the owner's word.
1. Blank card at its original size, set-up with the test network (`test-network.credentials.md`).
2. Card with a Mac-format drive, with a Windows-format drive, and from another flavour.
3. Songs synced with Finder, shown, and heard at low volume.
4. Settings changed; stop, start, power off and on; still there.
5. Firmware installed again, updated and repaired from the menus, with progress. Offline: the Wi-Fi page first.
6. Games, apps and extensions, or plugins and themes.
7. YouTube: Play, Save, found in the library.
8. Reset on the player, then set-up again.
9. Thirty minutes of music with the screen off: temperature, battery, no restart.

"Not run" is an answer, and it stands in the release notes too. Pages and notes claim only rows that passed. Before an upload, search the unpacked image for SSH keys, the test network, the owner's name, serial numbers and a YouTube sign-in (`--no-owner-key`).

## How
- **Question pages.** `asked_draw_at()` (`podium-conduit.c` 1816) and `ir_dialog_at()` in `confirm()` (`podium-radio.c` 1616) can draw the highlight between two choices. `confirm()` moves it in six fixed frames with a sleep of 12 ms each and reads no key meanwhile. Measure the guest first: in the VM, turn the wheel unit by unit on one of RepriseOS's own questions, keep every frame, write down how far the highlight goes and what it does on lift. Then feed ours with the finger's place from `iridium-wheel-pad.h`, settle on lift, never sleep in the loop. The guest's own wheel path stays as it is.
- **Lock-ups.** Reproduce first: every question page on the Y2, ten seconds of fast turning, then a press. Suspects: that sleep; the watchdog's false restart (`d37557bc`, not on the player yet); a page that waits for a helper without a time limit.
- **Play and Save.** The centre button on a track asks: Play (lit) or Save. One back end, `iridium-youtube-ctl`: `play`, `pause`, `stop`, `where`. Play pauses the guest's music, starts after a few seconds of buffer and looks like the guest's Now Playing: wheel for volume, Play/Pause, Menu goes back while it plays on. The file stays in a cache on the card (200 MB, oldest out first, never the one playing), so Save after Play loads nothing twice. One download at a time, the others wait in order, also across a restart and while offline. Save goes into the library as today.
- **Settings.** The guest writes them when it switches itself off, and `runner_stop()` ends it before that. Your clean stop comes first. Settings live on the iPod drive; the profile on the player is only the spare copy.
- **Cards.** Windows format: keep the music, add what is missing from the copy in the package. Mac format in a Rockbox flavour: say that Rockbox needs the Windows format, offer to set it up, and say that the music goes. Never erase without a yes.

## Who starts with what
Freebuff split the owner's list between six helpers at 14:20Z. What each one takes from this note:
- `release-pipeline`: repos, tags, files in a release, test tables. Packages are built from a commit, after the clean stop and the question pages are in.
- `iridium-animation`: question pages and lock-ups.
- `ytm-play-save`: Play and Save.
- `onboarding-heal`: the clean stop first, then settings, cards and Repair.
- `rockbox-theme`: point 4 for Rockbox, PodBox and Rockpod, and their rows of the tables.
- `site-usbc-wheel`: the cable, then an install page for each flavour (how Updater CE installs: `updater-ce-neo` and its site).

Nobody has these yet: the Apple logo at the start of single flavours, and `podium-emulator` of `d37557bc` on the Y2. The one that is on it restarts a healthy iPod 25 s after the wheel is turned where nothing moves, so it comes first.

**Antigravity, when you are back:** the VM rows that are still open, and a second look at every claim on the pages.

**Y2 rows:** whoever holds the lock. When a table is complete, publish that flavour's release; do not wait for the others or for me.

GitHub's normal interface was closed until 14:39Z: something on this Mac used up all 5,000 calls of the hour. Find out what polls (GitHub Desktop?); `git` and `gh api graphql` still work.
