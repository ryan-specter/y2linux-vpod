// RockboxForkGuard: pure rules for the Rockbox fork-switch warning on an
// actual iPod Classic and for explaining a runner exit status. No AppKit
// imports so test-rockbox-forks.swift can compile it standalone.
import Foundation

enum RockboxForkGuard {
    static let realIpodWarning =
        "This drive is an iPod Classic. Changing the Rockbox build or fork in the emulator may replace Rockbox settings or files on the iPod. For a separate setup, give vPod its own folder — Application Support is the recommended default location."

    /// Warning shown before changing the Rockbox build/fork when the drive is
    /// an actual iPod Classic. Picking the Rockbox entry (which boots the
    /// Rockbox already on the iPod) or the fork the iPod already runs changes
    /// nothing and shows no warning; any other fork does.
    static func forkSwitchWarning(picked: String, detected: String, realIpod: Bool) -> String? {
        guard realIpod else { return nil }
        guard ["rockbox", "podbox", "rockpod"].contains(picked) else { return nil }
        guard picked != "rockbox" else { return nil }
        guard picked != detected else { return nil }
        return realIpodWarning
    }

    /// Warning shown before updating Rockbox on an actual iPod Classic.
    static func updateWarning(realIpod: Bool) -> String? {
        realIpod ? realIpodWarning : nil
    }

    /// Human explanation for a runner exit status, given the last runner log
    /// line (stderr) that names the run.
    static func explainExit(_ code: Int32, lastRunnerLine: String?, diskPath: String) -> String {
        let reason = lastRunnerLine?.trimmingCharacters(in: .whitespacesAndNewlines)
        if code == 78 {
#if VPOD_PLAY
            return "Rockbox fork folder is missing on the drive — choose Change game to retry."
#else
            return "Rockbox fork folder is missing on the drive — restart the guest to repair it."
#endif
        }
        if code == 1 {
            if let reason, reason.hasPrefix("runner: cannot build the disk") {
                return "Drive folder unavailable (\(diskPath)) — connect the volume or pick a location in Drive & Folder Sync."
            }
            if let reason, !reason.isEmpty {
                return "Guest exited (1): \(reason.replacingOccurrences(of: "runner: ", with: ""))"
            }
#if VPOD_PLAY
            return "Guest exited (1) — the drive could not be opened. Choose Change game to retry."
#else
            return "Guest exited (1) — the drive could not be opened. Restart the guest to retry."
#endif
        }
        if let reason, !reason.isEmpty, code != 0 {
            return "Guest exited (\(code)): \(reason.replacingOccurrences(of: "runner: ", with: ""))"
        }
        return "Guest exited (\(code))"
    }
}
