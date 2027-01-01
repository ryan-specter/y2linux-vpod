import Foundation

// Guest restart/stop notices (docs/GUEST-RESTART-NOTICES.md): one structured
// notice per install/sync/update action — what finished, what happens next,
// and when the user is told. All user-visible copy lives here so translation
// is a file swap.

/// What the action is. Catalog kinds map onto these: game/clickwheel/app
/// installs are `gameInstall` (they land in Reprise/Games or Reprise/Apps),
/// extension installs and removals are their own kinds.
enum RestartNoticeKind: String, CaseIterable {
    case gameInstall = "game-install"
    case extensionInstall = "extension-install"
    case extensionRemove = "extension-remove"
    case librarySync = "library-sync"
    case firmwareUpdate = "firmware-update"
    case guestRequest = "guest-request"
    case driveRemoved = "drive-removed"

    /// Map a Get More catalog row (clickwheel/game/app/extension) to a kind.
    init(catalogKind: String, remove: Bool) {
        if remove {
            self = catalogKind == "extension" ? .extensionRemove : .gameInstall
        } else {
            self = catalogKind == "extension" ? .extensionInstall : .gameInstall
        }
    }

    /// `ask`: a modal sheet before anything runs, so the user can decline or
    /// delay. Host-initiated installs and removals.
    var asksBeforeRunning: Bool {
        switch self {
        case .gameInstall, .extensionInstall, .extensionRemove: return true
        default: return false
        }
    }

    /// `announce`: inline status text before the action, used when the trigger
    /// was already an explicit user control (Sync Folders, Check Now).
    var announcesBeforeRunning: Bool {
        switch self {
        case .librarySync, .firmwareUpdate: return true
        default: return false
        }
    }

    /// `notify`: inline status text; the guest itself asked for this restart
    /// (the user confirmed inside the guest), or nothing was asked of the
    /// user at all — a drive that vanished under a running guest.
    var notifiesBeforeRunning: Bool {
        self == .guestRequest || self == .driveRemoved
    }
}

/// What happens to the guest. Every notice this app emits today is `restart`;
/// `stop` and `none` exist for hosts where the action leaves the guest off or
/// needs no restart at all.
enum RestartNoticeEffect: String {
    case restart, stop, none
}

enum RestartNoticePhase: String {
    case before, done
}

/// The four contract states, kept on the bridge so the UI can read them.
enum RestartNoticeState: String {
    case idle, running, needsRestart = "needs-restart", restarting
}

struct RestartNotice {
    let kind: RestartNoticeKind
    let subjects: [String]
    let phase: RestartNoticePhase
    /// `restart` for the install/sync/update notices; a drive that vanished
    /// stops the guest instead. Defaults so every existing call site is
    /// unchanged.
    var effect: RestartNoticeEffect = .restart

    /// "Zuma" or "Zuma and Balance" — catalog names, never ids.
    private var subjectList: String {
        switch subjects.count {
        case 0: return "your items"
        case 1: return subjects[0]
        default: return subjects.dropLast(1).joined(separator: ", ") + " and " + subjects[subjects.count - 1]
        }
    }

    /// The sheet title for an `ask` before-notice.
    func beforeTitle() -> String {
        switch kind {
        case .extensionRemove: return "Remove \(subjectList)?"
        default: return "Install \(subjectList)?"
        }
    }

    /// The sheet body for an `ask` before-notice: what will happen, plainly.
    func beforeBody() -> String {
        switch kind {
        case .extensionRemove:
            return "vPod will restart after removing it."
        case .gameInstall, .extensionInstall:
            return "vPod will restart to finish installing it. Your music and settings are kept."
        default:
            return "vPod will restart to finish this."
        }
    }

    /// The default button title for an `ask` before-notice.
    func beforeConfirmButton() -> String {
        switch kind {
        case .extensionRemove: return "Remove & Restart"
        default: return "Install & Restart"
        }
    }

    /// The inline line for an `announce` or `notify` before-notice.
    func beforeLine() -> String {
        switch kind {
        case .librarySync:
            return "vPod will stop the guest, sync the library, then restart it."
        case .firmwareUpdate:
            return "vPod will stop the guest, update \(subjectList), then restart it."
        case .guestRequest:
            return "Finishing \(subjectList)… vPod will restart."
        case .driveRemoved:
            return "vPod's drive folder is gone — vPod will stop cleanly."
        default:
            return "vPod will restart to finish \(subjectList)."
        }
    }

    /// The confirmation line shown when the guest is running again. For a
    /// `stop` effect it is the line the user reads while the guest is off.
    func doneLine() -> String {
        switch kind {
        case .extensionRemove:
            return "Removed \(subjectList) — vPod restarted."
        case .librarySync:
            return "Library synced — vPod restarted."
        case .firmwareUpdate:
            return "Updated \(subjectList) — vPod restarted."
        case .guestRequest:
            return "Finished \(subjectList) — vPod restarted."
        case .driveRemoved:
            return "vPod stopped. Set up its drive again to continue."
        default:
            return "Installed \(subjectList) — vPod restarted to finish."
        }
    }

    /// The `needs-restart` banner line: staged items wait for a restart.
    func pendingLine() -> String {
        "Restart vPod to install \(subjectList)."
    }
}
