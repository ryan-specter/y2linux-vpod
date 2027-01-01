// NowPlayingCenter.swift: publishes the guest's Now Playing state to macOS
// (Control Center, the Lock Screen, media keys) through MediaPlayer, and
// forwards transport commands to the runner. The routing decision lives in
// NowPlaying.swift (wheel buttons when the app is active, Mikey remote in the
// background); this class is the thin MediaPlayer adapter.

import AppKit
import MediaPlayer

final class NowPlayingCenter {
    private(set) var model = NowPlayingModel()
    private var artwork: MPMediaItemArtwork?
    private var artworkPath = ""
    private var commandsRegistered = false
    /// Transport command from Control Center / media keys. Returns true when
    /// the runner accepted it.
    var onCommand: ((MediaCommand) -> Bool)?

    init() {
        registerCommands()
    }

    private func registerCommands() {
        guard !commandsRegistered else { return }
        commandsRegistered = true
        let center = MPRemoteCommandCenter.shared()
        center.playCommand.addTarget { [weak self] _ in self?.dispatch(.play) ?? .commandFailed }
        center.pauseCommand.addTarget { [weak self] _ in self?.dispatch(.pause) ?? .commandFailed }
        center.togglePlayPauseCommand.addTarget { [weak self] _ in self?.dispatch(.playPause) ?? .commandFailed }
        center.nextTrackCommand.addTarget { [weak self] _ in self?.dispatch(.next) ?? .commandFailed }
        center.previousTrackCommand.addTarget { [weak self] _ in self?.dispatch(.previous) ?? .commandFailed }
        center.stopCommand.addTarget { [weak self] _ in self?.dispatch(.stop) ?? .commandFailed }
        center.playCommand.isEnabled = true
        center.pauseCommand.isEnabled = true
        center.togglePlayPauseCommand.isEnabled = true
        center.nextTrackCommand.isEnabled = true
        center.previousTrackCommand.isEnabled = true
        center.stopCommand.isEnabled = true
        // The guest does not report playback position or accept a seek, so do
        // not advertise a scrubber that would snap back.
        center.changePlaybackPositionCommand.isEnabled = false
        center.skipForwardCommand.isEnabled = false
        center.skipBackwardCommand.isEnabled = false
    }

    private func dispatch(_ command: MediaCommand) -> MPRemoteCommandHandlerStatus {
        guard let onCommand else { return .noSuchContent }
        return onCommand(command) ? .success : .commandFailed
    }

    func setTrack(_ track: TrackMetadata?) {
        model.setTrack(track)
        publishIfChanged()
    }

    func setPlaying(_ playing: Bool) {
        model.setPlaying(playing)
        publishIfChanged()
    }

    func setActive(_ active: Bool) {
        model.setActive(active)
    }

    /// Repaint Control Center when the visible state changed.
    func publishIfChanged() {
        let snapshot = model
        let info = buildInfo(snapshot)
        let center = MPNowPlayingInfoCenter.default()
        if snapshot.shouldPublish {
            center.nowPlayingInfo = info
            center.playbackState = snapshot.playing ? .playing : .paused
        } else {
            center.nowPlayingInfo = nil
            center.playbackState = .stopped
        }
    }

    private func buildInfo(_ m: NowPlayingModel) -> [String: Any] {
        var info: [String: Any] = [
            MPMediaItemPropertyTitle: m.title,
            MPMediaItemPropertyArtist: m.artist,
            MPNowPlayingInfoPropertyPlaybackRate: m.playing ? 1.0 : 0.0,
            MPNowPlayingInfoPropertyDefaultPlaybackRate: 1.0,
            MPNowPlayingInfoPropertyElapsedPlaybackTime: 0.0,
        ]
        if !m.album.isEmpty { info[MPMediaItemPropertyAlbumTitle] = m.album }
        if m.duration > 0 { info[MPMediaItemPropertyPlaybackDuration] = m.duration }
        let path = m.artworkPath
        if !path.isEmpty {
            if artworkPath != path {
                artworkPath = path
                if let image = NSImage(contentsOfFile: path) {
                    artwork = MPMediaItemArtwork(boundsSize: image.size) { _ in image }
                } else {
                    artwork = nil
                }
            }
            if let artwork { info[MPMediaItemPropertyArtwork] = artwork }
        } else if artwork != nil {
            artwork = nil
            artworkPath = ""
        }
        return info
    }
}
