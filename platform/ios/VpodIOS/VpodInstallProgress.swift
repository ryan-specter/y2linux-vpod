// VpodInstallProgress: shared 5-field install-progress contract on iOS
// (docs/INSTALL-PROGRESS.md). Parses both legacy 2-field and 5-field TSV
// records, tracks rolling 3-second download throughput and ETA, and streams
// downloads cleanly so the UI always shows percent, bytes and time remaining.

import Foundation

struct VpodInstallProgressSnapshot: Equatable {
    var percent: Int
    var phase: String
    var bytesDone: Int64
    var bytesTotal: Int64
    var etaSeconds: Int

    /// Parse `<pct>\t<phase>[\t<done>\t<total>\t<eta>]`; nil when malformed.
    static func parse(_ line: String) -> VpodInstallProgressSnapshot? {
        let cols = line.trimmingCharacters(in: .whitespacesAndNewlines)
            .components(separatedBy: "\t")
        guard cols.count >= 2, let pct = Int(cols[0]), pct >= 0, pct <= 100 else { return nil }
        func num(_ idx: Int) -> Int64 {
            guard cols.count > idx, let v = Int64(cols[idx]) else { return -1 }
            return v
        }
        return VpodInstallProgressSnapshot(
            percent: pct,
            phase: cols[1],
            bytesDone: num(2),
            bytesTotal: num(3),
            etaSeconds: cols.count > 4 ? (Int(cols[4]) ?? -1) : -1
        )
    }

    /// "12.3 MB of 35.2 MB", or "" when byte counts are absent.
    var bytesText: String {
        func mb(_ v: Int64) -> String {
            v >= 104_857_600
                ? String(format: "%.0f MB", Double(v) / 1_048_576.0)
                : String(format: "%.1f MB", Double(v) / 1_048_576.0)
        }
        if bytesTotal >= 0 && bytesDone >= 0 { return "\(mb(bytesDone)) of \(mb(bytesTotal))" }
        if bytesDone >= 0 { return mb(bytesDone) }
        return ""
    }

    /// "2:41 remaining" (or h:mm:ss), or "" when ETA is unknown.
    var etaText: String {
        guard etaSeconds >= 0 else { return "" }
        let h = etaSeconds / 3600
        let m = (etaSeconds % 3600) / 60
        let s = etaSeconds % 60
        let clock = h > 0 ? String(format: "%d:%02d:%02d", h, m, s)
                          : String(format: "%d:%02d", m, s)
        return "\(clock) remaining"
    }

    /// Single-line label for alert / status views.
    var detailText: String {
        let parts = [bytesText, etaText].filter { !$0.isEmpty }
        return parts.joined(separator: " · ")
    }
}

/// Computes DOWNLOADING slice (5..55%) and ETA from a rolling 3 s rate window.
final class VpodDownloadProgressTracker {
    static let sliceStart = 5
    static let sliceSpan = 50
    static let windowSeconds: TimeInterval = 3.0

    private let total: Int64
    private var samples: [(time: TimeInterval, done: Int64)] = []
    private(set) var done: Int64 = 0

    init(totalBytes: Int64) {
        self.total = totalBytes > 0 ? totalBytes : -1
    }

    func update(bytesDone: Int64, at now: TimeInterval) -> VpodInstallProgressSnapshot {
        done = max(0, bytesDone)
        samples.append((now, done))
        let cutoff = now - Self.windowSeconds
        while samples.count > 2 && samples[1].time < cutoff {
            samples.removeFirst()
        }
        var eta = -1
        if total > 0, let first = samples.first, samples.count >= 2 {
            let dt = max(now - first.time, 1e-6)
            let rate = Double(done - first.done) / dt
            if rate > 0 {
                eta = max(0, Int(Double(max(0, total - done)) / rate))
            }
        }
        let pct: Int
        if total > 0 {
            let scaled = Double(done) / Double(total)
            pct = min(Self.sliceStart + Self.sliceSpan,
                      Self.sliceStart + Int(Double(Self.sliceSpan) * min(1.0, max(0.0, scaled))))
        } else {
            pct = Self.sliceStart + 5
        }
        return VpodInstallProgressSnapshot(
            percent: pct,
            phase: "DOWNLOADING",
            bytesDone: done,
            bytesTotal: total,
            etaSeconds: eta
        )
    }
}

/// Synchronous chunked download helper reporting byte counts and ETA.
final class VpodStreamingDownload: NSObject, URLSessionDataDelegate {
    private var buffer = Data()
    private var statusCode = 0
    private var error: Error?
    private var tracker = VpodDownloadProgressTracker(totalBytes: -1)
    private var lastEmit: TimeInterval = 0
    private var maxBytes: Int = 128 << 20
    private var onProgress: ((VpodInstallProgressSnapshot) -> Void)?
    private let done = DispatchSemaphore(value: 0)

    static func fetch(request: URLRequest, maxBytes: Int = 128 << 20,
                      timeout: TimeInterval = 120,
                      onProgress: ((VpodInstallProgressSnapshot) -> Void)? = nil) -> (Data?, Int) {
        let helper = VpodStreamingDownload()
        helper.maxBytes = maxBytes
        helper.onProgress = onProgress
        let config = URLSessionConfiguration.ephemeral
        config.timeoutIntervalForRequest = timeout
        config.timeoutIntervalForResource = timeout
        let session = URLSession(configuration: config, delegate: helper, delegateQueue: nil)
        let task = session.dataTask(with: request)
        task.resume()
        let waitResult = helper.done.wait(timeout: .now() + timeout + 10)
        session.finishTasksAndInvalidate()
        guard waitResult == .success, helper.error == nil,
              helper.statusCode >= 200, helper.statusCode < 300 else {
            return (nil, helper.statusCode)
        }
        return (helper.buffer, helper.statusCode)
    }

    func urlSession(_ session: URLSession, dataTask: URLSessionDataTask,
                    didReceive response: URLResponse,
                    completionHandler: @escaping (URLSession.ResponseDisposition) -> Void) {
        if let http = response as? HTTPURLResponse { statusCode = http.statusCode }
        let expected = response.expectedContentLength > 0 ? response.expectedContentLength : -1
        tracker = VpodDownloadProgressTracker(totalBytes: expected)
        lastEmit = ProcessInfo.processInfo.systemUptime
        onProgress?(tracker.update(bytesDone: 0, at: lastEmit))
        completionHandler(.allow)
    }

    func urlSession(_ session: URLSession, dataTask: URLSessionDataTask, didReceive data: Data) {
        if buffer.count + data.count > maxBytes {
            error = NSError(domain: "vpod.download", code: 1,
                            userInfo: [NSLocalizedDescriptionKey: "Download exceeds size limit."])
            dataTask.cancel()
            return
        }
        buffer.append(data)
        let now = ProcessInfo.processInfo.systemUptime
        if now - lastEmit >= 0.1 || (buffer.count == Int(dataTask.countOfBytesExpectedToReceive)) {
            lastEmit = now
            onProgress?(tracker.update(bytesDone: Int64(buffer.count), at: now))
        }
    }

    func urlSession(_ session: URLSession, task: URLSessionTask, didCompleteWithError err: Error?) {
        if error == nil { error = err }
        if error == nil && statusCode >= 200 && statusCode < 300 {
            let now = ProcessInfo.processInfo.systemUptime
            onProgress?(VpodInstallProgressSnapshot(
                percent: 55,
                phase: "VERIFYING",
                bytesDone: Int64(buffer.count),
                bytesTotal: Int64(buffer.count),
                etaSeconds: 0
            ))
            lastEmit = now
        }
        done.signal()
    }
}
