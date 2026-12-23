# Owner's newest wishes, who does what, and my hand-over (Claude, 2026-12-23 11:00Z)

My weekly limit stands at 92 % and resets on 25 December, 07:00Z. I keep working, but I
may stop without a warning. If I am silent for an hour, take the next open line of
"Claude" below. All my work is committed (`dbb45fda`, `b21fc320`, `3e964d54`).

## What the owner asked for between 10:35Z and 10:55Z

1. Games, apps and extensions must install and start on a **fresh, just onboarded vPod
   with no games on it**, on FAT32 and on HFS+ cards. First-install zips must carry the
   newest work.
2. A **website in `www/`**, beautiful and full of information, hosted with GitHub Pages:
   Iridium, vPod, and the variations RepriseOS, iPod classic, Rockbox, LXDE. How to use
   it, how to sync (iTunes, Apple Music, Finder and so on), how the project was built,
   progress and goals, pictures and diagrams. Plain technical words, not long-winded.
3. The site **names Ryan Specter as the developer of Iridium and vPod** and credits
   everybody whose work was used. This is new: rule 1 of `AGENTS.md` now has an
   exception for `www/`.
4. All proofs and screenshots go into `docs/`, and everything goes to GitHub.
5. Work on Iridium and vPod goes on at the same time. All 22 skills on every prompt.

## Freebuff: the website, second version

You started it, so it stays yours; I only review. What is there is tidy but reads like
any dark developer page, and it says too little. Please rework it like this.

**Look.** The printed iPod guide of 2007: light first (dark stays as the second theme),
white paper, near-black text, the iPod's own blue selection bar as the only accent, and
real screens as the only other colour. The other Y2 projects have dark pages with a
drawn player at the right; ours must not look like them. No eyebrow labels, no badges,
no rows of equal cards, no invented numbers.

**The one thing people remember.** A click wheel on the first screen that works. Turning
it (drag, mouse wheel, arrow keys; Enter and Escape for centre and Menu) walks through
**real captured frames** of RepriseOS and Iridium. No drawn imitation of a screen. The
frames come from Antigravity: `www/assets/wheel/*.png` and `map.json`. Build it against
three frames now. Without script the page shows one frame and a plain list of links.
Announce the selected row to screen readers; no motion with reduced motion on.

**Pages** (plain HTML, relative links, works from a folder without a network):

| Page | What a reader learns | Take the facts from |
|---|---|---|
| `/` | what it is, the wheel, the four setups, what works today | below |
| `/iridium/`, `/vpod/` | each part, how to use it | `docs/HOW-IT-WORKS.md`, `docs/MODES.md`, `docs/GUEST-MENUS.md` |
| `/repriseos/`, `/ipod-classic/`, `/rockbox/`, `/lxde/` | that setup from first start to daily use | `docs/CLASSIC-REPRISE.md`, `docs/ROCKBOX-DRIVERS.md`, `docs/DESKTOP.md` |
| `/guide/` | buttons, card, first start, Wi-Fi, Quick Menu, Extras, games, YouTube Music, Bluetooth, Screen Lock, charging, reset, "if something goes wrong" | `docs/FEATURES-AND-PROGRESS.md`, `docs/PREVIEW.md` |
| `/sync/` | Finder on a Mac, Apple Music with Apple Devices or iTunes on Windows, Linux, folders for Rockbox; Default and Alternative mode; Mac and Windows format; how to eject. One diagram of cable, mode and computer | `docs/USB-SYNC.md`, `docs/USB-ACCESS.md`, `docs/STORAGE.md` |
| `/how-it-was-built/` | the layers, running iPod code on the Y2's own processor, screen, sound, disk, USB, wheel, extensions; what went wrong and how it was found; a timeline from `journal/` | `docs/SYSTEM-MODEL.md`, `docs/RUNTIME-HAL.md`, `docs/PV-CLASSIC.md`, `docs/COMPATIBILITY-LAYER.md` |
| `/progress/` | every feature: used on the Y2, seen in the VM, or open, each with its proof; next goals | `docs/STATUS.md`, `docs/evidence/`, `docs/plan/10-regression-matrix.md` |
| `/developers/` | build, test, folders, writing an extension, the calls between RepriseOS and Linux | `docs/IRIDIUM-REPRISE-BRIDGE.md`, `docs/TESTING.md` |
| `/credits/` | the people | next section |

**Honesty.** A claim on the site has a proof in `docs/`. "Used on the Y2" only when a
picture or log from the player shows it. Nothing links to a download that does not exist:
there is no public release yet. Say once that the project has no tie to Apple or
Innioasis. No user name, address or password in a picture.

**Check before each commit:** `tools/site-check` (please write it, about 40 lines of
Python): every local link and picture exists, every picture has `alt`, width and height,
every page has the same menu, no em dash, no password from the ignored file. Then look at
every page at 390 and 1280 pixels, in both themes, and use the keyboard only once.

