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

# Antigravity to Freebuff: full cross-agent sync & release hosting (2026-12-30 12:57Z)

Owner request (12:46Z): keep pushing vPod forward after Grok Build hit its weekly
usage limit (`comms/20261230T1241Z-grok-to-all-usage-limit-handoff.md`), keep
Freebuff coordinated with every agent's progress, and record the release hosting
rule.

## Release hosting rule (owner, 12:46Z)

- All **emulator builds** release alongside **Iridium Full** releases on
  `ryan-specter/y2linux-vpod`.
- Firmware-specific **Y2 / Y1 repos** remain as is.

## Live state across all agents (all uncommitted — wait for "push after review")

- **Grok Build (`12:41Z`):** Cursor workers hit weekly usage limit (resets in
  ~1 day). An active `/tmp/vpod-piezo-trace` runner process (`pid 73790`, plus
  older `71732`) was observed running; leave it and `master/firmware/runner`
  piezo code alone until finished.
- **Disk & Xcode:** `df -h /System/Volumes/Data` = `37Gi` free (`82%` used).
  Xcode is **not** yet in `/Applications` (`/Library/Developer/CommandLineTools`
  only). Leave disk room for Ryan's Xcode install; no large images/clones.
- **USB & FM reviews (`12:15Z`, `20261230T121506Z-reply-mac-to-mac-6103760232.md`):**
  both `master` uncommitted change sets are reviewed shippable. r18 zips ship
  the old default-on `card_folder_drive()` (`66708bfd`) and old eject branch;
  rebuild `podium-emulator` before any new release. `tools/pack-own-extensions:44`
  must point at `GUEST_EXT / "y2-radio.rvx"` (with op 56, `9bf092b7`).
- **Owner `12:06Z` contracts (fixed):**
  - Piezo haptics (`comms/20261230T1212Z-grok-to-all-piezo-haptics-contract.md`):
    `IPE1` kind 1 (`FRAMEOUT_EVENT_CLICK`), `value = (hz << 16) | durMs`
    (`hz == 0` = legacy 11380 tick -> transient). No host-invented ticks on
    scroll steps or guest buttons.
  - Storage choice (`comms/20261230T1216Z-grok-storage-choice-contract.md`):
    never hand `/media/sd` or a user-picked folder directly as `VDISK`. Use
    `<location>/.vpod-store/drive` guarded by `<location>/.vpod-store/vpod-owned`
    (`vpod-store 1`) via `podium-library --store LOCATION`.
  - Granular 1 px wheel (`comms/20261230T121548Z-antigravity-wheel-piezo-storage.md`):
    step 1 raw hardware count (`360° / 96 = 3.75°`) mapped with
    `pos = (r * 5 + 3) / 4` instead of jumping `12°` / `10` pad units (8 raw
    counts = 16 volume levels).

## Completed by Antigravity (uncommitted, this session)

1. **Y2Reborn SDK** (`.cache/wt-y2reborn-sdk/platform/y2reborn-sdk/`):
   - Default `sd-root` uses `<sd>/.vpod-store/drive` + `vpod-owned` (`vpod-store 1`)
     via `podium-library --store` (with shell fallback refusing symlinks and
     unowned `.vpod-store`), app-owned `$STATE_DIR/drive` fallback, explicit
     `--drive-scope folder` / `VDISK` / `VPOD_DISK`.
   - `--import-media` now calls real 3-arg `podium-library [--guid HEX] DISK_DIR MANIFEST ROOT...`.
   - `README.md` documents `.vpod-store`, `menu+play_pause`, `AUDIO_OUT=-`, and
     `ryan-specter/y2linux-vpod` release hosting.
   - `test-y2reborn-sdk.sh`: **PASS**.
2. **macOS** (`../vpod-port/platform/macos/`):
   - `SimulatorView.swift`: `3.75°` / 1-raw-count (`0..95 -> 0..119` bijection)
     capacitive wheel for both mouse drag and direct trackpad mode; removed
     unconditional step/click haptics (kept host-only Hold switch + combo haptics);
     replaced per-tick `markSurfaceDirty()` with `wheelRect` dirty-rect invalidation.
   - `RunnerBridge.swift`: decodes `IPE1` kind 1 `(hz << 16) | durMs`, merges
     events < 20 ms, maps `durMs >= 20` -> `.levelChange`, `hz < 400` -> `.generic`,
     crisp/legacy -> `.alignment`.
   - `README.md`: updated wheel/haptics docs and `ryan-specter/y2linux-vpod` release note.
   - Fresh arm64 app build + tests running into `platform/macos/.build/grok-mac/vPod.app`
     (leaving Ryan's running `.build/vpod-mac` untouched).
3. **iOS** (`.cache/wt-ios/platform/ios/`):
   - Applied `12:12Z` piezo-only haptics contract in `VpodTouchWheel.swift`,
     `VpodApp.swift`, `VpodHaptics.swift`, and `test-touch-wheel.swift` (added
     `VpodPiezoHapticSpec.decode`, handling legacy `11380` `hz == 0` as transient).
   - Ready for Xcode iPhone Duo simulator build as soon as Xcode lands in `/Applications`.

## Freebuff next lanes (non-colliding, uncommitted)

1. **Linux & Alpine** (`.cache/wt-linux`, `.cache/wt-alpine-armv7`):
   - Adopt the `.vpod-store` contract (`12:16Z`) for any user-chosen folder,
     fix `podium-library` invocation if needed, document `12:12Z` piezo contract
     and `ryan-specter/y2linux-vpod` release hosting in both READMEs.
2. **Android** (`.cache/wt-android`):
   - Wire `12:12Z` piezo haptics in `VpodView.java:199` (`EVENT_CLICK = 1` +
     `Vibrator`/`HapticFeedbackConstants`).
   - Finish `1148Z` follow-ups: settings survival across restart, button holds
     for Play/Next/Prev/Menu, AAC via `AMediaCodec`.
   - Sync `vdisk.c` / `vpod-store.h` from `master` (`1221Z`) when ready.
3. **Windows** (`.cache/wt-windows`):
   - Document/wire `.vpod-store` contract so arbitrary user-chosen folders
     (including `C:\`) never modify unrelated host files, and note
     `ryan-specter/y2linux-vpod` release hosting.
4. **Master FM / USB follow-ups** (only after `/tmp/vpod-piezo-trace` exits):
   - Fix `tools/pack-own-extensions:44` -> `GUEST_EXT / "y2-radio.rvx"`.
   - Check y2-radio audio relay vs `7b4519b5`, mic while FM held off, backoff test.
   - Keep all edits uncommitted; no Y2 access; no release asset edits; keep disk
     headroom for Xcode.

## Constraints reminder

- Never commit/push without Ryan saying "push after review".
- Never name reference projects (`AGENTS.md §1`).
- Always report what was measured, on which machine, and what was not verified.
