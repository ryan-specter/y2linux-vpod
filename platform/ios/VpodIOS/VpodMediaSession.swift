// MPNowPlayingInfoCenter / MPRemoteCommandCenter -> Mikey remote bridge,
// AVAudioSession playback configuration, and phone brightness/volume wiring
// for the iOS vPod host.
//
// Platform imports are gated with `#if canImport(...)` so the shared Mikey
// command mapping and state logic type-check and unit-test cleanly on macOS.

import Foundation

#if canImport(MediaPlayer)
import MediaPlayer
#endif
#if canImport(AVFoundation)
import AVFoundation
#endif
#if canImport(UIKit)
import UIKit
#endif

public enum VpodMikeyCommand: Equatable {
    case play
    case pause
    case togglePlayPause
    case nextTrack
    case previousTrack
    case skipForward
    case skipBackward
    case volumeUp
    case volumeDown

    /// Translates a Lock Screen / Control Center / CarPlay / AirPods command
    /// into the Classic runner's press + release key-byte pair (Mikey remote).
    public var keyBytes: [UInt8] {
        switch self {
        case .play, .pause, .togglePlayPause:
            return [VpodKeyByte.playDown, VpodKeyByte.playUp]
        case .nextTrack, .skipForward:
            return [VpodKeyByte.rightDown, VpodKeyByte.rightUp]
        case .previousTrack, .skipBackward:
            return [VpodKeyByte.leftDown, VpodKeyByte.leftUp]
        case .volumeUp:
            return [VpodKeyByte.volumeUpDown, VpodKeyByte.volumeUpUp]
        case .volumeDown:
            return [VpodKeyByte.volumeDownDown, VpodKeyByte.volumeDownUp]
        }
    }
}

public struct VpodNowPlayingMetadata: Equatable {
    public var title: String
    public var artist: String
    public var album: String
    public var durationSeconds: Double
    public var elapsedSeconds: Double
    public var isPlaying: Bool

    public init(title: String = "vPod",
                artist: String = "",
                album: String = "",
                durationSeconds: Double = 0,
                elapsedSeconds: Double = 0,
                isPlaying: Bool = false) {
        self.title = title
        self.artist = artist
        self.album = album
        self.durationSeconds = durationSeconds
        self.elapsedSeconds = elapsedSeconds
        self.isPlaying = isPlaying
    }
}

/// Bridges iOS system media controls (Now Playing, Lock Screen, AirPods,
/// CarPlay) to the shared runner stdin key-byte pipe, and applies iOS
/// EVENT_BACKLIGHT brightness + AVAudioSession playback volume.
public final class VpodMediaSessionBridge {
    public typealias KeySink = ([UInt8]) -> Void

    private let keySink: KeySink
    public private(set) var nowPlaying = VpodNowPlayingMetadata()
    public private(set) var isActive = false
    public private(set) var lastAppliedBrightness: Double = 1.0
    public private(set) var lastAppliedGain: Float = 1.0

    public init(keySink: @escaping KeySink) {
        self.keySink = keySink
    }

    @discardableResult
    public func dispatch(_ command: VpodMikeyCommand) -> [UInt8] {
        let bytes = command.keyBytes
        keySink(bytes)
        switch command {
        case .play: nowPlaying.isPlaying = true
        case .pause: nowPlaying.isPlaying = false
        case .togglePlayPause: nowPlaying.isPlaying.toggle()
        default: break
        }
        pushNowPlayingInfo()
        return bytes
    }

    public func updateNowPlaying(_ metadata: VpodNowPlayingMetadata) {
        nowPlaying = metadata
        pushNowPlayingInfo()
    }

    public func setPlaying(_ playing: Bool) {
        nowPlaying.isPlaying = playing
        pushNowPlayingInfo()
    }

