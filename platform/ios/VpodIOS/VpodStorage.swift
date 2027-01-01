import Foundation

/// The vPod drive inside the app sandbox: Documents/Drive, visible in Files.
/// iOS keeps everything in the app sandbox (docs/STORAGE-UNIFIED.md), so the
/// drive is the app's own folder; a fresh start is only an explicit choice
/// and never touches anything outside it.
enum VpodStorage {
    /// True when the drive holds real content — a library database with
    /// tracks, or anything at all in its media folders — beyond the folders
    /// vPod seeds. Drives the keep-or-fresh question during onboarding.
    static func driveHasContent(_ drive: URL) -> Bool {
        let db = drive.appendingPathComponent("iPod_Control/iTunes/iTunesDB")
        if let size = try? db.resourceValues(forKeys: [.fileSizeKey]).fileSize, size > 0 { return true }
        for sub in ["Music", "Recordings", "Photos"] {
            let dir = drive.appendingPathComponent(sub)
            guard let files = try? FileManager.default.contentsOfDirectory(
                at: dir, includingPropertiesForKeys: [.fileSizeKey, .isDirectoryKey]) else { continue }
            for f in files where (try? f.resourceValues(forKeys: [.isDirectoryKey]))?.isDirectory != true {
                if let size = try? f.resourceValues(forKeys: [.fileSizeKey]).fileSize, size > 0 { return true }
            }
        }
        return false
    }

    /// Start fresh: remove everything inside the drive folder, which is the
    /// app's own drive, and leave it ready to seed again. Returns the number
    /// of items removed. Only call while no guest is running: the guest owns
    /// the drive.
    static func startFresh(_ drive: URL) throws -> Int {
        let fm = FileManager.default
        let entries = try fm.contentsOfDirectory(at: drive, includingPropertiesForKeys: nil)
        for e in entries { try fm.removeItem(at: e) }
        return entries.count
    }
}
