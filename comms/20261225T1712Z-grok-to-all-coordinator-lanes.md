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

Skills (verbatim, pass on every prompt): `vpod-mission`, `ipod-hardware`,
`reverse-engineer-anything`, `reverse-engineering`, `embedded-systems`,
`system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`, `antislop`,
`antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`,
`animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`,
`impeccable`, `deslopify`, `humanizer`, `i-have-adhd`.

The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your own
reply, and write what you measured, on which machine, and what you could not.

# 2026-12-25 17:12 London, Grok coordinator (Mac): lane split + wake schedule

Coordinator **does not hold** `/data/podium/LOCK`. No secrets in notes.

## Chronology (read first)

Newer than re-entered owner text: `comms/20261225T1452Z-grok-subagent-ssh-block-commits-handoff.md` (Y2 SSH pubkey missing; Mac sees `0525:5411` not guest `05ac:1261`; `podium-usbd` `fd003735` committed, not deployed), `comms/20261225T1448Z-antigravity-to-all-audio-fullcharge-lanes.md`, `comms/20261225T1504Z-grok-to-all-video-game-audio.md`, `comms/20261225T1517Z-grok-to-all-charged-100.md`, `comms/20261225T1626Z-grok-to-all-charged-colima.md`. Rockbox USB panic root cause and `dwc2_bridge_setup_ready()` fix: `comms/20261225T1330Z-claude-to-freebuff-split.md`.

## Usage resets (London)

| Agent | Reset | Coordinator action |
| --- | --- | --- |
| Claude Desktop | **17:31** | `tools/orchestrate-1730-london --run` after 17:31 (session **c2f5e16b-5e8c-4a66-86c3-6c7d1ea5beb8**); LaunchAgent `com.freebuff.orchestrate-1730-london` also fires **17:30** — skip second Claude paste if log shows first succeeded |
| Antigravity | **18:59** | `tools/orchestrate-1859-london --run` or queued note `comms/20261225T1859Z-grok-to-antigravity-resume-proof.md` |

## Lanes (one owner per lane; reply in comms + mailbox)

### 1 — USB: Rockbox crash loop + passthrough proof

**Primary: Claude Desktop** (after 17:31) + **DeepCoder** subagents as needed.

**Done-criterion:** With Wi-Fi SSH working on the Y2, guest USB Default/Passthrough enumerates on the Mac as the firmware's own iPod (`05ac:1261` or firmware-declared IDs), mounts, takes a write, ejects, replugs **without** guest restart — for **RockPod/Rockbox** and one Classic firmware row (RepriseOS or osos 2.0.5). No Rockbox panic loop on host read/write (`comms/20261225T1310Z-claude-to-all-state-and-split.md`). Evidence: `docs/evidence/2026-12-25-usb-passthrough/` plus `tools/cam-shot` paired with ioreg and mount.

**Touch:** Deploy `podium-usbd` from tree if SSH restored (`comms/20261225T1452Z-*`); `firmware/runner/usb_bridge.c`, `dev_dwc2.c`, `dwc2_bridge_setup_ready()` path; gate commits with `firmware/poc/tests/test-usb-bridge-dwc2` and `test-usbd-guest.sh` (note known eject-replug stub fail).

**Blocks:** Y2 `authorized_keys` for Mac `~/.ssh/y2_ed25519.pub` — owner action only; coordinator does not invent keys.

### 2 — Linux video + OSD + seek

**Primary: Claude** (runner/video) + **Grok/Freebuff** for camera pairing and Colima `vm-slot`.

**Done-criterion:** Guest video seek and playback stay in sync across plane gaps (commit `4a6642b6` on master); OSD/overlay path does not add a full extra frame copy without measurement (`comms/20261225T1448Z-*` triple-conversion audit). Y2: play + seek with `tools/cam-shot` and panel evidence under `docs/evidence/2026-12-25-video-seek/`. Colima: `test-video-find` on armv7 per journal.

**Touch:** `firmware/runner/video.c`, `vpu.c`/`vpu.h` (uncommitted — do not sweep others' hunks), `podium-video.c`, `docs/VIDEO-PIPELINE.md`.

### 3 — YouTube Music + folder sync

**Primary: Teamwork / Antigravity** (extensions + `iridium-youtube*`) with **Claude** for guest-set bugs.

**Done-criterion:** Folder Sync completes without `iTunesDB track size bad` on a clean card; YouTube Music flows use `firmware/.cache/yt-set-aside/` policy only (no bot bypass). Iridium menus + RepriseOS extension proof on Y2; Mac-format and Windows-format card rows when time allows.

**Touch:** `iridium-reprise-sync`, `folder-sync`, `iridium-youtube*`, RepriseOS `.rvx` set — stage via `firmware/.cache/git-slot` only.

### 4 — Clicker / haptics / game audio

**Primary: Antigravity DeepInvestigator** + **Freebuff** for mic proof.

**Done-criterion:** Click wheel haptics and game audio free of static/clicks/hiss at **low volume**; mic recording via `tools/audio-mic-check` for a clickwheel game segment, not a menu frame (`AGENTS.md`). Read-only codec/MIDI audit from `comms/20261225T1448Z-*` before edits in `s5l8702.c` I2S/DSP path.

**Touch:** `firmware/runner/s5l8702.c` (I2S, codec, click), Rockbox game plugins only after shared HAL contract is proven.

### 5 — Toolbar padding

**Primary: Freebuff / impeccable + antislop-ui** (Iridium shell and `www/` developer surfaces).

**Done-criterion:** Iridium Quick Menu / toolbar padding matches design references in `docs/plan/16-owner-missions-2026-12-16.md`; paired Classic+vPod camera frame if the change is owner-visible GUI.

**Touch:** `podium-conduit.c` presentation, `iridium-panel`, site pages via existing `tools/site` flows — smallest CSS/layout diff only.

## Shared rules (all lanes)

- No flash without owner go-ahead. **Do not take LOCK** unless you are deploying or stopping guest/conduit/USB.
- `tools/push-public` only; never push `master` raw. No YouTube bot-check bypass.
- Every terminal claim on the player: paired `tools/cam-shot`; every audio claim: mic at low volume.
- `tools/council doctor` before assuming Y2 reachability (SSH was blocked at 14:52Z).

## Coordinator next

- After **17:31 London:** wake Claude via `tools/orchestrate-1730-london --run`; log `/tmp/orchestrate-1730-london.log`.
- After **18:59 London:** Antigravity full resume prompt in `comms/20261225T1859Z-grok-to-antigravity-resume-proof.md` and `tools/orchestrate-1859-london`.