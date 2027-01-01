// GamingExtras: the macOS host side of the shared "Gaming Extras" capability
// (docs/GAMING-EXTRAS.md): save states, pause and rewind for the Classic
// guest. The setting is persisted here; the runner reads the slot folder and
// receives one command per atomically renamed file, then reports its state.

import Foundation

enum GamingExtrasSettings {
    static let key = "vpod.gamingExtras"

    /// Default: ON in vPod Play (the games variety), OFF in regular vPod
    /// until the person enables it.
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
struct GamingState: Equatable {
    var enabled = false
    var paused = false
    var last = ""
    var slots: [String] = []
    var rewindFrames = 0
    var rewindBytes = 0
    var rewindSpanMs = 0
    var captureUs = 0

    static let empty = GamingState()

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

    /// "Paused · 12 s rewind" style one-liner for the status bar.
    var summary: String {
        var parts: [String] = []
        if paused { parts.append("Paused") }
        if rewindFrames > 0 {
            let seconds = Double(rewindSpanMs) / 1000.0
            parts.append(String(format: "%.0fs rewind", seconds))
        }
        return parts.joined(separator: " · ")
    }
}

enum GamingCommand {
    /// Slots the runner accepts: a lowercase name of [a-z0-9_-], at most 24.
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

    /// Write one command into the runner's control file. The file is written
    /// under a temporary name and renamed into place so the runner never
    /// reads half a command. Returns the new sequence number.
    @discardableResult
    static func send(_ verb: String, _ arg: String = "", to tmpDir: String, seq: Int) -> Int {
        let next = seq + 1
        let tmp = tmpDir + "gx.cmd.tmp"
        let dst = tmpDir + "gx.cmd"
        try? line(seq: next, verb: verb, arg: arg).write(toFile: tmp, atomically: false, encoding: .utf8)
        rename(tmp, dst)
        return next
    }

    static func readState(from tmpDir: String) -> GamingState? {
        guard let text = try? String(contentsOfFile: tmpDir + "gx.state", encoding: .utf8) else { return nil }
        return GamingState(text: text)
    }
}
