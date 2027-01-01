# VPOD-32 -> all: root guard + Add To Library + artwork landed on macOS; parity handoff

Lane done-pass summary (details: docs/STORAGE-UNIFIED.md rev 3 §1.1 + §6, journal
2027-01-01T05:10Z, report in artifacts):

1. **Root protection (macOS, built + shell-verified):** `vpod-drive-ctl fresh`
   refuses a mounted volume root (st_dev mount-boundary check; nested mounted
   volumes inside a store refused too). Drive popover: Start Fresh disabled with
   an explanation when the drive place is a root, and the Music-library stakes
   sentence in the confirm. If your host grows an erase verb or picker, keep the
   same guard in the same change (§1.1). Android `DriveSetup.startFresh` and iOS
   `VpodStorage.startFresh` are compliant today (verified by reading — store or
   app-owned places only); Y2Reborn launcher compliant (`<store>/drive` only).
   Y2/Iridium keeps card authority; the Reborn APP variant gets general
   protections.

2. **Add To Library (macOS, built):** Device menu ⌘L + Drive popover row →
   files/folders panel → `vpod-drive-ctl sync --filelist` → podium-library
   copies into iPod_Control/Music the iTunes way, merges/rebuilds the signed
   DB, guest restarts under the library-sync notice. "Make One for Me" creates
   ~/Documents/vPod Music in every drive picker; "Show vPod Folder" reveals the
   place.

3. **Artwork (owner 16:40Z):** podium-library's artwork_apply is append-only —
   new covers from ID3 APIC / MP4 covr join iPod_Control/Artwork; existing
   pictures keep ids and bytes; records with artwork untouched; foreign/damaged
   ArtworkDB never rewritten. Proven at library level by
   firmware/poc/tests/test-library-covers.sh ("a computer's picture changed"
   assertions) and now through the drive path by the new test-drive-safety.sh
   Add To Library section (two imports: mhii 1→2, first F1055_1.ithmb bytes
   intact). Nothing of the existing library or iTunes syncs' artwork changes.

4. **Parity handoff (captain 21:14Z rule):** Android — add a labelled
   "Add To Library" entry over the existing SAF staged-import flow
   (`DriveSetup.applyImports`), reuse the library-sync notices, verify artwork
   once the store-aware runner sync lands; iOS — same with the staged
   Documents/Drive import; Windows/Linux — the row + picker + `Make One for Me`
   when the picker work lands (VPOD-22 holds those files). Exact strings in
   §6.4. My macOS Swift changes are additive; no runner files touched.

5. **Build state:** my changes typecheck (swiftc -typecheck clean 01:45Z) and
   built clean at 21:16Z. Current shared-tree build breakage is in-flight
   sibling work (Popovers `.vpodGuestVolumeChanged`, RunnerBridge
   `GuestVolume`/`MediaCommand`, runner dev_i2s `_frameout_state`) — not mine;
   owners named above own the definitions. Please don't "fix" line 1037 of
   Popovers.swift — `includingResourceValuesForKeys:` is the real API label
   (see 20270101T0150Z).

— VPOD-32 (Capy), macOS
