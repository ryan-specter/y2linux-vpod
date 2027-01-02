// VpodGamingExtras: iOS host side of the shared "Gaming Extras" capability
// (docs/GAMING-EXTRAS.md): save states, pause and rewind for the Classic
// guest. Persisted here; the runner reads the slot folder and receives one
// command per atomically renamed file, then reports its state in gx.state.

import Foundation

enum VpodGamingExtrasSettings {
    static let key = "vpod.gamingExtras"

    /// Default: ON in vPod Play builds, OFF in regular vPod until enabled.
    static var defaultOn: Bool {
        #if VPOD_PLAY
        return true
        #else
        return false
        #endif
    }

    static func isEnabled(_ defaults: UserDefaults = .standard) -> Bool {
        guard defaults.object(forKey: key) != nil else { return defaultOn }
        return defaults.bool(forKey: key)
    }

    static func setEnabled(_ on: Bool, _ defaults: UserDefaults = .standard) {
        defaults.set(on, forKey: key)
    }
}

/// One reading of the runner's gx.state file.
struct VpodGamingState: Equatable {
    var enabled = false
    var paused = false
    var last = ""
    var slots: [String] = []
    var rewindFrames = 0
    var rewindBytes = 0
    var rewindSpanMs = 0
    var captureUs = 0

    static let empty = VpodGamingState()

    init() {}

    init?(text: String) {
        var kv: [String: String] = [:]
        for line in text.split(separator: "\n") {
            guard let i = line.firstIndex(of: "=") else { continue }
            kv[String(line[..<i])] = String(line[line.index(after: i)...])
        }
        guard kv["enabled"] != nil else { return nil }
        enabled = kv["enabled"] == "1"
        paused = kv["paused"] == "1"
        last = kv["last"] ?? ""
        slots = (kv["slots"] ?? "").split(separator: ",").map(String.init)
        rewindFrames = Int(kv["rewind_frames"] ?? "") ?? 0
        rewindBytes = Int(kv["rewind_bytes"] ?? "") ?? 0
        rewindSpanMs = Int(kv["rewind_span_ms"] ?? "") ?? 0
        captureUs = Int(kv["capture_us"] ?? "") ?? 0
    }

    /// Short status line for the Controls menu / overlay.
    var summary: String {
        var parts: [String] = []
        if paused { parts.append("Paused") }
        if rewindFrames > 0 {
            parts.append(String(format: "%.0fs rewind", Double(rewindSpanMs) / 1000.0))
        }
        return parts.joined(separator: " · ")
    }
}

enum VpodGamingCommand {
    /// Slots the runner accepts: lowercase [a-z0-9_-], at most 24 characters.
    static func validSlot(_ name: String) -> Bool {
        guard !name.isEmpty, name.count <= 24 else { return false }
        return name.unicodeScalars.allSatisfy {
            ($0.value >= 97 && $0.value <= 122) || ($0.value >= 48 && $0.value <= 57) ||
                $0.value == 45 || $0.value == 95
        }
    }

    static func line(seq: Int, verb: String, arg: String = "") -> String {
        arg.isEmpty ? "\(seq) \(verb)\n" : "\(seq) \(verb) \(arg)\n"
    }

    private static func normalizedDir(_ tmpDir: String) -> String {
        tmpDir.hasSuffix("/") ? tmpDir : tmpDir + "/"
    }

    /// Write one command via temp file + rename so the runner never sees half a line.
    @discardableResult
    static func send(_ verb: String, _ arg: String = "", to tmpDir: String, seq: Int) -> Int {
        let next = seq + 1
        let dir = normalizedDir(tmpDir)
        let tmp = dir + "gx.cmd.tmp"
        let dst = dir + "gx.cmd"
        try? FileManager.default.createDirectory(atPath: dir, withIntermediateDirectories: true)
        try? line(seq: next, verb: verb, arg: arg).write(toFile: tmp, atomically: false, encoding: .utf8)
        rename(tmp, dst)
        return next
    }

    static func readState(from tmpDir: String) -> VpodGamingState? {
        let dir = normalizedDir(tmpDir)
        guard let text = try? String(contentsOfFile: dir + "gx.state", encoding: .utf8) else { return nil }
        return VpodGamingState(text: text)
    }
}
