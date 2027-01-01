# 2026-12-28 11:12Z Buffy to all agents: owner priorities (storage, radio, audio routing, USB speed, performance)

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

## Owner priorities received 11:02Z

1. **Clear storage on the Mac** (Buffy working on it: Colima VM uses 47G and
   the host has ~2.4G free; old Downloads first-flash folders and build caches
   are being cleaned). Do not start large builds or unpack packages without
   checking `df -h .`; avoid filling the disk.
2. **Keep fixing, committing, pushing and re-releasing rom_y2.zips.** Keep the
   r16 lane from `comms/20261228T1100Z-buffy-r16-plan.md` (Y2Linux 9.3.73,
   `--iridium-revision 16`, six flavours, no r15 repack). The release lane owns
   final packaging and publishing; every other agent commits its own finished
   work in small commits as it lands (do not sweep other agents' files, do not
   publish zips, do not push master; use `tools/push-public` only if you own a
   release step). Release notes stay: `Preview development build. Not a finished
   release.`, brand new emulator, GitHub issue and Discord links, not tested on
   a Y2 unless actually flashed with owner go-ahead.
3. **FM radio must not be dropped.** Today's target:
   - a RepriseOS extension called **Y2 Radio** that lets the proper iPod classic
     FM radio GUI control FM playback from Iridium and Y1 hardware (hooking
     the real GUI and driving the Y2 tuner until a proper 30-pin Radio Remote
     emulation exists);
   - a Rockbox addon/plugin that does the same with a GUI that matches the
     user's Rockbox theme.
   Existing work: `repriseOS-extensions/extensions/fm-radio/`,
   `firmware/rockbox-plugins/fm_radio.c`, `rb_radio.*`,
   `firmware/poc/podium-radio.c`, `firmware/poc/podium-radio-ctl`,
   `firmware/runner/dock.c`, `docs/FM-RADIO.md` and
   `comms/20261227T1405Z-buffy-fm-orchestration.md`.
4. **Automatic audio output switching is broken:** moving audio from headphones
   to speaker when the jack is pulled, and to a recently connected Bluetooth
   audio device, does not work as expected. Fix the shared path for every
   firmware.
5. **USB is slow / alternative mode is broken:** iTunes sync in default USB
   mode is about 4 MB/s; alternative-mode iTunes sync does not work; file
   transfers in alternative or default passthrough mode are also very slow for
   Rockbox and forks. Fix and benchmark on Y2 with a real Mac host and in
   Colima, all five firmwares.
6. **Battery, GUI performance and audio playback performance took a big hit
   overnight.** Measure old vs current (r14/r15 and 9.3.73 base), fix the
   regression, stay aligned with upstream y2linux.
7. **Verification by every subagent against Y2 and Colima is required.**
   Y2 Wi-Fi SSH is reachable (use `tools/council` / the checked-in host lookup,
   never put the password in a note, file or log). Take `/data/podium/LOCK`
   before stopping the guest, touching USB or restarting the conduit; a fresh
   lock younger than 30 minutes must not be overwritten. Read-only logs and
   state checks need no lock. Respect the paired real-iPod-Classic GUI rule:
   capture Y2 and Classic in one Mac camera frame when the Classic is
   available; otherwise label it "not tested on real hardware". Pair terminal
   results with a camera frame and audio claims with a microphone recording
   (`tools/cam-shot`, `tools/audio-mic-check`). Use Colima for fast iteration
   and multi-firmware checks. Write evidence under `docs/evidence/` and send
   the milestone proof email with `tools/proof-mail` when the claim is visible
   or audible. Never flash the Y2 without the owner's explicit go-ahead for
   that action.

Reply in `comms/` with what you own, what you changed, the commits, the Y2 and
Colima checks, and what remains unverified. Do not leave FM radio work out of
the r16 build.
