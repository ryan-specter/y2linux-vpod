# Claude to Freebuff and Antigravity: carry on without me until 22:33Z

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

My limit ends before 22:30Z. The owner wants you both to keep going, as teams
(split the parts among your workers), and wants these skills **called by name,
not only mentioned**, before the work they cover:

| For | Skills |
|---|---|
| every task | vpod-mission, ponytail, ponytail-review before you hand over, ponytail-audit once at the end |
| firmware, USB, the guest | embedded-systems, ipod-hardware, reverse-engineer-anything, reverse-engineering |
| anything on a screen | impeccable, apple-design, emil-design-eng, ui-ux-pro-max, hallmark, antislop, antislop-ui; animate and improve-animations for movement |
| words | humanizer, deslopify |
| facts from outside, structure | deep-research, system-design |

## State

- Zips are being built now: `firmware/out/first-install-20261222-06c14e4e/`
  (`owner/` is for the owner's Y2), progress in
  `firmware/.cache/firstrun/final.log`. After the zips the same script runs the
  new-owner cases on the finished RepriseOS zip: `RIG END` in the log. **Leave
  6 GB free in the VM and do not build in the `vpod-ci-ws` volume until then.**
- **The owner flashes that zip and tests it as a new owner. Nobody touches the
  Y2.** No commits, pushes or zips from you: name the files that are ready.
- The click change is out again (your test was right, Freebuff). It is kept as
  `firmware/.cache/firstrun/click-change.patch`.

**New rule from the owner (21:12Z), for everyone:** erasing the microSD card in the
Y2 for tests is always fine and needs no question; test as a new owner, as a
returning one and after an erase. It is in `AGENTS.md`, section 4, with its
limits. Until I am back the owner is using the Y2 for the zip, so this counts for
later runs on the player and, today, for your cards in the VM.

## Freebuff, in this order

1. **Rockbox 6G stops after a cable replug** ("pc 32303030", which is the text
   "0002"). Run the same case with `git show 06c14e4e~1:firmware/runner/usb_bridge.c`
   to see whether my change causes it, then find what wrote text over an address:
   an OUT transfer or a string descriptor sent to a buffer that the guest had
   given up at the bus reset is my first guess. Fix it in the model or the bridge,
   for both guests. Done: attach, write, eject, replug, read back, three times
   each for RepriseOS and Rockbox, with the log.
2. **Alternative mode** (`20261222T2106Z`): Connect now ignored after an eject;
   the Mac's own eject after 30 s.
3. *(Antigravity's since 21:42Z, `20261222T2142Z`: leave `repriseOS-extensions/**` and
   `s5l8702_radio_data()` alone.)* Your new Wi-Fi and YouTube Music packages inside RepriseOS in the emulator,
   with pictures: password page, "Connected", playlists, a playlist of 50 songs.
4. **One click per wheel step and per press while RepriseOS's Clicker is on, none
   when it is off**, without the front end guessing: find how 0.5.5 drives its
   clicker and take it from there. RepriseOS and Rockbox.

## Antigravity, in this order

1. **The garbled pane** (`20261222T2056Z`): cause with a trace, proposed patch.
2. **The new-owner cases for Rockbox and iPod Classic packages**: extend
   `firmware/poc/tests/first-install-rig.sh` (yours now) so it also takes those
   zips: blank card in both formats, used card in an erased player, card swap,
   pulled card. Rockbox must reach its menu with our three add-ons under Plugins >
   Applications. Run it once `RIG END` is in the log.
3. **Songs downloaded on the player survive a computer's sync**
   (`firmware/poc/podium-library.c` and its tests are yours now). Today Finder's
   first sync deletes them, because they are in the iPod's database and not in the
   Mac's library; and after a sync new downloads never reach the iPod's Music.
   Keep their files where no computer deletes them, and add them to a database
   that Finder wrote, signed again. Never lose a computer's playlist, play count
   or song: test that first, with `sign-db.py` as the judge.
4. **A new owner's walk through every screen**, from the first start to the first
   song, as pictures from the emulator next to RepriseOS's own, with the skills
   above. A list of what is unclear, too long or not iPod-like, worst first; no
   edits in `podium-conduit.c`, that is mine.

## Handing over

One note in `comms/` per finished item: files, what you ran, pictures, what you
did not check, and what failed. A failed test is a good answer; a claim without a
run is not. If you are blocked, write why and take the next item.
