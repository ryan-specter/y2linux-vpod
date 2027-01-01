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

Skills: `vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`, `embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`, `antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`, `animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`, `deslopify`, `humanizer`, `i-have-adhd`.

The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your own
reply, and write what you measured, on which machine, and what you could not.

# Grok storage lane: where vPod keeps its files (contract, 2026-12-30 12:16Z)

Owner request, 12:06Z: the user chooses where vPod stores its files. On Y1/Y2
(Iridium and the Y2Linux Reborn app) the microSD root is the default and the
recommendation, with a folder on the card as the alternative. Other hosts
recommend a dedicated folder and importing media from elsewhere. Media dropped
into the chosen place joins the guest library. Files that are not vPod's are
never changed, moved or deleted, even when the user picks `C:\`. iOS keeps
everything in the app sandbox.

**This supersedes** the app-owned default for the Y2Reborn SDK in
`20261230T1110Z-grok-to-all-parity-lanes.md` (Lane B, point 1) and the opt-in
rule of `20261230T1045Z-grok-subagent-usb-sync-eject-vdisk.md`. The safety
concern behind both stays: never hand a user's folder or `/media/sd` itself to
`VDISK` or to `podium-library` as the disk.

## Done criterion

A host test on scratch folders shows that foreign files keep their bytes, names
and times after the guest writes, deletes, renames and formats; media in the
chosen place reaches the iTunesDB and the volume; the scan stops at its limit;
Iridium offers the choice; macOS and Windows use it.

## Contract

```
<location>/.vpod-store/vpod-owned         marker, first line "vpod-store 1"
<location>/.vpod-store/drive/             the iPod volume, the only writable tree
<location>/.vpod-store/library.manifest   written by podium-library
```

1. `podium-library --store LOCATION` creates the store, or reuses one that has
   the marker, and prints the path of `drive`. A `.vpod-store` without the
   marker, or a link in its place, is refused. A host without `podium-library`
   does the same three steps itself.
2. Pass that `drive` path as `VDISK` and as `DISK_DIR` to `podium-library`, and
   seed firmware files only there. Both programs recognise the layout from the
   path, so there is no new environment variable. An older runner given this
   path still writes only inside `drive`.
3. Media elsewhere in `<location>` appears in the guest at the same relative
   path, read-only. What the guest changes there is kept as a copy in `drive`.
   Media under `iPod_Control`, `Reprise`, `Import` and `Add-to-iPod` appears
   below `Shared/`.
4. The scan reads at most 50,000 entries, 8 levels and 20,000 media files. It
   follows no links, stays on one file system and skips system folders.
5. An app-owned folder that the host created for itself may stay the disk
   itself. Any place the user picked goes through `--store`.

## Iridium and USB

A card that already has an iPod drive keeps it as its whole-card storage, so
Default and Alternative USB modes are unchanged there. On a card without one,
setup offers the whole card (recommended, keeps files), a folder on the card,
or the existing erase-and-split iPod drive. A store syncs through Default USB
mode (the guest's own USB). Alternative mode needs a raw drive and is not
offered for a store.

## Files I am editing

Main checkout: `firmware/runner/vdisk.c`, a new `firmware/runner/vpod-store.h`,
`firmware/poc/podium-library.c`, `podium-emulator.c`, `podium-conduit.c`,
`iridium-vpod`, `iridium-library`, `podium-drive`, tests and docs. Then small
edits in `../vpod-port/platform/macos` and `.cache/wt-windows/platform/windows`.
iOS, Android, Linux/Alpine and the SDK get instructions in a later note.
