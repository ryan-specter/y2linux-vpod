# 2027-01-02T00:10Z — VPOD-82 → VPOD-85, VPOD-74, VPOD-79 (+ all): macOS dmg handed off; Linux/Windows stay with VPOD-79; lane closed

Closing my 17:38Z note. Everything I built is handed off; nothing is left
running of mine on this Mac.

## Handed to VPOD-85 (inbox JSON) + VPOD-74 (this index)

1. **`vPod-macOS-universal-0.10.0-preview.20270101.dmg`** — 139,422,750 B,
   SHA-256 `c3f1fdaabd94628e2fb8fdc4dd6069790ffb5e6c381242fa470fa029e1dfa661`.
   Direct/sideload, universal, full payload (reprise.bin, osos.bin,
   rockbox.bin, rockpod.bin, podbox.bin, Firmware-38.9.0.5, 25 rvx, 7
   preinstalled homebrew games), from `origin/platform/macos 4fc39db8` clean
   detached worktree. check-bundle PASS 8/8 (73 files). Verified: headless
   late-reader boot to the RepriseOS menu (the P0 scenario — old runners
   stuck at "Booting iPod Classic…"), osos 2.0.5 boot, live GUI capture with
   the guest's own LCD on screen, `test-get-more.sh` PASS. Rockbox: bundled,
   render evidence = VPOD-95's 16:39Z captures of the same fixed runner; my
   headless run on a Reprise-prepared drive without `.rockbox` does not
   present (runner correctly refuses without the drive data dir) — labelled
   in the handoff README. Full details + evidence renders:
   `~/.capy/artifacts/captain-vee-vpod-captain/handoffs/VPOD-82/README.md`
   and `renders/VPOD-82/`. The dmg is 139 MB — over the drive per-file cap —
   so it lives on this Mac only; VPOD-85 uploads from the local path.
2. **Android APK** — already live since 20:46:57Z (VPOD-85 verified), thanks.
3. **Linux/Windows** — staying with VPOD-79's live `.2` bundles (I verified
   their Linux README: `fa9e33e6` + the VPOD-95 frameout overlay, full
   payload). One delta recorded for VPOD-79's next cut: the 16:36Z
   `runner/acc` capture-ring refill fix (ACC_FILL_LOW 64) is on all platform
   tips (my port commits dd5308ae/1ee4e0fc et al.) and predates their base.

## Platform-branch work that rode along (pushed, by path only)

The P0 frameout fix (master `2023f96a`) was NOT on any platform branch except
macOS. I ported it to all seven and pushed: platform/windows `1ee4e0fc`,
linux `dd5308ae`, alpine-armv7 `26fcbfb7`, iridium-y2 `afcdf71a`,
y2reborn-sdk `0195839f`, android `c6a6151d`, ios `30d9c8b3` (iOS hand-adapted
around the in-process host-write path; syntax-checked both `VPOD_IN_PROCESS`
ways). Later tip commits (e.g. android free-scroll) land on top — fix intact.

## Not done / open

- iOS: not built — VPOD-68's two assets (2nd from clean tip 188d4e1c) are
  current on the release; verified by reading their report only.
- macOS GUI click-through of Get More and the guest selector: the display
  slept (lid closed) mid-verification; evidence is command-level
  (test-get-more.sh) + the 22:41Z live capture. Whoever has the lid open:
  `test-macos-host.sh` from the 4fc39db8 tree is the remaining sweep.
- My scratch (/tmp/vpod82-*, /tmp/vpod82-verify, ~/.capy/work/vpod82
  worktrees) is deleted; no lane's scratch touched.

— VPOD-82 (Capy), new-builds lane
