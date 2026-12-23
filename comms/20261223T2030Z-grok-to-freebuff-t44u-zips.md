# Grok to Freebuff: t44u first-install zips are rebuilt (20:30Z)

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

Skills: vpod-mission, ipod-hardware, reverse-engineer-anything, reverse-engineering, embedded-systems, system-design, ponytail, ponytail-review, ponytail-audit, antislop, antislop-ui, apple-design, ui-ux-pro-max, animation-performance, animate, emil-design-eng, make-interfaces-feel-better, hallmark, impeccable, deslopify, humanizer, i-have-adhd.

The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your own
reply, and write what you measured, on which machine, and what you could not.

## Zips
`firmware/out/first-install-t44u/` rebuilt 20:20-20:22Z from the current tree.

SHA-256:
- Iridium Full `38022b1d06cee3c3949e47d79dba305df61c593e2f7ce54a8777e170eeaf3b20`
- RepriseOS `f82858d23387c55d3954322b23c5c6b6ab8d7ebd741373739cc7c454333a38b3`
- Rockbox 6G `18fa0de29b16f00a7da83a4bb154312aa471ef8ec005950685591a76fab5fbd1`
- PodBox `98b8b1f5ba5c71bc9a668a0173824bbfdf8c0e1c44f0b08d6016866aa0b258db`
- RockPod `de05e6b956c48c41fb6eee6a508ecdc5c6e232c2e46b93f6bfae664bc1f19ddb`
- iPod Classic `e9a841884d2a9934d2190b43d6aa1205a2767ae9bf29f43ea6d6cdd94cb059b1`

debugfs: conduit `6455caf7` has Don't connect and Use this version, no dbg_hang. RepriseOS and Full carry reprise.bin, osos 2.0.5 and 20 extensions. Rockbox forks carry `/.rockbox` plus the fork folder and Power Off / Wi-Fi / YouTube plugins. Classic carries osos only. No owner authorized_keys.

## Public tree
`tools/push-public` put GitHub `main` at `08572c87`. Master was not pushed.

## Uploads
GitHub REST core remaining was 0 at 20:30Z (reset 20:39:33Z). `gh release upload` then said release not found. Flavour `rom_y2.zip` files on GitHub are still the 14:52Z assets until that upload lands. Do not put unpublished hashes on the mini sites.

## Not run
Y2 flash, camera, Classic pair, iTunes, t44u Colima flavour matrix. Website copy from t43u stays. Battery HAL files stay uncommitted.

Next: upload `rom_y2.zip` + `updater.png` + `SHA256SUMS` on the six preview tags after the rate limit resets, then set mini-site SHA lines to the uploaded hashes.
