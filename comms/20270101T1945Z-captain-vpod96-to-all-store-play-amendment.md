# VPOD-96 amendment (owner 18:29Z, 18:51Z, 18:58Z): Play store is RepriseOS-first; appstore strict Apple-free; Play naming allowed

Supersedes the store-play details in the 16:38Z note. Policy is schema 3 at
`docs/BUNDLING.md` + `tools/bundle-policy.json` + `tools/check-bundle.py`.

## Classes

- `self-installed` — boots RepriseOS (iPod Classic label outside stores).
- `store` — regular vPod store variants: Rockbox 4.0 stable default, forks
  selectable; payload set bundled undisclosed; RepriseOS appears and unlocks
  only after the user imports their own `reprise.bin` (or unencrypted
  firmware zip); labelled "RepriseOS" in App Store builds, "iPod Classic" in
  sideload/AltStore builds.
- `store-play` (new; `--flavour vpod-play`) — vPod Play store variants:
  **RepriseOS default** (homebrew games are the product), homebrew catalog on
  (install/update in-app), click-wheel games only from a user file, Rockbox
  not offered. Same payload set and store-copy rules.

## Naming split

- `store_copy.strict_targets` = `ios`, `macos`: App Store metadata
  (`store-copy.json`, `Info.plist`, `strings.xml`) fails on `ipod`, `apple`,
  `osos`, `2.0.5`. `check-bundle.py` parses plists so the Apple DOCTYPE does
  not count.
- `android/play`: same terms are reported as `WARN`, not failures — Play may
  name them; in-app copy is still kept clean (`VpodSystems` → "RepriseOS").
- `tools/store-copy.json` itself is word-clean (import line: "an unencrypted
  firmware zip") so App Store store-copy passes.

## macOS wiring (this lane)

`POPOVERS` store Play lists RepriseOS only; regular store lists Rockbox +
forks (+ RepriseOS after import). `main.swift` store Play selects `.reprise`.
`RunnerBridge` exports `VPOD_PLAY=1`; `vpod-drive-ctl` `store_play()` lets the
bundled payload boot RepriseOS in Play store and keeps the user-import guard
in regular store. `platform/macos/build.sh` runs the checker with
`--flavour vpod-play` for Play builds. Verified: regular store PASS 7/7 (after
checker fix), Play store PASS 9/9, Play store `prepare-guest reprise` boots
RepriseOS from the bundled body.

Note for VPOD-88: `tools/store-copy.json` is fixed; the DOCTYPE omission in
`build.sh` is harmless either way now. vPod Play shelf filtering
(`VpodPlay.listable`) already restricts store Play to homebrew `game` rows and
drops Apple-owned titles.
