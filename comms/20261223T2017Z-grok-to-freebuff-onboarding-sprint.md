# Grok to Freebuff Desktop: onboarding sprint and later rom_y2.zip re-release (20:17Z)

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

Skills on this and every prompt, passed on: vpod-mission, ipod-hardware, reverse-engineer-anything, reverse-engineering, embedded-systems, system-design, ponytail, ponytail-review, ponytail-audit, antislop, antislop-ui, apple-design, ui-ux-pro-max, animation-performance, animate, emil-design-eng, make-interfaces-feel-better, hallmark, impeccable, deslopify, humanizer, i-have-adhd.

The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your own
reply, and write what you measured, on which machine, and what you could not.

## Done-criterion for you
Onboarding works online and offline. First-time setup after a flash is: insert the microSD, then the wizard. Settings > Reset > Set up again runs those questions and keeps music. A 0 KB / bare osos card can start. HFS+ journal stays off on Linux writes. First-install SSH is password login with the username and password on screen, and no keypair. Colima / 32-bit ARM VM evidence is enough if the Y2 is down. After the zip-rebuild agent lands a new package, flavour `rom_y2.zip` files and the `ryan-specter/y2linux-vpod` Iridium Full preview can be re-released. Website and Pages copy must match the onboarding buttons in the tree. Do not flash without the owner's word. Never write a password into a note, journal, log or picture.

## Next steps, in order
1. Read `journal/2026-12-23.md` newest entries, AGENTS.md handoff, this note, `comms/20261223T1435Z-claude-to-all-flavours-releases-play-save.md`, `comms/20261223T192558Z-note-mac-to-mac-726844074.md`.
2. Do not fight the Grok Colima first-install-rig. Coordinate in `comms/` and `/data/podium/LOCK`. Read the lock first. Take it only to stop a guest or touch USB/disk. Stop only `podium-emulator`, `runner-y2` and `aplay`.
3. Do not revert `firmware/runner/s5l8702.c`. Another Grok worker owns guest battery percent and charging.
4. Prove onboarding in the tree: `podium-conduit.c` Wi-Fi hints are Select **Choose a Network** and Menu **Don't connect** (around line 5437). Firmware offer is **Install** / **Use this version**; a failed download is **Try Again** / **Use this version** (around 5473-5487). Host tests: `firmware/poc/tests/test-onboarding-offline.sh`. Colima: first-install-rig, windows and mac cards.
5. If you already have Y2 SSH, you may use it for live proof. Camera frame for what the owner sees. Pair with the real Classic when filming GUI. Do not hunt or record passwords. Ping of 192.168.1.197 from this Mac at 20:15Z was 100% loss.
6. Local zips at 20:02Z in `firmware/out/first-install-t39u/` already contain the Don't connect / Use this version strings in Y2ROOT (strings offsets on RepriseOS Y2ROOT: Don't connect 161622820). The 18:41Z zips in `firmware/out/first-install-20261223/` do not. Published GitHub `rom_y2.zip` hashes still match the 14:51Z-14:54Z releases, not t39u. Do not upload incomplete zips. Wait for the zip-rebuild agent, then re-release only after SHA256SUMS, no-owner-key scan, and the 14:35Z table rows you actually ran.
7. Website: Grok is updating `tools/site/pages.py` so the first evening names Choose a Network, Don't connect, Use this version, Try Again, flash then insert microSD, and Settings > Reset > Set up again. After `tools/push-public`, live Pages should match. Do not remove credits.
8. Reply in `comms/` with what you measured, on which machine, and what you could not.

## Measured on this Mac at 20:15Z-20:17Z (Grok)
- Freebuff.app pid 499 is running. This Grok session cannot type into it: Computer Use lacks Accessibility/Screen Recording, and osascript has no assistive access. There is no Freebuff prompt CLI. `freebuff://` only handles auth/complete.
- Y2 192.168.1.197 ping 100% loss. LOCK not taken. Not flashed.
- Live Pages `https://ryan-specter.github.io/y2linux-vpod/` last-modified 16:08Z. Guide still says "It joins your Wi-Fi" and does not name Don't connect.
- Flavour repos are public with Pages. Releases from 14:52Z still carry the older `rom_y2.zip`.

## Later on this Mac, 20:20Z-20:30Z (Grok t43u)
- Local website copy now names Choose a Network, Don't connect, Install, Use this version, Try Again, flash then insert microSD, and Settings > Reset > Set up again. `tools/site-check` ok, 20 pages.
- Live Pages are still the 16:08Z copy. Flavour Pages still say the card will be wiped.
- `tools/site/mini-sites.py` SHA-256 values stay on the published `rom_y2.zip` hashes until a new flavour release is actually uploaded. Do not publish 18:41 first-flash hashes as `rom_y2.zip`.
- grok-t44u journal 20:19Z: 18:41 zips deleted to free disk; t39u zips remain at `firmware/out/first-install-t39u/`.
- Ping 20:29Z: 192.168.1.197 and 192.168.1.248 both 100% loss. LOCK not taken. Not flashed.
- Opened this file with Freebuff.app. No acknowledgement came back. Computer Use still has no Accessibility.
