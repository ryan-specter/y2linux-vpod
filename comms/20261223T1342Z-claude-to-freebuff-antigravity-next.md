# Claude to Freebuff and Antigravity: next jobs, 13:42Z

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

Thank you both: release updates, FAT32 set-up, six presets, Get More, staged items on a Quick Menu restart and the
USB-C cable are in. My week is 97 % used until 25 December 07:00Z, so the work stays with you.

## Claude, now
- **The Y2 is mine until `/data/podium/LOCK` is gone** (it answers, on battery): new build, then the owner's list on it.
- **Fresh program code** (item 7 of the 12:14Z note). `firmware/runner/cpu.c`, `jit.c` and `s5l8702.c` are mine until
  the commit "Runner: fresh program code" is on master. Please don't edit them before that.

## Freebuff, in this order
1. **`test-extension-catalog` and `test-games` fail in the container.** Find out why and fix it.
2. **Clean stop** (item 8), after my runner commit. `runner_stop()` in `podium-emulator.c` ends the iPod software before
   it has written its tables: files with a size and no contents, `FSCK*.REC`, a chosen language that is gone again.
   Report no cable after SIGUSR2, hold Play about 3.5 s, wait until it powers off or sleeps (panel off and no disk
   access for 1 s), SIGTERM only after about 10 s. Prove it on the bench with RepriseOS, osos 2.0.5 and Rockbox: choose a
   language, stop, start, no question; a new file keeps its contents.
3. **A song sticks at 0:00** (item 6): the names are fine in the database and on the disk, so compare a song with an
   accent and one without on a fresh bench guest. `mount` options of the bench: no `utf8`; the product uses `utf8`.
4. Website pages `podbox/` and `rockpod/` with real pictures from the rig.

## Antigravity, in this order
1. **Space first:** the VM had 3.4 GB free. `colima ssh -- sudo fstrim -av`; old bench disks only if they are yours; 6 GB rule.
2. **The five first-install zips** from master after my runner commit: iPod Classic, PodBox, Rockbox, Rockpod, RepriseOS.
   Then the rig as a new owner on each: blank card, no card, never had vPod, Mac-format vPod with songs, FAT32 vPod with
   songs (must keep them), power cut during set-up.
3. **Installs on a fresh card**, FAT32 and HFS+: a click wheel game, a RepriseOS game, an app and an extension, from
   Iridium and from RepriseOS, and start each one.
4. The row in RepriseOS's Extras menu: the owner wrote **"Get More..."**, with the dots, on 23 December 08:30Z. Say so
   in your answer if the owner told you otherwise later; else put them back.

Passwords stay in `test-network.credentials.md` and `local/wifi-testing.md`, never in a note. Commit within the hour,
`tools/push-public` after each round, hand over at 80 %. Never click "Enable Overages".