    /// Reads line 1 of `$RUNNER_TMP/nowplaying` (volume-relative path) and
    /// publishes track metadata (clean filename fallback when tags are absent).
    public func updateNowPlaying(fromTrackFile path: String, driveURL: URL) {
        guard let raw = try? String(contentsOfFile: path, encoding: .utf8) else { return }
        let line = raw.split(separator: "\n", maxSplits: 1).first.map(String.init)?
            .trimmingCharacters(in: .whitespacesAndNewlines) ?? ""
        guard !line.isEmpty else { return }
        let rel = line.hasPrefix("/") ? String(line.dropFirst()) : line
        let stem = ((rel as NSString).lastPathComponent as NSString).deletingPathExtension
        var meta = VpodNowPlayingMetadata(title: stem.isEmpty ? "vPod" : stem,
                                          artist: "", album: "",
                                          durationSeconds: 0, elapsedSeconds: 0,
                                          isPlaying: nowPlaying.isPlaying)
        #if canImport(AVFoundation) && os(iOS)
        let fileURL = driveURL.appendingPathComponent(rel)
        if FileManager.default.fileExists(atPath: fileURL.path) {
            let asset = AVURLAsset(url: fileURL)
            meta.durationSeconds = max(0, CMTimeGetSeconds(asset.duration))
            for item in asset.commonMetadata {
                guard let key = item.commonKey?.rawValue, let val = item.stringValue, !val.isEmpty else { continue }
                switch key {
                case "title": meta.title = val
                case "artist": meta.artist = val
                case "albumName": meta.album = val
                default: break
                }
            }
        }
        #endif
        updateNowPlaying(meta)
    }

    public func applyBacklightAndVolume(from input: VpodInput) {
        lastAppliedBrightness = input.backlight.hostScreenBrightness
        lastAppliedGain = input.audioGain
        // VpodHostViewController applies it to its own scene's screen.
    }

    public func activate() {
        isActive = true
        #if canImport(AVFoundation) && os(iOS)
        let session = AVAudioSession.sharedInstance()
        try? session.setCategory(.playback, mode: .default, options: [])
        try? session.setActive(true)
        #endif
        #if canImport(MediaPlayer) && os(iOS)
        let center = MPRemoteCommandCenter.shared()
        center.playCommand.isEnabled = true
        center.pauseCommand.isEnabled = true
        center.togglePlayPauseCommand.isEnabled = true
        center.nextTrackCommand.isEnabled = true
        center.previousTrackCommand.isEnabled = true

        center.playCommand.addTarget { [weak self] _ in
            self?.dispatch(.play)
            return .success
        }
        center.pauseCommand.addTarget { [weak self] _ in
            self?.dispatch(.pause)
            return .success
        }
        center.togglePlayPauseCommand.addTarget { [weak self] _ in
            self?.dispatch(.togglePlayPause)
            return .success
        }
        center.nextTrackCommand.addTarget { [weak self] _ in
            self?.dispatch(.nextTrack)
            return .success
        }
        center.previousTrackCommand.addTarget { [weak self] _ in
            self?.dispatch(.previousTrack)
            return .success
        }
        #endif
        pushNowPlayingInfo()
    }

    public func deactivate() {
        isActive = false
        #if canImport(MediaPlayer) && os(iOS)
        let center = MPRemoteCommandCenter.shared()
        center.playCommand.removeTarget(nil)
        center.pauseCommand.removeTarget(nil)
        center.togglePlayPauseCommand.removeTarget(nil)
        center.nextTrackCommand.removeTarget(nil)
        center.previousTrackCommand.removeTarget(nil)
        MPNowPlayingInfoCenter.default().nowPlayingInfo = nil
        #endif
        #if canImport(AVFoundation) && os(iOS)
        try? AVAudioSession.sharedInstance().setActive(false, options: .notifyOthersOnDeactivation)
        #endif
    }

    private func pushNowPlayingInfo() {
        #if canImport(MediaPlayer) && os(iOS)
        var info: [String: Any] = [
            MPMediaItemPropertyTitle: nowPlaying.title,
            MPMediaItemPropertyArtist: nowPlaying.artist,
            MPMediaItemPropertyAlbumTitle: nowPlaying.album,
            MPNowPlayingInfoPropertyElapsedPlaybackTime: nowPlaying.elapsedSeconds,
            MPNowPlayingInfoPropertyPlaybackRate: nowPlaying.isPlaying ? 1.0 : 0.0
        ]
        if nowPlaying.durationSeconds > 0 {
            info[MPMediaItemPropertyPlaybackDuration] = nowPlaying.durationSeconds
        }
        MPNowPlayingInfoCenter.default().nowPlayingInfo = info
        #endif
    }
}
