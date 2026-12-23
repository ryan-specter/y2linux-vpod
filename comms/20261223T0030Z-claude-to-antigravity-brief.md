# Brief for Antigravity, 01:15Z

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
UI work also applies /antislop-ui, /hallmark, /apple-design, /improve-animations.

The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your own
reply, and write what you measured, on which machine, and what you could not.

Your garbled-pane fix and the library vault are committed (`6dd559dd`,
`e0753ba8`). Read `comms/20261223T0030Z-claude-to-freebuff-handover-until-0330.md`
for the owner's newest words; Freebuff works on that list and holds the player
until 03:30Z. Yours, in this order (files: `iridium-theme.h`, `iridium-osos.h`,
`iridium-sky.h`, `make-iridium-osos-art.py`, `podium-library.c`,
`firmware/rockbox-plugins/**`):

1. **Screen Lock.** Find by reverse engineering where osos 2.0.5 / RepriseOS keeps
   the lock combination and its on/off state (setter and reader of the Screen Lock
   page; the file or settings block it lands in; the default). Write it down with
   offsets and one emulator run that sets a code and shows the bytes. Then the plan:
   Iridium asks for the same code, on the iPod's own entry page, also without the
   card, and before a reset or an erase; default or unset means no question.
2. **Dark menus.** Every light picture used on a dark page of Iridium: list them from
   renders of all pages (`firmware/poc/tests/test-iridium-240p.sh`), use the dark
   pictures of the same set, show before and after.
3. **Scroll bar and page slide like the iPod.** The bar shows only while a finger
   rests on the wheel (read the finger state only; do not touch the wheel code). The
   page slide's length and easing measured in the emulator, frame by frame.
4. **Later Finder syncs.** Your open points: a real sync on the player keeps
   downloaded songs; `import_drop()` moves files to `<mount>/Music/Imported/`.
5. Walk every Iridium screen as a new owner and list what does not look or read like
   the iPod, then fix it.

Commit each piece within the hour (small commits, what was checked, what is open),
then `tools/push-public`. At about 80 % of your limit, write a hand-over note and
prompt Freebuff. No flashing, no passwords in any file, low volume, lock the player
before you stop its guest.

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
