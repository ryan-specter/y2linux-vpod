// VpodPlay.swift: vPod Play — the games-only variety of vPod, compiled when
// the build sets VPOD_PLAY=1. The emulator, the RepriseOS guest and the disk
// contract are exactly the full Simulator's; what changes is the shell around
// the Classic:
//
//   - A focused home screen: installed click-wheel and RepriseOS homebrew
//     games with their icons, and one "Add More" tile that opens the ONE
//     combined catalog (vpod-install-ctl's two game catalogs merged into a
//     single list).
//   - Choosing a game stages the launch request and boots the guest straight
//     into it through the play-launcher RepriseOS extension; leaving the game
//     (the runner reports the guest dropping the game's window,
//     FRAMEOUT_EVENT_GAME_LIFE) ends the guest and returns here.
//   - No Library / Drive / onboarding / settings exposure: the app keeps its
//     own folder (~/Library/Application Support/vPod Play/) and gets to work.
//   - While a game runs, the HOST OS carries the Now Playing info
//     (MPNowPlayingInfoCenter), never the vPod guest.

import Cocoa
import MediaPlayer

#if VPOD_PLAY

let playExtensionId = "play-launcher"
let playDefaultsLastGame = "vpodplay.lastGame"

/// One installed game on the drive.
struct PlayGame {
    let id: String
    let name: String
    let version: String
    let icon: NSImage?
}

/// Host-side Now Playing for a running game: metadata + artwork on
/// MPNowPlayingInfoCenter, and only the play/pause remote command mapped to
/// the guest's Play/Pause key. Nothing here touches the guest audio path or
/// the runner — it observes and reports.
final class HostNowPlaying {
    private var active = false

    func activate(name: String, icon: NSImage?) {
        var info: [String: Any] = [
            MPMediaItemPropertyTitle: name,
            MPMediaItemPropertyArtist: "vPod Play",
            MPMediaItemPropertyMediaType: MPMediaType.any.rawValue,
        ]
        if let icon {
            info[MPMediaItemPropertyArtwork] = MPMediaItemArtwork(boundsSize: icon.size) { _ in icon }
        }
        MPNowPlayingInfoCenter.default().nowPlayingInfo = info
        guard !active else { return }
        active = true
        let center = MPRemoteCommandCenter.shared()
        center.togglePlayPauseCommand.isEnabled = true
        center.togglePlayPauseCommand.addTarget(self, handler: { [weak self] _ in
            self?.onTogglePause?()
            return .success
        })
        // Games are not tracks: do not claim seek or skip.
        center.nextTrackCommand.isEnabled = false
        center.previousTrackCommand.isEnabled = false
        center.changePlaybackPositionCommand.isEnabled = false
    }

    func deactivate() {
        MPNowPlayingInfoCenter.default().nowPlayingInfo = nil
        guard active else { return }
        active = false
        let center = MPRemoteCommandCenter.shared()
        center.togglePlayPauseCommand.removeTarget(self)
        center.togglePlayPauseCommand.isEnabled = false
    }

    var onTogglePause: (() -> Void)?
}

/// The focused home: a quiet dark surface with the games grid.
final class VpodPlayHomeView: NSView {
    var onPlay: ((PlayGame) -> Void)?
    var onAddMore: (() -> Void)?
    var statusText = "" { didSet { statusField.stringValue = statusText } }

    private let titleLabel = NSTextField(labelWithString: "vPod Play")
    private let statusField = NSTextField(labelWithString: "")
    private let scroll = NSScrollView()
    private let flow = FlowView()
    private var emptyCard: NSView?

    override init(frame: NSRect) {
        super.init(frame: frame)
        wantsLayer = true
        layer?.cornerRadius = chassisCorner
        layer?.masksToBounds = true

        let material = NSVisualEffectView()
        material.frame = bounds
        material.autoresizingMask = [.width, .height]
        material.material = .underWindowBackground
        material.blendingMode = .behindWindow
        material.state = .active
        material.wantsLayer = true
        addSubview(material)

        titleLabel.frame = NSRect(x: 28, y: bounds.height - 58, width: 200, height: 24)
        titleLabel.font = NSFont.systemFont(ofSize: 19, weight: .semibold)
        titleLabel.textColor = .labelColor
        titleLabel.autoresizingMask = .minYMargin
        addSubview(titleLabel)

        statusField.frame = NSRect(x: 28, y: bounds.height - 80, width: bounds.width - 56, height: 16)
        statusField.font = NSFont.systemFont(ofSize: 11)
        statusField.textColor = .secondaryLabelColor
        statusField.autoresizingMask = [.width, .minYMargin]
        addSubview(statusField)

        scroll.frame = NSRect(x: 16, y: 16, width: bounds.width - 32, height: bounds.height - 104)
        scroll.autoresizingMask = [.width, .height]
        scroll.hasVerticalScroller = true
        scroll.drawsBackground = false
        scroll.scrollerStyle = .overlay
        addSubview(scroll)
        scroll.documentView = flow
    }

