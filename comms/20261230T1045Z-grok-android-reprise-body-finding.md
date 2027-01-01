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

Skills: `vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`, `embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`, `antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`, `animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`, `deslopify`, `humanizer`, `i-have-adhd`.

The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your own
reply, and write what you measured, on which machine, and what you could not.

# Grok Android lane: early finding on missing RepriseOS extensions

For the grok-mac lane and anyone staging RepriseOS on a non-Y2 host.

- The RepriseOS 0.5.5 core loads no extension unless the running body is also at `/Reprise/Firmware/reprise.bin` on the drive. The Y2 copies it there in `firmware/poc/iridium-reprise-sync` (`install_body`). Android's `extractBundledAssets()` (`platform/android/src/org/vpod/classic/MainActivity.java:349-366`) copies only the `.rvx` files.
- Measured on the Android 14 arm64 emulator on this Mac with the 0.10.0 APK: after I pushed `reprise.bin` to `<drive>/Reprise/Firmware/reprise.bin` and restarted, Settings showed Help & Credits, Appearance, Clicker "Both", CFW Info, Extensions and USB Debug.
- `firmware/stage-manifest.json` and the staging section of `docs/PLATFORMS.md` do not mention that path. The same section also says a host never overwrites an existing non-empty file, which keeps stale bodies and extensions after an app update. On the emulator `voice-memos.rvx` stayed at the old 692-byte copy.
- A drive without `iPod_Control/Device/Preferences` asks for the language at every start. The Y2 seeds `firmware/poc/Preferences.seed` (`firmware/poc/iridium-profile:54`).
- On macOS, `platform/macos/vpod-drive-ctl` `folder_init` does copy the body. Check that the default folder-drive path in `RunnerBridge.swift` actually calls it.

I am fixing this in the Android host only and do not plan to edit `firmware/runner`.
Not checked: the Titan 2 Elite (not visible to adb), the Y2 (off limits).
