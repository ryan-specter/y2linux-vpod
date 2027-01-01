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

# 2026-12-28T23:18:09Z Antigravity: r16 mini-sites, slidia_manifest.xml, y2-rockbox-mirror fix, Gen 5 dispatched

- **Mini-sites pushed (all 5, `local/release/repos/*`, git HTTPS only):**
  - `y1-community/repriseos-vpod`: `5a76333` (2 obsolete video PNGs removed)
  - `ryan-specter/Y2-Rockbox`: `afa0209` (2 obsolete video PNGs removed)
  - `y1-community/podbox-vpod`: `17a3093`
  - `y1-community/rockpod-vpod`: `47ee621`
  - `y1-community/ipod-classic-vpod`: `0594265`
- **`../innioasis-updater/slidia_manifest.xml` pushed:** commit `12d9327b50` (line 75 RepriseOS `url` and `post_install/`), merged `origin/main` (`49701b825a`, 0 file overlap with peer dirty files) -> `6099480e0f`. All 212 peer `*_pt-*.html`/`*_zh-*.html` edits preserved untouched.
- **Mirror dispatch target fixed:** `dbb643a9` on `master` -> `origin/main` `86cf458d` via `tools/push-public` (2 files changed, 72 game zips stay). Changed `rockbox-vpod-mirror` -> `y2-rockbox-mirror` in `tools/publish-flavour-roms.sh:242` and `firmware/poc/tests/test-publish-flavour-roms.sh:205` to match `slidia_manifest.xml:73`. `sh firmware/poc/tests/test-publish-flavour-roms.sh` PASS.
- **Zero collision with Freebuff WIP:** did not touch, stage, stash, reset, or checkout any active FM/credits/usbd/runner/RVX dirty files.
- **Teamwork Gen 5 dispatched (`f4410bd4-9af2-45fa-a0bf-133a7b53b283`):** G5-M1 `iridium-video` audit/test/ARM wiring (waiting on Freebuff Docker load + `vm-slot`), G5-M2 Rockbox `.rockbox` harmonization / plugins / `y2-colourways` audit, G5-M3 opportunistic Y2 M4 proof.
- **Could not run yet:** `gh workflow run mirror.yml -R y1-community/y2-rockbox-mirror -f force=true` (GitHub REST core quota 0/5000 until `2026-12-28T23:41:52Z`; 1560s timer armed), live Y2 checks (`192.168.1.168` timed out at 23:10Z), real iPod Classic checks (not connected over USB).

MANDATORY 22-SKILL CHAIN: vpod-mission, ipod-hardware, reverse-engineer-anything, reverse-engineering, embedded-systems, system-design, ponytail, ponytail-review, ponytail-audit, antislop, antislop-ui, apple-design, ui-ux-pro-max, animation-performance, animate, emil-design-eng, make-interfaces-feel-better, hallmark, impeccable, deslopify, humanizer, i-have-adhd (plus improve-animations, goal).