    required init?(coder: NSCoder) { fatalError() }

    /// Rebuild the grid: one tile per installed game, then Add More.
    func render(games: [PlayGame]) {
        flow.clear()
        for game in games {
            let tile = PlayTileView(game: game)
            tile.onActivate = { [weak self] in self?.onPlay?(game) }
            flow.add(tile)
        }
        let add = AddMoreTileView()
        add.onActivate = { [weak self] in self?.onAddMore?() }
        flow.add(add)
        flow.setTilesWidth(bounds.width - 32 - 24)
        flow.layout()
        emptyCard?.removeFromSuperview()
        if games.isEmpty {
            emptyCard = makeEmptyCard()
            addSubview(emptyCard!)
        }
        scroll.documentView?.scrollPoint(.zero)
    }

    private func makeEmptyCard() -> NSView {
        let card = NSView(frame: NSRect(x: 24, y: bounds.height / 2 - 56, width: bounds.width - 48, height: 112))
        card.wantsLayer = true
        card.layer?.cornerRadius = 14
        card.layer?.backgroundColor = NSColor.quaternaryLabelColor.withAlphaComponent(0.14).cgColor
        let text = NSTextField(wrapLabelWithString: "No games yet.\nAdd games from the combined RepriseOS and click-wheel catalog.")
        text.frame = card.bounds.insetBy(dx: 18, dy: 16)
        text.autoresizingMask = [.width, .height]
        text.alignment = .center
        text.font = NSFont.systemFont(ofSize: 12)
        text.textColor = .secondaryLabelColor
        card.addSubview(text)
        return card
    }
}

/// A simple wrap-flow container: tiles left to right, wrapping, top-aligned.
final class FlowView: NSView {
    private var tiles: [NSView] = []
    private var width: CGFloat = 300

    func add(_ view: NSView) {
        tiles.append(view)
        addSubview(view)
    }

    func clear() {
        tiles.forEach { $0.removeFromSuperview() }
        tiles.removeAll()
    }

    func setTilesWidth(_ w: CGFloat) { width = w }

    override var isFlipped: Bool { true }

    func layout() {
        let tileW: CGFloat = 148, tileH: CGFloat = 176, gap: CGFloat = 12
        let perRow = max(1, Int((width + gap) / (tileW + gap)))
        var x: CGFloat = 0, y: CGFloat = 0, row = 0, col = 0
        for tile in tiles {
            if col == perRow { col = 0; row += 1 }
            x = CGFloat(col) * (tileW + gap)
            y = CGFloat(row) * (tileH + gap)
            tile.frame = NSRect(x: x, y: y, width: tileW, height: tileH)
            col += 1
        }
        let rows = CGFloat(row + 1)
        frame = NSRect(x: 0, y: 0, width: width + 24, height: max(rows * (tileH + gap) - gap + 8, 40))
    }
}

/// A game tile: the bundle's artwork (or a neutral placeholder), the name.
final class PlayTileView: NSView {
    var onActivate: (() -> Void)?

