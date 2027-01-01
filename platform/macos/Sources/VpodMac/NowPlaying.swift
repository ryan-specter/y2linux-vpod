// NowPlaying.swift: the shared media-integration logic (docs/MEDIA-INTEGRATION.md),
// kept free of AppKit/MediaPlayer so test-media.swift can check it directly.
//
// - GuestVolume: the guest reports its listener volume as attenuation in cB
//   (FRAMEOUT_EVENT_VOLUME; 0xffff = mute). The guest's own level is linear
//   amplitude 0...256, so its bar percentage is 10^(-cb/2000); the host slider
//   shows that level and drives the guest with the Mikey volume keys V/N,
//   which move the guest level two steps per press.
// - MediaKeys: foreground/active transport commands are Click Wheel button
//   presses (P/F/B); background commands use the Mikey inline-remote signal
//   (center click K for play/pause). The chip has no next/previous channels,
//   so those stay wheel buttons; see the contract for the reason.
// - TrackMetadata / NowPlayingModel: what the helper reads from the drive's
//   iTunesDB + ArtworkDB, and the vPod fallback when the guest has no metadata.

import Foundation

enum GuestVolume {
    static let mute: UInt32 = 0xffff
    static let maxLevel = 256
    static let stepPerPress = 2

    /// The guest's level as the 0...1 the host slider shows: 0 at mute,
    /// 10^(-cb/2000) otherwise (the guest level is amplitude-linear 0...256).
    static func percent(leftCb: UInt32) -> Double {
        if leftCb == mute { return 0 }
        if leftCb == 0 { return 1 }
        let p = pow(10.0, -Double(leftCb) / 2000.0)
        return max(0, min(1, p))
    }

    /// The guest's level 0...256 for a reported attenuation.
    static func level(leftCb: UInt32) -> Int {
        Int((percent(leftCb: leftCb) * Double(maxLevel)).rounded())
    }

    /// The level 0...256 for a slider percentage.
    static func targetLevel(percent: Double) -> Int {
        Int((max(0, min(1, percent)) * Double(maxLevel)).rounded())
    }

    /// Which way the closed-loop volume control steps toward the slider target.
    /// The guest moves two levels per press, so stop within one level.
    static func step(fromCb: UInt32, toPercent percent: Double) -> VolumeStep {
        let diff = targetLevel(percent: percent) - level(leftCb: fromCb)
        if diff >= stepPerPress { return .up }
        if diff <= -stepPerPress { return .down }
        return .none
    }

    /// How many presses a move takes (for the tests and the contract table).
    static func presses(fromCb: UInt32, toPercent percent: Double) -> (up: Int, down: Int) {
        let diff = targetLevel(percent: percent) - level(leftCb: fromCb)
        let n = (abs(diff) + stepPerPress - 1) / stepPerPress
        return diff > 0 ? (n, 0) : diff < 0 ? (0, n) : (0, 0)
    }

    /// The two runner bytes of one volume-key click: press then release.
    static func keyBytes(up: Bool) -> [UInt8] {
        Array((up ? "Vv" : "Nn").utf8)
    }
}

enum VolumeStep: Equatable {
    case up, down, none
}

enum MediaCommand: String, CaseIterable {
    case play, pause, playPause, next, previous, stop
}

enum MediaRoute: String {
    case wheel, mikey
}

enum MediaKeyAction: Equatable {
    /// A Click Wheel button: press byte then its release after the delay.
    case press(String, releaseDelay: Double)
    /// A complete Mikey inline-remote signal (the center click is one byte).
    case raw(String)
    case none
}

enum MediaKeys {
    /// Active (foreground, interacted with) -> Click Wheel buttons; background
    /// -> the Mikey inline-remote signal for play/pause.
    static func route(active: Bool) -> MediaRoute { active ? .wheel : .mikey }

