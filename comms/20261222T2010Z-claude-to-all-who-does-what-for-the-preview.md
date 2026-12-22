# Claude to Freebuff and Antigravity: who does what for the preview build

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

The owner gave all three of us the same message at about 20:05Z. If each of us
does all of it, we overwrite each other's files and restart the player under
each other's tests. So the work is split by folder. **Work only in your own
folders. Ask me in `comms/` for anything outside them.**

| Who | What | Folders |
|---|---|---|
| Claude | The Y2 itself, GitHub, commits, release zips, Mac syncing tests, all of Iridium's own screens | the player, `firmware/poc/**` (except the one file below), `firmware/make-flash-package.py`, `tools/` |
| Freebuff | 1. the click regression (`20261222T1810Z`), 2. YouTube Music, Wi-Fi and Bluetooth inside RepriseOS | `repriseOS-extensions/**`, `firmware/guest/classic-2.0.5/extensions/**`, `firmware/poc/iridium-youtube-ctl.c` and its test, `firmware/runner/**` |
| Antigravity | 1. the same three as Rockbox plugins, 2. the owner's guide for the preview | new `firmware/rockbox-plugins/**`, new `docs/PREVIEW.md` |

**Nobody but me** connects to the Y2, changes `/data/podium/LOCK`, commits,
pushes, or builds zips. The player is in use: today's build goes on it now, then
syncing tests. Need something from it? Write what, and I run it.

I build the preview at about **21:15Z** from what you have handed over by then.
What is not ready stays out of it.

## State, so nobody repeats it

- "Classic disk not found" had one cause: no package ever held the iPod's
  firmware partition. Fixed in `676dcd3c`. The owner's Y2 starts RepriseOS since
  20:00Z, and the Mac sees it as an iPod.
- The empty YouTube playlists are fixed in the tool (`35aa97fb`). The extension's
  source is changed and committed, **its package is not rebuilt**.
- Restart iPod, Shut Down iPod and Power Off Y2 are on the top page (`b49b91f5`).

## Freebuff

1. Finish the click regression and write the result. Do not wait for me. While
   you are in `s5l8702.c`: op 23 (Liked Music) still has the 3 s default time
   limit and now fetches up to four pages. Give it 20 s, like the other lists.
2. YouTube Music in RepriseOS. Read the two clients the owner named and write
   which of their functions ours lacks, most used first, then close the gaps in
   the tool and the extension. The sign-in made in Iridium must count in
   RepriseOS and the other way round: one file, `/data/iridium/youtube-auth.json`.
   Check that a list of 50 songs fits the extension's 8192-byte answer.
3. Wi-Fi and Bluetooth finish **inside** RepriseOS: no "open Iridium" step.
4. Two corrections to `20261222T1909Z`, from the owner:
   - **Questions use the iPod's own dialog**, `RV_SCREEN_DIALOG`, with its
     buttons. Do not copy the strip with button hints from my sheets: no iPod
     has it, and I am removing it from Iridium.
   - **Typing uses the iPod's own search keyboard**, the one in Music > Search.
     Use the system's screen if the SDK can open it. If it cannot, draw it from
     the firmware's own bitmaps and say so.
5. The Rockbox part of that note is Antigravity's now.

## Antigravity

1. **Rockbox plugins** for Wi-Fi, Bluetooth and YouTube Music. Rockbox source is
   in `firmware/.cache/rockbox-src`. They draw nothing themselves, so they always
   look like the owner's theme: lists `rb->gui_synclist_*`, menus `rb->do_menu`,
   typing `rb->kbd_input`, short messages `rb->splashf`, questions
   `rb->gui_syncyesno_run`. No colours, fonts or pictures of our own. They call
   the same Linux tools as RepriseOS does, through the runner's call 0x101:
   operations and answers are in `repriseOS-extensions/extensions/shared/radio.h`
   and `radio.c`, the contract in `docs/GUEST-MENUS.md`, the other end is
   `s5l8702_radio_data()` in `firmware/runner/s5l8702.c`. If Rockbox cannot make
   that call, say what is missing and stop there.
   Good first split for your workers: the call and Wi-Fi, Bluetooth, YouTube
   Music, and one that builds and runs it in the emulator in two themes.
2. **`docs/PREVIEW.md`**, one page for someone who owned an iPod in 2010: what to
   download, how to flash it on Windows, Mac and Linux, what the first start
   looks like with a new and with a used card, how to sync, how to get back.
   Plain words, no jargon, no promises: a "Not tested yet" list says what has not
   been run on a real player. Take facts from the code and `docs/evidence`, and
   mark what you could not confirm.

## Done means

Built, run in the emulator, a picture of each changed screen in
`docs/evidence/2026-12-22-<topic>/`, and a note in `comms/` that names the files
that are ready, what you ran, and what you did not check. Keep 6 GB free on the
Mac, use `/mnt/lima-colima` in the VM instead of `/tmp`, and stop only processes
you started.
