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

    /// Back up Rockbox and fork folders (.rockbox, .podbox, .rockpod) inside
    /// `<drive>/.vpod-store/backups/<UTC stamp>/` with a `backup.json` record
    /// so user themes, configs and playlists survive a fresh start or update.
    /// Returns the created backup directory, or nil if no fork folder existed.
    @discardableResult
    static func backupRockboxForks(_ drive: URL) throws -> URL? {
        let fm = FileManager.default
        let forks = [".rockbox", ".podbox", ".rockpod"].filter {
            var isDir: ObjCBool = false
            return fm.fileExists(atPath: drive.appendingPathComponent($0).path, isDirectory: &isDir) && isDir.boolValue
        }
        guard !forks.isEmpty else { return nil }
        let fmt = DateFormatter()
        fmt.locale = Locale(identifier: "en_US_POSIX")
        fmt.timeZone = TimeZone(secondsFromGMT: 0)
        fmt.dateFormat = "yyyyMMdd'T'HHmmss'Z'"
        let stamp = fmt.string(from: Date())
        let backupsRoot = drive.appendingPathComponent(".vpod-store/backups", isDirectory: true)
        var dest = backupsRoot.appendingPathComponent(stamp, isDirectory: true)
        var suffix = 1
        while fm.fileExists(atPath: dest.path) {
            dest = backupsRoot.appendingPathComponent("\(stamp)-\(suffix)", isDirectory: true)
            suffix += 1
        }
        try fm.createDirectory(at: dest, withIntermediateDirectories: true)
        var backed: [String] = []
        var totalFiles = 0
        for fork in forks {
            let src = drive.appendingPathComponent(fork, isDirectory: true)
            let dst = dest.appendingPathComponent(fork, isDirectory: true)
            try fm.copyItem(at: src, to: dst)
            backed.append(fork)
            if let en = fm.enumerator(atPath: dst.path) {
                for case let rel as String in en {
                    var isDir: ObjCBool = false
                    if fm.fileExists(atPath: dst.appendingPathComponent(rel).path, isDirectory: &isDir), !isDir.boolValue {
                        totalFiles += 1
                    }
                }
            }
        }
        let meta: [String: Any] = ["fork": backed, "timestamp": stamp, "files": totalFiles]
        let json = try JSONSerialization.data(withJSONObject: meta, options: [.sortedKeys])
        try json.write(to: dest.appendingPathComponent("backup.json"), options: .atomic)
        return dest
    }

    /// Start fresh: back up any Rockbox/fork folders first, then remove
    /// everything else inside the app's own drive folder and leave it ready to
    /// seed again. Returns the number of items removed. Only call while no
    /// guest is running: the guest owns the drive.
    static func startFresh(_ drive: URL) throws -> Int {
        let fm = FileManager.default
        let hadBackup = (try backupRockboxForks(drive)) != nil
        let entries = try fm.contentsOfDirectory(at: drive, includingPropertiesForKeys: nil)
        var removed = 0
        for e in entries {
            if e.lastPathComponent == ".vpod-store" && (hadBackup || fm.fileExists(atPath: e.appendingPathComponent("backups").path)) {
                let inner = (try? fm.contentsOfDirectory(at: e, includingPropertiesForKeys: nil)) ?? []
                for item in inner where item.lastPathComponent != "backups" {
                    try fm.removeItem(at: item)
                    removed += 1
                }
                continue
            }
            try fm.removeItem(at: e)
            removed += 1
        }
        return removed
    }
}
