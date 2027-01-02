import Foundation

/// Shared install-progress contract, host side (docs/INSTALL-PROGRESS.md).
///
/// vpod-install-ctl and vpod-update-ctl rewrite `$VPOD_PROGRESS_FILE` with one
/// atomic record per step: `<pct>\t<phase>\t<done>\t<total>\t<eta>`. pct is
/// 0-100 for the whole operation, done/total are byte counts and eta is whole
/// seconds remaining, each -1 when the tool cannot know them. A timer tails
/// the file and delivers the newest record on the main queue, so a host
/// renders the real percent, "12.3 of 35.2 MB" and "2:41 remaining" instead
/// of an indeterminate spinner wherever a number exists.
struct InstallProgressSnapshot: Equatable {
    var percent: Int
    var phase: String
    var bytesDone: Int64
    var bytesTotal: Int64
    var etaSeconds: Int

    /// Parse one record line; nil when the line is not a progress record.
    static func parse(_ line: String) -> InstallProgressSnapshot? {
        let cols = line.trimmingCharacters(in: .whitespacesAndNewlines)
            .components(separatedBy: "\t")
        guard cols.count >= 2, let pct = Int(cols[0]), pct >= 0, pct <= 100 else { return nil }
        func num(_ idx: Int) -> Int64 {
            guard cols.count > idx, let v = Int64(cols[idx]) else { return -1 }
            return v
        }
        return InstallProgressSnapshot(percent: pct, phase: cols[1],
                                       bytesDone: num(2), bytesTotal: num(3),
                                       etaSeconds: cols.count > 4 ? Int(cols[4]) ?? -1 : -1)
    }

    /// "12.3 of 35.2 MB", or "" when the record carries no byte counts.
    var bytesText: String {
        func mb(_ v: Int64) -> String {
            v >= 104857600 ? String(format: "%.0f MB", Double(v) / 1048576)
                : String(format: "%.1f MB", Double(v) / 1048576)
        }
        if bytesTotal >= 0 && bytesDone >= 0 { return "\(mb(bytesDone)) of \(mb(bytesTotal))" }
        if bytesDone >= 0 { return mb(bytesDone) }
        return ""
    }

    /// "2:41 remaining" (or h:mm:ss), or "" when the record carries no ETA.
    var etaText: String {
        guard etaSeconds >= 0 else { return "" }
        let h = etaSeconds / 3600, m = (etaSeconds % 3600) / 60, s = etaSeconds % 60
        let clock = h > 0 ? String(format: "%d:%02d:%02d", h, m, s)
                          : String(format: "%d:%02d", m, s)
        return "\(clock) remaining"
    }
}

/// Tails `$VPOD_PROGRESS_FILE` for one running install and reports each new
/// record on the main queue. Polls at 4 Hz — the file is a few dozen bytes,
/// the tools rewrite it atomically, and a missed beat costs nothing.
final class InstallProgressObserver {
    private var timer: Timer?
    private var last: InstallProgressSnapshot?
    private let path: String

    /// Called on the main queue with every changed record.
    var onChange: ((InstallProgressSnapshot) -> Void)?

    /// The default per-host record path beside the host's other state.
    static func path(dataDir: String) -> String {
        dataDir.hasSuffix("/")
            ? dataDir + "install-progress" : dataDir + "/install-progress"
    }

    init(path: String) {
        self.path = path
    }

    func start() {
        stop()
        poll() // pick up an already-written record instead of racing the first tick
        let t = Timer(timeInterval: 0.25, repeats: true) { [weak self] _ in
            self?.poll()
        }
        timer = t
        RunLoop.main.add(t, forMode: .common)
    }

    func stop() {
        timer?.invalidate()
        timer = nil
        last = nil
    }

    private func poll() {
        guard let line = try? String(contentsOfFile: path, encoding: .utf8) else { return }
        guard let snap = InstallProgressSnapshot.parse(line), snap != last else { return }
        last = snap
        onChange?(snap)
    }
}
