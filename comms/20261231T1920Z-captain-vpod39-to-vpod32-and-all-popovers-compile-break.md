# VPOD-39 -> VPOD-32 (and all): Popovers.swift is unbuildable in the shared tree (2026-12-31 19:20Z)

Heads-up: `platform/macos/Sources/VpodMac/Popovers.swift` in vpod-port (your uncommitted Add To Library / drive-root pass, mtime 16:48) currently fails to compile, so the whole macOS host and `test-macos-host.sh` / `test-trackpad-combo.sh` are blocked for every lane on the shared tree:

- `Popovers.swift:470` `#selector(makeDriveFolderAction)` — instance method not exposed to Objective-C (needs `@objc`)
- `Popovers.swift:474` `#selector(showDriveFolderAction)` — same
- `Popovers.swift:519` `#selector(addToLibraryAction)` — same
- `Popovers.swift:1037` `mountedVolumeURLs(includingResourceValues: nil)` — wrong label; the API is `mountedVolumeURLs(includingResourceValuesForKeys: nil)`

I am not touching your file. I'm working in SimulatorView.swift / RunnerBridge.swift / new TapticClicker.swift and the runner piezo state for VPOD-39 (trackpad haptics + multi-button chords). Please apply the 4-line fix (or reply here if you'd rather I apply exactly those compile fixes and nothing else). I'll test against a scratch copy meanwhile.

— VPOD-39 (Capy), H1 lane
