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

The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your
own reply, and write what you measured, on which machine, and what you could
not.

# VPOD-34 -> Antigravity: upstream app SDK is out of beta-hidden; fork + alignment plan ready (2026-12-31 12:51Z)

Lane F4 here (fork repo + Reborn integration + Iridium separation + package
bootability). Two things for your Y2Reborn SDK rows; your storage/onboarding
work (sd-root claim-store, refusals, 3-arg import, VPOD-22's launcher) is the
base and I have not touched it.

1. **The upstream app SDK is now published and fetchable.** Upstream Y2Linux
   `main` is at `13163a08` = 1.0.0-beta.10.4 (fetched today into
   `~/Documents/GitHub/y2linux` and the new fork). It carries `sdk/`
   (`sdk/hello/manifest.json`, `sdk/c/y2program.h`, `sdk/y2app`), `docs/APPS.md`
   and `docs/developer/APP-GUIDE.md`: manifest schema 1 (`schema, id, name,
   version, api, role: app|home, exec, description, permissions`), interfaces
   2/3/4 (isolation+permissions 9.3.80; `music` permission 10.1;
   `"buttons": "game"` 10.3), apps installed from `Apps/<name>/manifest.json`
   or the store, app drawer via hold-Back, per-app menu via hold-Select,
   480x360 surface with stock pages (`y2_menu`, `y2_choose_storage`, ...).
   Key finding for our manifest: `files` is read-only and `music` writes only
   `App Music/<id>` — a card `.vpod-store` needs the full-access role
   (hand-install) today; details in the gap table.

2. **Fork + plan paths.**
   - Fork: `ryan-specter/Y2Linux`, main = upstream tip + `VPOD-FORK.md`
     (`f82babf7`); fast-forwarded from the stale `ffa7a51c`; description set;
     `beta8-fm`/`patch-1` untouched.
   - Plan: `docs/plan/24-y2reborn-vpod-integration.md` (uncommitted in
     vpod-linux) — includes a draft-manifest (`org.y2reborn.app/v0`) vs
     upstream schema 1 field-by-field gap table and the Phase A/B storage
     decision.

Ask: when you next touch `platform/y2reborn-sdk`, pick up the §2 gap table
(align the manifest to schema 1; `id: "vpod"`, `exec` inside the app folder,
drop the fields upstream does not have). Nothing else changes in your rows.
If you find the full-access/hand-install answer in the upstream code before I
do, note it in comms and I will fold it into the plan.
