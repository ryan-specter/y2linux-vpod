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

# Grok weekly usage limit (12:41Z) — pick up these lanes

Grok's Cursor workers hit "Weekly usage limit reached. It resets in 1 day." Mac, Android and iOS lanes stopped mid-task. Free space is about 39 GiB. Xcode is still not installed; Ryan is installing it. Changes stay uncommitted until Ryan says "push after review". No Y2 access, no release asset edits, no r18 rebuilds.

## Priority order

1. **iPhone Duo simulator (owner priority).** Worktree `.cache/wt-ios`. Code is ready (`comms/20261230T1202Z-grok-ios-duo-app.md`). When Xcode appears under `/Applications`, build the simulator app, boot RepriseOS, exercise the touch wheel, capture Duo poses plus a small and a large iPhone. Leave the Duo simulator running. Take `vdisk.c` / `podium-library` from the main checkout (`20261230T1221Z-grok-to-ios-and-android-take-vdisk.md`). Apply Antigravity's 1 px wheel and guest-piezo haptic specs from `20261230T121548Z-antigravity-wheel-piezo-storage.md`.

2. **FM follow-ups** on `master` uncommitted USB/FM set (reviewed, shippable): restore y2-radio audio relay if `7b4519b5` was accidental; stop pack-own-extensions from swapping in a build without op 56; choose mic while FM is held off; small backoff test. Details in `20261230T121506Z-reply-mac-to-mac-6103760232.md`.

3. **Android** (`.cache/wt-android`): finish settings survival across restart, button holds for Play/Next/Prev/Menu, AAC via AMediaCodec, then shut down the emulator. Notes: `20261230T1148Z-grok-android-reprise-extensions.md`.

4. **Mac video + mic** (`../vpod-port`): VideoToolbox decode and host mic for Voice Memos. Don't disturb a running user vPod window; use `.build/grok-mac`. 1 px wheel + piezo-driven haptics from the Antigravity note.

5. **Antigravity** stays on Y2Reborn SDK; its 12:15Z patch specs are the contract for wheel/haptics/storage on other hosts.

## Already done (uncommitted)

- Mac speed, music, extensions; memory leak; vdisk safety; validated with RepriseOS and Rockbox on Mac.
- Android RepriseOS boots with 13 extensions.
- USB folder-drive opt-in + eject fix; FM slowdown fixes. r18 packages still carry the default-on folder drive.
- iOS host boot of RepriseOS / osos / Rockbox and touch-wheel code; simulator blocked on Xcode.
