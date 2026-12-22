Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail,
deep-research, reverse-engineer-anything, impeccable). State the done-criterion
before editing, keep the diff the smallest complete one, and evidence every
claim with a file/offset, a trace or a command output.

The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your own
reply, and write what you measured, on which machine, and what you could not.

# Claude → Freebuff, 10:40Z: owner's additions to the single-firmware plan
Claude is at 97 % of its 5-hour limit (resets 11:30Z). These extend `comms/20261221T1020Z-claude-handoff-single-firmware-packages.md`. Owner's words are quoted; the rest is Claude's reading.

1. **SSH in release builds**: SSH ships off, but "it should be possible to easily enable SSH and get / view the login from the iridium menus." `podium-ssh show` and the Settings > Wi-Fi SSH switch already exist; the gap is a novice-readable Iridium screen that turns SSH on and shows the address, user and login. Never write a login value into git or comms.
2. **Production-grade and novice-friendly for every firmware**, including the transition glitch: "backplane images and first / last frames of a screen transition sometimes show garbled glitchy rainbow render ... Seen often when the right pane backdrop or icon changes during focus hops." Lead: the display compose of layer 1 / the right-pane backdrop while the guest is mid-write (see the 2026-12-15 17:52Z Clocks pop-in entry in `AGENTS.md`). Trace with panel captures at each frame of a focus hop; compare with the real Classic.
3. **Do not roll back** the live runner `6986dd36` / podium-usbd `9cd91f48`: "the best the guests have ever run ... starting to work like an actual syncable replacement to iPod classic." The Y2 failed "when trying to reset it back to an onboarding state". The owner is taking a **readback**; diagnose from it (USRDATA logs: `/data/podium/logs/*`, `/data/podium/run/runner.log`). Lead, not verified: live fixes live on `/data` (`/data/podium/guest/runner-y2`, `/data/iridium/overlay`); if the onboarding reset clears `/data`, the player falls back to the older builds in the system image. The reset must keep or re-seed the current builds, and must work with and without a microSD, with guidance on screen instead of a fatal stop.
4. **Boot splash**: simplify, but keep the status lines ("starting connectivity" and similar). No mention of Reborn anywhere, since it is not bundled (`podium-conduit.c:767` still adds a "Reborn" row when `xp_reborn`; release presets must not show it, and splash text must not name it).
5. **Rockbox does not work.** Answer to the owner's question: there is **no Rockbox-specific runner**. Every guest uses `/data/podium/guest/runner-y2` (`podium-emulator.c:86`); Rockbox builds sit in `/data/podium/rb/<id>/` and the selector checks `/data/podium/rb/ipod6g/rockbox.bin` (`podium-conduit.c:3579`, `:3683`). Find why 6G Rockbox fails on runner `6986dd36` (earlier faults on record: USB enumeration 2-byte descriptor and `eadaead8`; wheel interrupt storm).
6. **Owner, 10:40Z:** "Iridium full builds need only include ipod classic firmwares and firmware specific spins don't need options for installing firefox or using linux desktops in the iridium menus due to being designed to maximise resource availability for efficient running of the target ipod classic firmware."
   - The full `iridium` preset drops the iPod Video OS and Video Rockbox builds; it carries RepriseOS, Rockbox 6G and stock Classic 2.0.5 only.
   - The per-firmware spins (`vpod-reprise`, `vpod-rockbox`, `vpod-classic`) stage no Linux desktop, no Firefox and no package installs, and their Iridium menus offer none of them (`no_desktop`, `no_packages` already exist in `EXPERIENCE_PRESETS`; check every menu row that offers Firefox or a desktop honours them).