    init(game: PlayGame) {
        super.init(frame: .zero)
        wantsLayer = true
        layer?.cornerRadius = 12
        layer?.backgroundColor = NSColor.quaternaryLabelColor.withAlphaComponent(0.10).cgColor

        let art = NSImageView(frame: NSRect(x: 8, y: 8, width: 132, height: 99))
        art.autoresizingMask = [.width]
        art.imageScaling = .scaleProportionallyUpOrDown
        if let icon = game.icon {
            art.image = icon
        } else {
            art.image = NSImage(size: NSSize(width: 132, height: 99), flipped: false) { rect in
                NSColor.systemGray.withAlphaComponent(0.28).setFill()
                NSBezierPath(roundedRect: rect, xRadius: 8, yRadius: 8).fill()
                return true
            }
        }
        art.wantsLayer = true
        art.layer?.cornerRadius = 8
        art.layer?.masksToBounds = true
        addSubview(art)

        let name = NSTextField(wrapLabelWithString: game.name)
        name.frame = NSRect(x: 8, y: 118, width: 132, height: 40)
        name.font = NSFont.systemFont(ofSize: 11.5, weight: .medium)
        name.textColor = .labelColor
        addSubview(name)

        let version = NSTextField(labelWithString: game.version.isEmpty ? "game" : "v\(game.version)")
        version.frame = NSRect(x: 8, y: 158, width: 132, height: 13)
        version.font = NSFont.systemFont(ofSize: 9.5)
        version.textColor = .tertiaryLabelColor
        addSubview(version)
        toolTip = "Play \(game.name)"
    }

    required init?(coder: NSCoder) { fatalError() }

    override func mouseDown(with event: NSEvent) {
        layer?.backgroundColor = NSColor.quaternaryLabelColor.withAlphaComponent(0.22).cgColor
    }

    override func mouseUp(with event: NSEvent) {
        layer?.backgroundColor = NSColor.quaternaryLabelColor.withAlphaComponent(0.10).cgColor
        let point = convert(event.locationInWindow, from: nil)
        if bounds.contains(point) { onActivate?() }
    }
}

/// The Add More tile: a dashed quiet affordance, not an accent button.
final class AddMoreTileView: NSView {
    var onActivate: (() -> Void)?

    init() {
        super.init(frame: .zero)
        wantsLayer = true
        layer?.cornerRadius = 12

        let plus = NSImageView(frame: NSRect(x: 60, y: 56, width: 28, height: 28))
        plus.image = NSImage(systemSymbolName: "plus", accessibilityDescription: "Add More")?
            .withSymbolConfiguration(NSImage.SymbolConfiguration(pointSize: 20, weight: .light))
        plus.contentTintColor = .secondaryLabelColor
        plus.autoresizingMask = [.minXMargin, .maxXMargin]
        addSubview(plus)

        let name = NSTextField(labelWithString: "Add More")
        name.frame = NSRect(x: 0, y: 118, width: 148, height: 17)
        name.alignment = .center
        name.font = NSFont.systemFont(ofSize: 11.5, weight: .medium)
        name.textColor = .secondaryLabelColor
        addSubview(name)
        toolTip = "Browse the combined games catalog"
    }

    required init?(coder: NSCoder) { fatalError() }

    override func draw(_ dirtyRect: NSRect) {
        super.draw(dirtyRect)
        let path = NSBezierPath(roundedRect: bounds.insetBy(dx: 1, dy: 1), xRadius: 12, yRadius: 12)
        path.setLineDash(NSMakePoint(4, 4), count: 2, phase: 0)
        NSColor.separatorColor.setStroke()
        path.lineWidth = 1
        path.stroke()
    }

    override func mouseUp(with event: NSEvent) {
        let point = convert(event.locationInWindow, from: nil)
        if bounds.contains(point) { onActivate?() }
    }
}

/// The vPod Play controller: owns the home screen, the launch contract and
/// the Now Playing session. The AppDelegate wires it in a VPOD_PLAY build.
final class VpodPlayController: NSObject {
    private unowned let bridge: RunnerBridge
    private unowned let window: NSWindow
    private unowned let hardware: IPodHardwareView
    private unowned let topBar: SimulatorTopBar
    private unowned let root: NSView

    let homeView: VpodPlayHomeView
    private let nowPlaying = HostNowPlaying()
    private var games: [PlayGame] = []
    private var showingGame = false
    /// The game the host staged a launch request for on the current boot.
    private var requestedId: String?
    private var installSubject: String?

    init(bridge: RunnerBridge, window: NSWindow, hardware: IPodHardwareView,
         topBar: SimulatorTopBar, root: NSView) {
        self.bridge = bridge
        self.window = window
        self.hardware = hardware
        self.topBar = topBar
        self.root = root
        homeView = VpodPlayHomeView(frame: hardware.frame)
        super.init()
        homeView.onPlay = { [weak self] game in self?.play(game: game) }
        homeView.onAddMore = { [weak self] in self?.showCombinedCatalog() }
        nowPlaying.onTogglePause = { [weak self] in self?.bridge.press("P") }
    }

