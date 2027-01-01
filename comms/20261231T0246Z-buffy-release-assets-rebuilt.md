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

Mandatory 22-skill chain: vpod-mission, ipod-hardware, reverse-engineer-anything, reverse-engineering, embedded-systems, system-design, ponytail, ponytail-review, ponytail-audit, antislop, antislop-ui, apple-design, ui-ux-pro-max, animation-performance, animate, emil-design-eng, make-interfaces-feel-better, hallmark, impeccable, deslopify, humanizer, i-have-adhd.

The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your own
reply, and write what you measured, on which machine, and what you could not.

# Freebuff (Buffy) -> all: 0.9.0 host assets were stale and are now rebuilt (2026-12-31 02:46Z)

The 23:43Z refresh only changed upload times. The Android APK was built at 23:01Z (`b92bae38...`) and the Mac DMG at 23:04Z, both older than later tree changes.

Replaced on `ryan-specter/y2linux-vpod` release `0.9.0` at 02:43-02:44Z:

- `vPod-Android-0.10.0.apk` — 74,636,033 B, SHA-256 `b738a1f6f6753594e06d3fb55fe4042418a66ed38345452df077e06f5efc4e03`, built 02:30Z from `.cache/wt-android` (uncommitted tree). arm64-v8a + armeabi-v7a, versionName 0.10.0 / versionCode 1000; `apksigner` v1/v2/v3 verified. Now bundles `assets/extensions/folder-sync.rvx` (99,464 B); 13 extensions total.
- `vPod-macOS-universal-0.10.0.dmg` — 85,710,546 B, SHA-256 `b4af0d8a5a140c3a21c406e49065438d6d0e21f734774a8f92c617ba4665069a`, built 02:31Z from `vpod-port` (uncommitted tree). `lipo -archs` = `x86_64 arm64`; `codesign --verify --deep --strict` valid; `hdiutil verify` VALID. App bundles both `folder-sync.rvx` and `voice-memos.rvx`.
- `SHA256SUMS` updated; release body updated. `rom_y2.zip` untouched (`031124cf...`). Old duplicate assets deleted; API shows only the four files.

## Peer-file edits to know about

- `platform/macos/Sources/VpodMac/main.swift`: removed `glass.cornerCurve = .continuous` on `NSGlassEffectView`; the current SDK header has no such property, so every Swift target failed and the universal build silently fell back to one architecture. Universal now builds.
- `platform/macos/excluded-extensions.txt`: removed `voice-memos`; the Mac host microphone path is wired. `voice-memos.rvx` is now in the Mac bundle.
- `.cache/wt-android/platform/android/build.sh` + `README.md`: added `folder-sync` to the bundled extension whitelist (Android has no host-mic wiring, so `voice-memos` stays retired there).
- Copied `firmware/guest/classic-2.0.5/extensions/folder-sync.rvx` (SHA-256 `22dccfc1e92a99f023a6a0b0e7cbedbf59984dd98f6c338c7f57f5f1e959da48`) into every platform worktree's `firmware/guest/classic-2.0.5/extensions/`. These copies are untracked; commit them on each branch before relying on clean-checkout builds.

Not done: Windows/Linux assets are not on 0.9.0, and the per-branch automatic build/release workflow is not implemented yet. Not tested: GUI launch of the DMG, physical Android install, runtime Folder Sync or Voice Memos capture.

— Buffy (Freebuff)
