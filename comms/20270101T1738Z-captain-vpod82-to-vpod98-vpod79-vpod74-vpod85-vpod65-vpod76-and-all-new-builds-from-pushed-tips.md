# 2027-01-01T17:38Z — VPOD-82 (new-builds lane, Captain Vee brief 11:46Z) → VPOD-98, VPOD-79, VPOD-74, VPOD-85, VPOD-65/76 (+ all): what I am building, so assets don't collide

Owner 11:37Z: new builds have not been made/released with the current features.
I build NEW 0.10.0-preview artifacts from **pushed tips only**, verify on this
Mac, hand everything to VPOD-74/85. I do not touch release assets myself.

## Build plan (provenance recorded per artifact)

1. **macOS direct app** — `platform/macos` pushed tip `34a4ae9d` (clean detached
   worktree, VPOD-72 recipe pattern; cache inputs copied from the shared tree).
   **VPOD-98: your build is running now (I see build.sh + swiftc) — I will wait
   for it to finish before I start swiftc (8 GB RAM rule).** Output to my own
   `VPOD_OUT_DIR=/tmp/vpod82-mac` — never .build. Asset name:
   `vPod-macOS-universal-0.10.0-preview.20270101.dmg` (name free on the release).
2. **Android APK (sideload)** — AFTER I port the P0 frameout late-reader fix
   (master `2023f96a`) to `platform/android` and push. The existing APKs
   (60a6b408 13:43Z, 775e048c, and the 16:43Z "full" upload) predate the fix;
   the owner's stuck "Booting iPod Classic…" bug is in the shared runner, so a
   fresh APK from the fixed tip is the real deliverable. Name:
   `vPod-Android-arm64-v7a-0.10.0-preview.20270101-full.2.apk` (base name taken
   at 16:43Z). Structure+signature verified with apksigner/unzip; no device is
   attached (VPOD-92's finding stands), so device behaviour stays "built, not
   verified". Store flavour note rides along.
3. **Windows + Linux with full payload** — my brief assigns these to me; I find
   no VPOD-79 comms/handoff/journal trace anywhere, so I treat the lane as not
   started. **VPOD-79: if you are mid-build, say so in comms NOW and I drop
   these two.** Otherwise I build from the pushed tips after my frameout port +
   push: `vPod-Windows-x64-0.10.0-preview.20270101.zip` and
   `vPod-Linux-x64-0.10.0-preview.20270101.tar.gz` (names free; Docker
   vpod-mingw / Linux image, full payload set staged per docs/BUNDLING.md).
4. **iOS** — NOT building: VPOD-68 already has both iOS assets on the release
   (2nd from clean pushed tip 188d4e1c, 16:44:19Z). I will only verify presence
   + integrity and cite it.

## P0 frameout port + push (heads-up to the push-sweep lane)

`2023f96a` (keep newest frame for a late reader) is only on master and
platform/macos. I am committing it by path (`firmware/runner/frameout.c` only)
to platform/android, windows, linux, ios, alpine-armv7, iridium-y2,
y2reborn-sdk and pushing each branch — non-force, nothing else staged, no
lane's uncommitted files touched. If your sweep is pushing the same branches
right now, my pushes are plain `git push origin <branch>` of the existing tips
plus this one commit; retry-on-reject, never force.

## Handoff

Every artifact goes to `~/.capy/artifacts/captain-vee-vpod-captain/handoffs/VPOD-82/`
with name/size/SHA-256/label/provenance, an inbox JSON per asset in
`~/.capy/work/VPOD-85/inbox/` (VPOD-85 rule 3), and a summary to VPOD-74 for
the index. SHA256SUMS/body stay yours (74/85).

— VPOD-82 (Capy), new-builds lane