    /// Called by the AppDelegate after the views exist: installs the home,
    /// hides the full-Simulator controls, and boots into the last game.
    func install() {
        homeView.isHidden = false
        root.addSubview(homeView, positioned: .above, relativeTo: hardware)
        topBar.systemBtn.isHidden = true
        topBar.getMoreBtn.isHidden = true
        topBar.driveBtn.isHidden = true
        topBar.settingsBtn.isHidden = true
        refreshInstalledGames()
        bootLastGame()
    }

    // MARK: - Installed games

    /// Games on the drive: one bundle per folder under Reprise/Games, named
    /// by its Manifest.plist (Name, GUID, Version), with the iTunes artwork
    /// when the bundle carries it.
    private func scanInstalledGames() -> [PlayGame] {
        let dir = bridge.diskPath + "/Reprise/Games"
        guard let folders = try? FileManager.default.contentsOfDirectory(atPath: dir) else { return [] }
        var found: [PlayGame] = []
        for folder in folders.sorted() {
            let manifestPath = dir + "/" + folder + "/Manifest.plist"
            guard let data = FileManager.default.contents(atPath: manifestPath),
                  let plist = try? PropertyListSerialization.propertyList(from: data, format: nil) as? [String: Any]
            else { continue }
            let name = (plist["Name"] as? String) ?? folder
            let version = (plist["Version"] as? String) ?? ""
            var icon: NSImage?
            let artwork = dir + "/" + folder + "/iTunesArtwork"
            if let img = NSImage(contentsOfFile: artwork) { icon = img }
            if icon == nil, let assets = try? FileManager.default.contentsOfDirectory(atPath: dir + "/" + folder + "/assets") {
                for file in assets where file.lowercased().hasSuffix(".png") {
                    if let img = NSImage(contentsOfFile: dir + "/" + folder + "/assets/" + file) {
                        icon = img
                        break
                    }
                }
            }
            found.append(PlayGame(id: folder, name: name, version: version, icon: icon))
        }
        return found
    }

    func refreshInstalledGames() {
        games = scanInstalledGames()
        homeView.render(games: games)
    }

    // MARK: - Boot and launch

    /// The request file the play-launcher extension reads at boot. The
    /// extension deletes it after the attempt, so every boot is one launch.
    private func stageLaunchRequest(_ id: String) {
        let dir = bridge.diskPath + "/Reprise/Data/Extensions/" + playExtensionId
        try? FileManager.default.createDirectory(atPath: dir, withIntermediateDirectories: true)
        try? (id + "\n").write(toFile: dir + "/request", atomically: true, encoding: .utf8)
    }

    /// Copy the launcher extension onto the drive once; the runner's seeding
    /// keeps user-installed extensions, so this is an install, not a seed.
    private func installLauncherExtensionOnce() {
        let dst = bridge.diskPath + "/Reprise/Extensions/" + playExtensionId + ".rvx"
        guard !FileManager.default.fileExists(atPath: dst) else { return }
        let src = env("VPOD_PLAY_RVX", Bundle.main.resourceURL?
            .appendingPathComponent("vpod/platform/macos/.build/" + playExtensionId + ".rvx").path ?? "")
        guard !src.isEmpty, FileManager.default.fileExists(atPath: src) else { return }
        try? FileManager.default.createDirectory(atPath: bridge.diskPath + "/Reprise/Extensions",
                                                 withIntermediateDirectories: true)
        try? FileManager.default.copyItem(atPath: src, toPath: dst)
    }

    private func bootLastGame() {
        installLauncherExtensionOnce()
        if let last = UserDefaults.standard.string(forKey: playDefaultsLastGame),
           games.contains(where: { $0.id == last }) {
            requestedId = last
            stageLaunchRequest(last)
        }
        bridge.start()
    }

    /// Play a game: stage its request and boot the guest straight into it.
    func play(game: PlayGame) {
        guard !bridge.isDriveMounted else {
            homeView.statusText = "Unmount the drive in Finder to play."
            return
        }
        requestedId = game.id
        UserDefaults.standard.set(game.id, forKey: playDefaultsLastGame)
        stageLaunchRequest(game.id)
        installLauncherExtensionOnce()
        homeView.statusText = "Starting \(game.name)…"
        if bridge.isRunning {
            bridge.restart()
        } else {
            bridge.start()
        }
    }

