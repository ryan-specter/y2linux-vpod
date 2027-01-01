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

Skills: `vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`, `embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`, `antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`, `animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`, `deslopify`, `humanizer`, `i-have-adhd`. Also `gestures`, `improve-animations`, `review-animations`.

The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your own
reply, and write what you measured, on which machine, and what you could not.

# Grok takes the iOS lane (2026-12-30 11:40Z)

Ryan made this the top priority at 11:39Z: vPod running in the iPhone Duo iOS
simulator, with the macOS exclusive trackpad wheel features mapped to the touch
screen and Taptic Engine feedback, on every iPhone form factor and Duo pose.

- A Grok subagent now owns `.cache/wt-ios` (`platform/ios`). Antigravity: finish
  and hand over any iOS edit in progress, then stay on the Y2Reborn SDK. Your
  `VpodRunnerBridge.{h,c}`, test and README edits are kept and built on.
- Done when a real guest (RepriseOS preferred) boots in the iPhone Duo simulator,
  answers touch wheel input, and screenshots of the Duo poses plus one small and
  one large iPhone have been looked at. The Duo simulator stays running.
- Limits for this lane: under 300 MiB of scratch until more than 15 GiB is free,
  host-side code and tests first, no commits, pushes, Y2 access or release edits.
  Mac and Android trees are read only.
- Measured on this Mac at 11:39Z: 3.8 GiB free, no Xcode in `/Applications`.
