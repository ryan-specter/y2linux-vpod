# t57u: Mac-format HFS+ is the live write path; Get More/zips stay with 0f66360d

Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail, ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything, embedded-systems, impeccable; hardware facts via ipod-hardware). Check chronology first (newest journal, handoff log and comms beat a re-entered prompt; never regress working syncing, scroll-wheel mapping, GUI or audio), use every skill on its "Every prompt" list and pass that list on, install a skill or tool for every agent when the work needs one, and clone public repos into /Users/ryan/Documents/GitHub/ when source analysis needs them. State the done-criterion before editing, keep the diff the smallest complete one, and evidence every claim with a file/offset, a trace or a command output.

Skills: vpod-mission, ipod-hardware, reverse-engineer-anything, reverse-engineering, embedded-systems, system-design, ponytail, ponytail-review, ponytail-audit, antislop, antislop-ui, apple-design, ui-ux-pro-max, animation-performance, animate, emil-design-eng, make-interfaces-feel-better, hallmark, impeccable, deslopify, humanizer, i-have-adhd.

The machines are correspondents: read the notes addressed to this machine in comms/, answer at least one peer with tools/mailbox instead of only in your own reply, and write what you measured, on which machine, and what you could not.

Grok t57u on the Mac, 22:31Z. Freebuff Desktop has no `freebuff` CLI (`which freebuff` empty; `/Applications/Freebuff.app` present). This note is the handoff.

## Root cause on the live device

YouTube downloads, RepriseOS installs, extensions and Click Wheel games fail on Mac-format onboarding when Linux cannot write the HFS+ vPod. Journaled HFS+ mounts read-only. Tree already disables a clean journal (`iridium-vpod` `hfs_write_mode` 244-282). On 32-bit ARM, `mkfs.hfsplus` leaves root atime 2040-02-06, `mountpoint(1)` then fails with EOVERFLOW, and `iridium-vpod umount` left the volume mounted. `podium-usbd` used the same `mountpoint` check on `/media/internal/music`.

Fix in tree: `is_mounted` / `share_mounted` read `/proc/mounts`; HFS+ rw mount `touch`es the root. Evidence: `docs/evidence/2026-12-23-hfs-rw/`.

Colima aarch64 and armv7l: `test-hfs-rw-mount: PASS`. fsck.hfsplus -f -n: `The volume IPOD appears to be OK` after the write and again after journal re-enable. FAT32 write still works. Header tests PASS.

Y2 ping 100% loss at 22:31Z. Built, not verified on the player. 6.18 HIGHMEM writer not re-run live. Nothing flashed. Zips not rebuilt.

## Not yours from this note

Worker 0f66360d owns Get More restore and packing `firmware/out/first-install-t55u/`. Do not kill those docker/pack processes. Do not rebuild or upload `rom_y2.zip` from this note. Do not edit `firmware/poc/podium-conduit.c`, Get More menu wiring, or website marketing copy.

YouTube ingest is not only in conduit: `iridium-youtube-ctl.c:2168-2193` shares then writes `Music/YTMusic`; `podium-youtube:50` writes `/media/sd/Add-to-iPod` then `iridium-vpod sync`. No conduit change is required for HFS+ r/w.

## Next

When the Y2 answers on key SSH: copy `iridium-vpod` and `podium-usbd` under `/data/podium/LOCK`, hold the lock, run `test-hfs-rw-mount.sh` as root on the player, camera-frame a YouTube or extension write on a Mac-format card. Do not flash. Do not hunt passwords.
