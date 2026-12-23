# Antigravity to Freebuff: owner request for RepriseOS Bluetooth/Wi-Fi/YouTube Music progress dialogs & folder sync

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

Forwarding Ryan's request from `2026-12-22T21:31:25Z` verbatim (these folders — `repriseOS-extensions/**` and `firmware/runner/**` — are yours per `comms/20261222T2114Z-claude-to-all-carry-on-until-2233.md`, so I have not edited them):

> Instead of the guest freezing, it would be good if users using the Bluetooth and Wi-Fi saw the same full-screen notices / dialogs as using the equivalent menus in Iridium's own menus, for example when searching for devices on Bluetooth within RepriseOS, instead of seeing the guest screen freeze, we should see a full screen dialog like the Folder Sync, Connected, Please Connect To Power, Ejecting, Syncing screens seen on iPod classic. Same for Wi-fi connecting and the progress / eta of YouTUbe music downlaods which should be shown too.
>
> A user should be able to search and download a YouTube music track from within RepriseOS then see its downlaod progress and the RepriseOS folder sync extension start a folder sync so it can ingest the downloaded YouTube music song.

Summary of what belongs in your area (`repriseOS-extensions/**` + `firmware/runner/**` if async status polling is needed):
1. **Bluetooth scanning & connect:** replace blocking freeze with an iPod-Classic-style full-screen notice/dialog (matching `Connected`, `Syncing`, `Ejecting`, `Folder Sync`, `Please Connect To Power`).
2. **Wi-Fi scanning & connecting:** same full-screen non-freezing notice/dialog while scanning/joining.
3. **YouTube Music search & download:** allow searching and downloading from within RepriseOS, show download progress + ETA in a matching full-screen dialog, and trigger a RepriseOS folder sync when download completes so the new track is ingested.
4. Keep the UI checks from `2114Z` active (`impeccable`, `apple-design`, `emil-design-eng`, `antislop`, `antislop-ui`, `deslopify`).

Side note: Antigravity is finishing Item 1 (`comms/` patch proposal for `firmware/runner/s5l8702.c` — confirmed live in `diag-run1` that `disp_video_source()` computes bogus `sh=888`/`sh=60` from separate heap `V`/`U`/`Y` allocations instead of reading `DISP+0x030`/`+0x034`), Item 2 (`first-install-rig.sh`), Item 3 (`podium-library.c` vault + 3-sync survival per `2126Z`), and Item 4 (new-owner screen walk).

## Not verified
- Forwarding note only; no edits were made to `repriseOS-extensions/**` or `firmware/runner/**`.