    static func action(for command: MediaCommand, active: Bool, playing: Bool) -> MediaKeyAction {
        switch command {
        case .play:
            return playing ? .none : playPause(active: active)
        case .pause, .stop:
            return playing ? playPause(active: active) : .none
        case .playPause:
            return playPause(active: active)
        case .next:
            // The Mikey chip carries center and volume only (no next/previous
            // register), so track skip is the wheel Next button either way.
            return .press("F", releaseDelay: 0.085)
        case .previous:
            return .press("B", releaseDelay: 0.085)
        }
    }

    private static func playPause(active: Bool) -> MediaKeyAction {
        active ? .press("P", releaseDelay: 0.085) : .raw("K")
    }
}

/// One track's metadata from the drive's own database (vpod-media-ctl JSON).
struct TrackMetadata: Equatable, Decodable {
    var ok: Bool = false
    var title: String = ""
    var artist: String = ""
    var album: String = ""
    var genre: String = ""
    var durationMs: Int = 0
    var trackPath: String = ""
    var artworkPath: String = ""

    enum CodingKeys: String, CodingKey {
        case ok, title, artist, album, genre
        case durationMs = "duration_ms"
        case trackPath = "track_path"
        case artworkPath = "artwork"
    }

    init() {}

    init(from decoder: Decoder) throws {
        let c = try decoder.container(keyedBy: CodingKeys.self)
        ok = (try? c.decode(Bool.self, forKey: .ok)) ?? false
        title = (try? c.decode(String.self, forKey: .title)) ?? ""
        artist = (try? c.decode(String.self, forKey: .artist)) ?? ""
        album = (try? c.decode(String.self, forKey: .album)) ?? ""
        genre = (try? c.decode(String.self, forKey: .genre)) ?? ""
        durationMs = (try? c.decode(Int.self, forKey: .durationMs)) ?? 0
        trackPath = (try? c.decode(String.self, forKey: .trackPath)) ?? ""
        artworkPath = (try? c.decode(String.self, forKey: .artworkPath)) ?? ""
    }

    static func parse(_ data: Data) -> TrackMetadata? {
        try? JSONDecoder().decode(TrackMetadata.self, from: data)
    }
}

/// What Control Center / the Lock Screen should show right now.
struct NowPlayingModel: Equatable {
    static let fallbackTitle = "vPod"
    static let fallbackArtist = "vPod Play"

    private(set) var track: TrackMetadata?
    private(set) var playing = false
    private(set) var active = true

    var hasMetadata: Bool {
        guard let t = track else { return false }
        return t.ok && !t.title.isEmpty
    }

    var title: String { hasMetadata ? track!.title : Self.fallbackTitle }
    var artist: String {
        guard hasMetadata else { return playing ? Self.fallbackArtist : "" }
        return track!.artist
    }
    var album: String { hasMetadata ? track!.album : "" }
    var duration: TimeInterval { hasMetadata ? Double(max(0, track!.durationMs)) / 1000.0 : 0 }
    var artworkPath: String { hasMetadata ? track!.artworkPath : "" }

    /// Publish while the guest plays or a track is known; clear otherwise.
    var shouldPublish: Bool { playing || hasMetadata }

    mutating func setTrack(_ t: TrackMetadata?) { track = t }
    mutating func setPlaying(_ p: Bool) { playing = p }
    mutating func setActive(_ a: Bool) { active = a }

    /// The metadata changed in a way Control Center must repaint.
    func differsVisibly(from other: NowPlayingModel) -> Bool {
        title != other.title || artist != other.artist || album != other.album ||
            playing != other.playing || artworkPath != other.artworkPath ||
            duration != other.duration || shouldPublish != other.shouldPublish
    }
}

extension Notification.Name {
    /// Posted on the main queue when FRAMEOUT_EVENT_VOLUME changes the guest's
    /// volume; the Audio popover mirrors it.
    static let vpodGuestVolumeChanged = Notification.Name("vpodGuestVolumeChanged")
}
