// CarPlay simulated iPod Classic dock head-unit broker and scene delegate.
//
// Models the Classic dock browse hierarchy (Playlists, Artists, Albums, Songs,
// Now Playing) in pure Swift so it type-checks and unit-tests on macOS, while
// gating CarPlay template wiring cleanly behind `#if canImport(CarPlay)`.

import Foundation

#if canImport(CarPlay) && canImport(UIKit)
import CarPlay
import UIKit
#endif

public struct VpodCarPlayTrack: Equatable {
    public let id: String
    public let title: String
    public let artist: String
    public let album: String
    public let durationSeconds: Double

    public init(id: String,
                title: String,
                artist: String,
                album: String,
                durationSeconds: Double = 0) {
        self.id = id
        self.title = title
        self.artist = artist
        self.album = album
        self.durationSeconds = durationSeconds
    }
}

public enum VpodCarPlayCategory: String, CaseIterable {
    case playlists = "Playlists"
    case artists = "Artists"
    case albums = "Albums"
    case songs = "Songs"
    case nowPlaying = "Now Playing"
}

/// Simulated iPod Classic dock head-unit broker shared between the CarPlay
/// scene delegate and the runner/media session.
public final class VpodCarPlayDockBroker {
    public let mediaSession: VpodMediaSessionBridge
    public private(set) var tracks: [VpodCarPlayTrack]
    public private(set) var selectedTrackId: String?
    public var onSelectTrack: ((VpodCarPlayTrack) -> Void)?

    public init(mediaSession: VpodMediaSessionBridge,
                tracks: [VpodCarPlayTrack] = []) {
        self.mediaSession = mediaSession
        self.tracks = tracks
    }

    public func updateLibrary(_ newTracks: [VpodCarPlayTrack]) {
        tracks = newTracks
    }

    public func rootCategories() -> [VpodCarPlayCategory] {
        VpodCarPlayCategory.allCases
    }

    public func selectTrack(id: String) -> VpodCarPlayTrack? {
        guard let track = tracks.first(where: { $0.id == id }) else { return nil }
        selectedTrackId = track.id
        mediaSession.updateNowPlaying(VpodNowPlayingMetadata(
            title: track.title,
            artist: track.artist,
            album: track.album,
            durationSeconds: track.durationSeconds,
            elapsedSeconds: 0,
            isPlaying: true
        ))
        mediaSession.dispatch(.play)
        onSelectTrack?(track)
        return track
    }
}

#if canImport(CarPlay) && canImport(UIKit)
@available(iOS 14.0, *)
public final class VpodCarPlaySceneDelegate: UIResponder, CPTemplateApplicationSceneDelegate {
    private var interfaceController: CPInterfaceController?
    public var broker: VpodCarPlayDockBroker?

    public func templateApplicationScene(_ templateApplicationScene: CPTemplateApplicationScene,
                                         didConnect interfaceController: CPInterfaceController) {
        self.interfaceController = interfaceController
        let root = makeRootListTemplate()
        interfaceController.setRootTemplate(root, animated: true, completion: nil)
    }

    public func templateApplicationScene(_ templateApplicationScene: CPTemplateApplicationScene,
                                         didDisconnectInterfaceController interfaceController: CPInterfaceController) {
        self.interfaceController = nil
    }

    private func makeRootListTemplate() -> CPListTemplate {
        let title = VpodBuildFlavour.fromEnvironment().displayName
        let categories = broker?.rootCategories() ?? VpodCarPlayCategory.allCases
        let items: [CPListItem] = categories.map { category in
            let item = CPListItem(text: category.rawValue, detailText: nil)
            item.handler = { [weak self] _, completion in
                self?.openCategory(category)
                completion()
            }
            return item
        }
        return CPListTemplate(title: title, sections: [CPListSection(items: items)])
    }

    private func openCategory(_ category: VpodCarPlayCategory) {
        guard let controller = interfaceController else { return }
        if category == .nowPlaying {
            controller.pushTemplate(CPNowPlayingTemplate.shared, animated: true, completion: nil)
            return
        }
        let tracks = broker?.tracks ?? []
        let items: [CPListItem] = tracks.map { track in
            let item = CPListItem(text: track.title, detailText: "\(track.artist) - \(track.album)")
            item.handler = { [weak self] _, completion in
                _ = self?.broker?.selectTrack(id: track.id)
                controller.pushTemplate(CPNowPlayingTemplate.shared, animated: true, completion: nil)
                completion()
            }
            return item
        }
        let list = CPListTemplate(title: category.rawValue, sections: [CPListSection(items: items)])
        controller.pushTemplate(list, animated: true, completion: nil)
    }
}
#endif
