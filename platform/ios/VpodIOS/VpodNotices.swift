import Foundation

// Guest restart/stop notices (docs/GUEST-RESTART-NOTICES.md): the copy this
// host shows when an import or firmware install ends with a restart. English
// only today — the host has no .strings localisation yet; when it gains one,
// this file is the swap.

enum VpodNotice {
    /// Shown while the picked songs export, before the restart that adds them.
    static func importing(count: Int) -> String {
        "Copying \(count) \(count == 1 ? "song" : "songs")…"
    }

    /// The restart announce: the guest stops and comes back with the songs.
    static var importRestart: String {
        "vPod will restart to add the imported songs to your library."
    }

    /// The restart announce for a firmware the user just installed.
    static func firmwareRestart(name: String) -> String {
        "vPod will restart to run \(name)."
    }
}