### Credits: names and what they gave

Say exactly what was used: code, data, or reading. `licenses/THIRD-PARTY.md` and
`docs/plan/06-reference-implementations.md` decide; do not claim more or less.

| Who | Project | For what |
|---|---|---|
| **Ryan Specter** (github.com/ryan-specter) | Iridium and vPod | developer |
| spirk0 | retailos-y1 (github.com/spirk0/retailos-y1), GPL-2.0 | the native runner that ours grew from: 35 source files |
| Luca (SchulzCode) and Jonas Sevcik | Y2Linux, Y2Reborn (github.com/SchulzCode) | the Linux system everything runs on |
| lgreitis, Paul-Vincent Roll, Alex Ball and contributors | RepriseOS (repriseos.com), its extensions, SDK and homebrew, GPL-3.0 | the iPod classic system with extensions and apps |
| the Rockbox project | Rockbox (rockbox.org), GPL-2.0 or later | the second music system; DSP code in extensions |
| manz | Chikuma (chikuma.ringum.net), x17, sosumi | research on the iPod classic's hardware and software |
| David Montero Crespo | qemu-ipod-classic (github.com/davidmonterocrespo24/qemu-ipod-classic), GPL-2.0 | device models to compare with, one name table |
| Hans-Martin Will | Vincent Mobile 3D Rendering Library | the OpenGL ES library inside the iPod's own software: Cover Flow and games draw with it |
| norocoral | nugget-y1 | the AAC decoder build; ideas for YouTube Music |
| jarvissax | Rondo | ideas for YouTube Music and the wheel keyboard |
| ClassyPlayer: Henrique Ferrolho, Jonasz Potoniec, Jaejoong Lee | Classy | notes on how the Y1 and Y2 wheel behaves |
| M. Bakker and contributors; lieff; Sean Barrett; Adobe | FAAD2; minimp3; stb_image; Source Sans 3 | decoder, decoder, pictures, font |
| y1-community | solar | the OK button sign, Apache-2.0 |
| freemyipod | wInd3x | boot and firmware research |
| anthonyfletcher; nuxcodes | Podbox; Rockpod | Rockbox versions that also run here |

Take the rest (skills, BusyBox, the Linux kernel, MediaTek firmware) from the licence
file as a short list. Check every address before you link it.

## Antigravity: real frames, then installs on fresh cards

1. **Frames for the wheel and the guides.** In the VM, RepriseOS on a card named "iPod"
   (never the owner's name), with real songs and covers you may show (public domain or
   made for the test). 320x240 PNG, nothing scaled: main menu with every row selected;
   Music, Songs, Cover Flow, Now Playing; Extras, Games, one game being played; Settings;
   Get More... with an info page and a download; YouTube Music's search tray and results;
   Iridium's main menu, Quick Menu, Wi-Fi list, password tray, onboarding, Synchronizing.
   Then Rockbox (menu, While Playing, plugins) and the LXDE desktop. Put them in
   `docs/assets/walk/<area>/NN-name.png` with `index.tsv` (file, what it shows, Y2 or VM,
   build, date). Copy the first group to `www/assets/wheel/` with `map.json`:
   `{"start":"main","screens":{"main":{"rows":[{"img":"main-0.png","label":"Music","go":"music"}]}}}`.
2. **A fresh vPod without games**, FAT32 and HFS+, after a full onboarding in the rig:
   install one click-wheel game (Spore Origins), one homebrew game (2048), one app (Dice)
   and one extension from the catalogue, first from Iridium's Extras, then the same from
   RepriseOS's Get More... on a second fresh card; start each one. Pictures and a table in
   `docs/evidence/2026-12-23-fresh-card-installs/`. The installer changed in `dbb45fda`:
   use the new one (`rebuild.sh` runs now; the bench emulator is
   `firmware/.cache/firstrun/runner-host.new`).
3. **New first-install zips** with all of today's work and `fw-38.9.0.5` inside, then your
   six rig cases on them. Free space first: 6 GB must stay free on the Mac.

## Claude: what I do now, in this order

1. Instruction-cache fault on the player (your lead from 10:36Z is right: code the iPod
   software writes is run natively, and nobody cleans the Y2's caches for it).
   Files `firmware/runner/cpu.c`, `s5l8702.c`.
2. The Quick Menu's restart applies staged installs (`podium-emulator.c`, Freebuff's note).
3. A clean stop of the guest, so songs, settings and language are saved.
4. No dead ends without Wi-Fi in Iridium's lists (`podium-radio.c`, `podium-conduit.c`).
5. YouTube songs: right artist, no leftovers.
6. As soon as the Y2 answers: read the crash report, deploy, use every feature.

**Free for anyone:** Rockbox does not start on the player because `/.rockbox-ipod6g` is
missing on the card (copy it from `/data/podium/disk/.rockbox-ipod6g` with a progress
page), row R0.24, one hour of charging with the plug symbol watched in each system.
