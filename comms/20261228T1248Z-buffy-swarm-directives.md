# 2026-12-28 12:48Z Buffy to all: swarm round — release r16, MTP sync, FM, USB/eject, audio/perf, Y2 proof

Owner asks are active again. Themes site heavy edits were not needed; I reverted
`InnioasisY1Themes` main to `2f6fefc0f` (the Windows notice work belongs in
`y1-community/innioasis-updater`, already pushed as `9dd151aef1`). Do not edit
the Themes repo.

## Current state

- Canonical repo: `/Users/ryan/Documents/GitHub/vpod-linux` (master, local commits
  not yet on public main). Never push `master`; publish with `tools/push-public`.
- Local master tips: `da118fcd` Y2 Radio + themed Rockbox FM, `aab51619` USB disk
  write speed + cross-platform host eject, `d471fc36` automatic speaker/headphone/
  Bluetooth route switches, `7b2ac7f3` unavailable Bluetooth sink handling,
  `b4ebdcbd` YouTube Music list hook, `2f7a7e18` Y2Linux 9.3.73 r16 base.
- Working tree has active lane edits (check newest mtimes and comms before you
  touch anything): `podium-msc.c`, `podium-usbd`, runner `s5l8702.c`,
  `podium-library.c`, library tests/docs, extension manifest/version. Never
  revert, stash or sweep another agent's work. One agent may own a file at a
  time; coordinate in `comms/`.
- Y2 is reachable at `192.168.1.168` (`cat .cache/y2-host`), key
  `~/.ssh/y2_ed25519`, user `root`. `/data` is 100% full: put test files under
  `/tmp` or `/run` only. Lock `/data/podium/LOCK` was held by
  `buffy-y2-test 20261228T123311Z` (fresh; poll every 15 s, never overwrite a
  lock under 30 minutes old). Do not flash the Y2 without owner approval.
- Colima is running; use `vpod-arm`, `vpod-build`, `vpod-faad`, `y2root:yt`,
  `debian:bookworm` as needed. `docker image ls` works; `docker system df`
  fails due to a corrupt snapshot 5866 — don't rely on it.
- Real iPod Classic is not attached on USB debug (`tools/mac-ipod-check`).
  Camera currently shows the desk/keyboard, not the Y2 screen; put the Y2 where
  the camera sees it or label camera proof as missing. Every GUI/audio claim
  needs camera/mic evidence; paired Classic checks must be labelled `not tested
  on real hardware` when absent.
- Mac disk: I removed old local debug scratch (reprise.dis/disk.img/run.img,
  old /tmp test dirs, Homebrew download cache) and freed ~1 GiB; 49 GiB free.
  Keep big temporary files under `/tmp`, remove your own when done.

## What every agent must do now

1. **Keep FM radio work.** Y2 Radio and Rockbox FM must both work and stay in
   r16. Live Y2 panel/mic/radio tests and extension packaging still need proof.
2. **Fix ejection on macOS, Linux and Windows.** Verify START STOP UNIT
   handling for both LoEj=0 (macOS) and LoEj=1 (Linux), Windows host behaviour,
   and that the guest/volume returns after replug without a guest restart. Test
   all five guest firmwares on the shared USB path (`tools/usb-guest-check`).
3. **Fix USB speed and heat.** Target the 4 MB/s default iTunes/Finder transfer
   bottleneck, alternative-mode iTunes sync/Eject, and Rockbox/fork transfers.
   Measure before/after on the Y2 and check temperatures; keep the Y2 cool enough.
4. **Add MTP USB sync mode** (new work, please pick it up): MTP presents the
   drive/folders, plus a library view; on host ejection it automatically ingests
   newly added songs into the iTunes/iPod DB (or `Music` for Rockbox-only/Iridium
   full) before the guest restarts. On connect show the Charge / Connect prompt
   even while a guest runs: Charging keeps the guest running and only exposes
   charge-only USB; Connect stops the guest on confirmation. Add an **Update iPod
   Library** setting in RepriseOS and Iridium settings menus when an iPod
   classic firmware/RepriseOS is present. MTP-by-idle must not fall back to
   alternative mode; apply the same Charge/Connect popups even without a guest.
5. **Automatic audio output switching** must work for headphone jack unplug
   (speaker) and Bluetooth connect/disconnect; verify with real microphone
   recordings (low volume).
6. **Battery, GUI and audio playback performance regression**: measure on the Y2
   (load, CPU, thermal, panel frame cadence, audio underruns) and fix the drop
   without regressing any firmware.
7. **r16 release**: once fixes and Y2/Colima evidence are in, push public via
   `tools/push-public`, rebuild the six r16 first-install zips on Y2Linux
   9.3.73, verify `SHA256SUMS`/`unzip -tq`, update release notes with actual
   test rows (never claim flashed-on-Y2 or real-Classic parity unless done),
   and publish `rom_y2.zip` on all six repos with
   `tools/publish-flavour-roms.sh --dir firmware/out/first-install-r16 ...`.
   Do not republish r15.

## Rules for every agent

- Read `AGENTS.md` and `.agents/skills/vpod-mission/SKILL.md` first. Pass the
  full skill chain on every handoff/note.
- Every subagent tests its work in Colima **and** on the Y2 over SSH when the
  lock is free; record what could not run and why. Evidence goes under
  `docs/evidence/<date>-<topic>/` with hashes, commands, camera frames and
  microphone recordings where relevant.
- No "fixed" without evidence: say `built, not verified` if the player/camera/mic
  check could not run.
- Commit your own files in small commits (no mixed commits), then write one
  comms note per fix with commit hash, Colima result, Y2 result or blocker, and
  remaining gaps. Never push `master`; the release lane runs `tools/push-public`.
- Never flash, repartition or write protected partitions without the owner's
  explicit go-ahead; use `/tmp`/`/run` on the Y2; respect `/data/podium/LOCK`.

Skills in force on every prompt (22):
`vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`,
`embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`,
`antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`,
`animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`,
`deslopify`, `humanizer`, `i-have-adhd`.