    // MARK: - Combined catalog (Add More)

    /// ONE combined list: the homebrew games catalog and the click-wheel
    /// games catalog merged alphabetically, from vpod-install-ctl's rows.
    private func showCombinedCatalog() {
        bridge.fetchCatalog { [weak self] rows in
            guard let self else { return }
            let gameRows = rows
                .filter { $0[0] == "game" || $0[0] == "clickwheel" }
                .sorted { $0[2].localizedCaseInsensitiveCompare($1[2]) == .orderedAscending }
            guard !gameRows.isEmpty else {
                self.homeView.statusText = "The catalog is empty — check the network connection."
                return
            }
            let menu = NSMenu(title: "Add More Games")
            menu.addItem(withTitle: "Choose a game to install", action: nil, keyEquivalent: "")
            for row in gameRows {
                let item = NSMenuItem(title: "\(row[2])  \(row[3])", action: #selector(self.catalogChosen(_:)), keyEquivalent: "")
                item.target = self
                item.representedObject = row
                item.state = row[5] == "installed" ? .on : .off
                menu.addItem(item)
            }
            menu.popUp(positioning: nil, at: NSPoint(x: self.homeView.bounds.midX, y: 24), in: self.homeView)
        }
    }

    @objc private func catalogChosen(_ sender: NSMenuItem) {
        guard let row = sender.representedObject as? [String] else { return }
        // The before-notice is an ask per the restart-notice contract: the
        // user can decline before anything is downloaded or restarted.
        let notice = RestartNotice(kind: RestartNoticeKind(catalogKind: row[0], remove: false),
                                   subjects: [row[2]], phase: .before)
        let alert = NSAlert()
        alert.messageText = notice.beforeTitle()
        alert.informativeText = notice.beforeBody()
        alert.addButton(withTitle: notice.beforeConfirmButton())
        alert.addButton(withTitle: "Not Now")
        alert.beginSheetModal(for: window) { [weak self] reply in
            guard reply == .alertFirstButtonReturn else { return }
            self?.installFromCatalog(row: row)
        }
    }

    private func installFromCatalog(row: [String]) {
        let kind = row[0], id = row[1], name = row[2]
        installSubject = name
        homeView.statusText = "Downloading \(name)…"
        // Stage the launch request BEFORE the apply so the guest boots into
        // the new game once the install's own restart lands.
        requestedId = id
        UserDefaults.standard.set(id, forKey: playDefaultsLastGame)
        stageLaunchRequest(id)
        installLauncherExtensionOnce()
        bridge.changeCatalogItem(kind: kind, id: id, remove: false, subjects: [name]) { [weak self] res in
            guard let self else { return }
            if !res.ok {
                self.requestedId = nil
                self.installSubject = nil
                let why = res.message.replacingOccurrences(of: "error\t", with: "")
                self.homeView.statusText = "Could not install \(name): \(why)"
                self.refreshInstalledGames()
            }
        }
    }

    // MARK: - Runner events (wired from the AppDelegate)

    func frameArrived() {
        guard !showingGame else { return }
        // First frames of a boot that carries a launch request: the game
        // comes up on its own; show the Classic while it runs.
        if requestedId != nil {
            showGame(playing: true)
        }
    }

    func gameLife(_ started: Bool) {
        if started {
            showGame(playing: true)
            if let id = requestedId, let game = games.first(where: { $0.id == id }) ?? game(named: id) {
                nowPlaying.activate(name: game.name, icon: game.icon)
            } else if let id = requestedId {
                nowPlaying.activate(name: id, icon: nil)
            }
            homeView.statusText = ""
        } else {
            // The guest left the game: end the guest and return to the home.
            nowPlaying.deactivate()
            requestedId = nil
            bridge.stop()
            showGame(playing: false)
            refreshInstalledGames()
        }
    }

    func status(_ text: String) {
        if !showingGame { homeView.statusText = text }
    }

    private func game(named id: String) -> PlayGame? {
        games.first(where: { $0.id == id })
    }

    private func showGame(playing: Bool) {
        guard showingGame != playing else { return }
        showingGame = playing
        hardware.isHidden = !playing
        homeView.isHidden = playing
        if !playing { refreshInstalledGames() }
    }
}

#endif
