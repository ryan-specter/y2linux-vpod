// VpodPlay.swift: vPod Play — the games-only variety of vPod, compiled when
// the build sets VPOD_PLAY=1. The emulator, the RepriseOS guest and the disk
// contract are exactly the full Simulator's; what changes is the shell around
// the Classic:
//
//   - The main window IS the storefront: a compact shelf of the installed
//     games (pick one to launch) above the combined RepriseOS + click-wheel
//     catalogue, one row per game with its icon, name, developer, version and
//     size. A row installs with one click and shows the install live as it
//     moves through Staging -> Applying -> Restarting.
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
import UniformTypeIdentifiers

#if VPOD_PLAY

let playExtensionId = "play-launcher"
let playDefaultsLastGame = "vpodplay.lastGame"

/// One installed game on the drive.
struct PlayGame {
    let id: String
    let name: String
    let version: String
    let developer: String
    let released: String
    let summary: String
    let icon: NSImage?
}

/// One installable game from the combined RepriseOS + click-wheel catalogue.
struct PlayCatalogItem {
    let kind: String
    let id: String
    let name: String
    let version: String
    let developer: String
    let released: String
    let summary: String
    let bytes: Int
    let state: String
    let icon: NSImage?

    var installed: Bool { state == "installed" || state == "update" || state == "staged" }
    var updateAvailable: Bool { state == "update" }

    var sizeText: String {
        guard bytes > 0 else { return "" }
        let mb = Double(bytes) / 1_048_576
        if mb < 1 { return "\(max(1, bytes / 1024)) KB" }
        return mb >= 100 ? String(format: "%.0f MB", mb) : String(format: "%.1f MB", mb)
    }

    var detailText: String {
        [developer, version.isEmpty ? "" : "v\(version)", sizeText]
            .filter { !$0.isEmpty }.joined(separator: " · ")
    }
}

/// The install steps the main window shows live while a game is being added.
enum PlayInstallPhase: String {
    case staging, applying, restarting

    init?(wire: String) { self.init(rawValue: wire) }

    var label: String {
        switch self {
        case .staging: return "Staging…"
        case .applying: return "Applying…"
        case .restarting: return "Restarting…"
        }
    }

    var fraction: Double {
        switch self {
        case .staging: return 0.30
        case .applying: return 0.68
        case .restarting: return 0.92
        }
    }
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
        center.togglePlayPauseCommand.addTarget { [weak self] _ in
            self?.onTogglePause?()
            return .success
        }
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

/// Game artwork helpers: the catalogue's own icon when the bundle ships one,
/// otherwise a quiet monogram plate so no row is ever a blank square.
enum PlayArt {
    static func placeholder(name: String, size: CGFloat = 48) -> NSImage {
        let img = NSImage(size: NSSize(width: size, height: size), flipped: false) { rect in
            let sum = name.unicodeScalars.reduce(0) { ($0 &* 31 &+ Int($1.value)) % 100_003 }
            let hue = CGFloat(sum % 360) / 360
            let top = NSColor(hue: hue, saturation: 0.42, brightness: 0.58, alpha: 1)
            let bottom = NSColor(hue: hue, saturation: 0.52, brightness: 0.36, alpha: 1)
            let plate = NSBezierPath(roundedRect: rect, xRadius: rect.width * 0.22, yRadius: rect.height * 0.22)
            NSGradient(starting: top, ending: bottom)?.draw(in: plate, angle: -90)
            let initials = String(name.split(separator: " ").prefix(2).compactMap { $0.first }).uppercased()
            let attrs: [NSAttributedString.Key: Any] = [
                .font: NSFont.systemFont(ofSize: rect.width * 0.34, weight: .semibold),
                .foregroundColor: NSColor.white.withAlphaComponent(0.94),
            ]
            let str = NSAttributedString(string: initials, attributes: attrs)
            let s = str.size()
            str.draw(at: NSPoint(x: (rect.width - s.width) / 2, y: (rect.height - s.height) / 2))
            return true
        }
        img.isTemplate = false
        return img
    }

    static func rounded(_ image: NSImage, size: CGFloat, radius: CGFloat) -> NSImage {
        let out = NSImage(size: NSSize(width: size, height: size), flipped: false) { rect in
            let path = NSBezierPath(roundedRect: rect, xRadius: radius, yRadius: radius)
            path.addClip()
            image.draw(in: rect, from: .zero, operation: .sourceOver, fraction: 1, respectFlipped: true, hints: nil)
            return true
        }
        return out
    }
}

/// Thin determinate bar under an installing row.
final class PlayProgressBar: NSView {
    var fraction: Double = 0 { didSet { needsDisplay = true } }

    override var isFlipped: Bool { true }

    override func draw(_ dirtyRect: NSRect) {
        let r = bounds.height / 2
        NSColor.quaternaryLabelColor.withAlphaComponent(0.24).setFill()
        NSBezierPath(roundedRect: bounds, xRadius: r, yRadius: r).fill()
        let w = max(bounds.height, bounds.width * CGFloat(max(0, min(1, fraction))))
        NSColor.controlAccentColor.setFill()
        NSBezierPath(roundedRect: NSRect(x: 0, y: 0, width: w, height: bounds.height), xRadius: r, yRadius: r).fill()
    }
}

/// A pill action button for a catalogue row ("Get", "Update", "Installed").
final class PlayPillButton: NSButton {
    enum Style { case primary, quiet }

    init(title: String, style: Style, target: AnyObject?, action: Selector?) {
        super.init(frame: .zero)
        self.target = target
        self.action = action
        isBordered = false
        setButtonType(.momentaryChange)
        wantsLayer = true
        layer?.cornerRadius = 14
        layer?.masksToBounds = true
        apply(title: title, style: style)
    }

    required init?(coder: NSCoder) { fatalError() }

    func apply(title: String, style: Style) {
        let font = NSFont.systemFont(ofSize: 11.5, weight: .semibold)
        let fg: NSColor = style == .primary ? .white : .secondaryLabelColor
        attributedTitle = NSAttributedString(string: title, attributes: [.font: font, .foregroundColor: fg])
        layer?.backgroundColor = (style == .primary
            ? NSColor.controlAccentColor
            : NSColor.quaternaryLabelColor.withAlphaComponent(0.18)).cgColor
        isEnabled = style == .primary
        toolTip = style == .primary ? "Install \(title)" : nil
    }
}

/// A tile on the installed shelf: artwork above the game's name.
final class PlayShelfTileView: NSView {
    var onActivate: (() -> Void)?

    override var isFlipped: Bool { true }

    init(game: PlayGame, width: CGFloat, height: CGFloat) {
        super.init(frame: NSRect(x: 0, y: 0, width: width, height: height))
        wantsLayer = true

        let side = width - 12
        let art = NSImageView(frame: NSRect(x: 6, y: 4, width: side, height: side))
        art.imageScaling = .scaleProportionallyUpOrDown
        art.image = game.icon.map { PlayArt.rounded($0, size: side, radius: 14) }
            ?? PlayArt.placeholder(name: game.name, size: side)
        art.wantsLayer = true
        art.layer?.cornerRadius = 14
        art.layer?.masksToBounds = true
        addSubview(art)

        let name = NSTextField(wrappingLabelWithString: game.name)
        name.frame = NSRect(x: 2, y: side + 8, width: width - 4, height: 26)
        name.alignment = .center
        name.font = NSFont.systemFont(ofSize: 10.5, weight: .medium)
        name.textColor = .labelColor
        name.lineBreakMode = .byTruncatingTail
        name.maximumNumberOfLines = 2
        addSubview(name)

        toolTip = [game.name, game.developer, game.version.isEmpty ? "" : "v\(game.version)"]
            .filter { !$0.isEmpty }.joined(separator: "\n")
        setAccessibilityLabel("Play \(game.name)")
    }

    required init?(coder: NSCoder) { fatalError() }

    override func mouseDown(with event: NSEvent) { alphaValue = 0.7 }

    override func mouseUp(with event: NSEvent) {
        alphaValue = 1
        let point = convert(event.locationInWindow, from: nil)
        if bounds.contains(point) { onActivate?() }
    }
}

/// One catalogue row: icon, name, developer/version/size, install action,
/// and the live install phase with its progress bar.
final class PlayCatalogRowView: NSView {
    let item: PlayCatalogItem
    var onInstall: (() -> Void)?

    private let actionButton: PlayPillButton
    private let detailField = NSTextField(labelWithString: "")
    private let phaseField = NSTextField(labelWithString: "")
    private let progressBar = PlayProgressBar()
    private var installing = false

    override var isFlipped: Bool { true }

    init(item: PlayCatalogItem, width: CGFloat) {
        self.item = item
        actionButton = PlayPillButton(title: "Get", style: .primary, target: nil, action: nil)
        super.init(frame: NSRect(x: 0, y: 0, width: width, height: 64))
        wantsLayer = true
        layer?.cornerRadius = 10
        layer?.backgroundColor = NSColor.quaternaryLabelColor.withAlphaComponent(0.07).cgColor

        let iconSide: CGFloat = 48
        let art = NSImageView(frame: NSRect(x: 8, y: 8, width: iconSide, height: iconSide))
        art.imageScaling = .scaleProportionallyUpOrDown
        art.image = item.icon.map { PlayArt.rounded($0, size: iconSide, radius: 10) }
            ?? PlayArt.placeholder(name: item.name, size: iconSide)
        art.wantsLayer = true
        art.layer?.cornerRadius = 10
        art.layer?.masksToBounds = true
        addSubview(art)

        let textX: CGFloat = 66
        let buttonW: CGFloat = 72
        let textW = width - textX - buttonW - 16
        let name = NSTextField(labelWithString: item.name)
        name.frame = NSRect(x: textX, y: 7, width: textW, height: 18)
        name.font = NSFont.systemFont(ofSize: 13, weight: .semibold)
        name.textColor = .labelColor
        name.lineBreakMode = .byTruncatingTail
        addSubview(name)

        detailField.frame = NSRect(x: textX, y: 26, width: textW, height: 15)
        detailField.font = NSFont.systemFont(ofSize: 10.5)
        detailField.textColor = .secondaryLabelColor
        detailField.lineBreakMode = .byTruncatingTail
        detailField.stringValue = item.detailText
        addSubview(detailField)

        let third = NSTextField(labelWithString: item.summary)
        third.frame = NSRect(x: textX, y: 43, width: width - textX - 14, height: 14)
        third.font = NSFont.systemFont(ofSize: 10)
        third.textColor = .tertiaryLabelColor
        third.lineBreakMode = .byTruncatingTail
        third.tag = 404
        addSubview(third)

        phaseField.frame = NSRect(x: textX, y: 43, width: width - textX - 14, height: 14)
        phaseField.font = NSFont.systemFont(ofSize: 10.5, weight: .semibold)
        phaseField.textColor = .controlAccentColor
        phaseField.isHidden = true
        addSubview(phaseField)

        actionButton.frame = NSRect(x: width - buttonW - 10, y: 18, width: buttonW, height: 28)
        actionButton.target = self
        actionButton.action = #selector(activate)
        addSubview(actionButton)

        progressBar.frame = NSRect(x: 8, y: 58, width: width - 16, height: 3)
        progressBar.isHidden = true
        addSubview(progressBar)

        if item.updateAvailable {
            actionButton.apply(title: "Update", style: .primary)
        } else if item.state == "staged" {
            actionButton.apply(title: "Staged", style: .quiet)
        } else if item.installed {
            actionButton.apply(title: "Installed", style: .quiet)
        }
        toolTip = [item.name, item.detailText, item.summary].filter { !$0.isEmpty }.joined(separator: "\n")
    }

    required init?(coder: NSCoder) { fatalError() }

    /// Show the live install state: phase text replaces the summary, the
    /// action button gives way to the progress bar.
    func setPhase(_ phase: PlayInstallPhase?) {
        installing = phase != nil
        actionButton.isHidden = installing
        progressBar.isHidden = !installing
        phaseField.isHidden = !installing
        subviews.first(where: { $0.tag == 404 })?.isHidden = installing
        guard let phase else {
            progressBar.fraction = 0
            return
        }
        phaseField.stringValue = phase.label
        progressBar.fraction = phase.fraction
    }

    @objc private func activate() { onInstall?() }

    override func mouseDown(with event: NSEvent) {
        guard !installing, !item.installed || item.updateAvailable else { return }
        layer?.backgroundColor = NSColor.quaternaryLabelColor.withAlphaComponent(0.18).cgColor
    }

    override func mouseUp(with event: NSEvent) {
        layer?.backgroundColor = NSColor.quaternaryLabelColor.withAlphaComponent(0.07).cgColor
        guard !installing, !item.installed || item.updateAvailable else { return }
        let point = convert(event.locationInWindow, from: nil)
        if bounds.contains(point) { onInstall?() }
    }
}

/// The "Install from File…" row: the local game ZIP / .ipg path, kept as a
/// first-class row so the store build has one clear entry point.
final class PlayLocalFileRowView: NSView {
    var onActivate: (() -> Void)?

    override var isFlipped: Bool { true }

    init(width: CGFloat, caption: String) {
        super.init(frame: NSRect(x: 0, y: 0, width: width, height: 64))
        wantsLayer = true
        layer?.cornerRadius = 10
        layer?.backgroundColor = NSColor.quaternaryLabelColor.withAlphaComponent(0.07).cgColor

        let plus = NSImageView(frame: NSRect(x: 16, y: 16, width: 32, height: 32))
        plus.image = NSImage(systemSymbolName: "plus", accessibilityDescription: "Install from File")?
            .withSymbolConfiguration(NSImage.SymbolConfiguration(pointSize: 19, weight: .regular))
        plus.contentTintColor = .secondaryLabelColor
        addSubview(plus)

        let title = NSTextField(labelWithString: "Install from File…")
        title.frame = NSRect(x: 66, y: 14, width: width - 80, height: 18)
        title.font = NSFont.systemFont(ofSize: 13, weight: .semibold)
        title.textColor = .labelColor
        addSubview(title)

        let detail = NSTextField(labelWithString: caption)
        detail.frame = NSRect(x: 66, y: 33, width: width - 80, height: 15)
        detail.font = NSFont.systemFont(ofSize: 10.5)
        detail.textColor = .secondaryLabelColor
        detail.lineBreakMode = .byTruncatingTail
        addSubview(detail)

        toolTip = "Install a game ZIP or .ipg bundle from this Mac"
    }

    required init?(coder: NSCoder) { fatalError() }

    override func mouseDown(with event: NSEvent) {
        layer?.backgroundColor = NSColor.quaternaryLabelColor.withAlphaComponent(0.18).cgColor
    }

    override func mouseUp(with event: NSEvent) {
        layer?.backgroundColor = NSColor.quaternaryLabelColor.withAlphaComponent(0.07).cgColor
        let point = convert(event.locationInWindow, from: nil)
        if bounds.contains(point) { onActivate?() }
    }
}

/// Vertical stack of full-width rows inside a scroll view.
final class PlayStackView: NSView {
    override var isFlipped: Bool { true }

    func setRows(_ rows: [NSView], rowHeight: CGFloat, spacing: CGFloat, width: CGFloat) {
        subviews.forEach { $0.removeFromSuperview() }
        var y: CGFloat = 0
        for row in rows {
            row.frame = NSRect(x: 0, y: y, width: width, height: rowHeight)
            addSubview(row)
            y += rowHeight + spacing
        }
        frame = NSRect(x: 0, y: 0, width: width, height: max(y - (rows.isEmpty ? 0 : spacing), rowHeight))
    }
}

/// Horizontal shelf of installed games inside its own scroll view.
final class PlayShelfStackView: NSView {
    override var isFlipped: Bool { true }

    func setTiles(_ tiles: [NSView], tileWidth: CGFloat, tileHeight: CGFloat, spacing: CGFloat) {
        subviews.forEach { $0.removeFromSuperview() }
        var x: CGFloat = 0
        for tile in tiles {
            tile.frame = NSRect(x: x, y: 0, width: tileWidth, height: tileHeight)
            addSubview(tile)
            x += tileWidth + spacing
        }
        frame = NSRect(x: 0, y: 0, width: max(x - (tiles.isEmpty ? 0 : spacing), 1), height: tileHeight)
    }
}

/// The vPod Play main window: the installed-games shelf for launch, then the
/// combined catalogue as the installable-games list with live install phases.
final class VpodPlayHomeView: NSView {
    var onPlay: ((PlayGame) -> Void)?
    var onInstall: ((PlayCatalogItem) -> Void)?
    var onInstallFromFile: (() -> Void)?
    var onRefresh: (() -> Void)?
    var statusText = "" { didSet { statusField.stringValue = statusText } }

    private let titleLabel = NSTextField(labelWithString: "vPod Play")
    private let statusField = NSTextField(labelWithString: "")
    private let installedHeader = NSTextField(labelWithString: "ON YOUR iPOD")
    private let installedScroll = NSScrollView()
    private let installedStack = PlayShelfStackView()
    private let installedEmpty = NSTextField(labelWithString: "")
    private let catalogHeader = NSTextField(labelWithString: "AVAILABLE TO INSTALL")
    private let catalogCount = NSTextField(labelWithString: "")
    private let refreshButton = NSButton()
    private let catalogScroll = NSScrollView()
    private let catalogStack = PlayStackView()
    private let catalogHint = NSTextField(labelWithString: "")
    private var catalogRows: [String: PlayCatalogRowView] = [:]
    private var hasInstalled = false

    private let listWidth: CGFloat = 348

    override var isFlipped: Bool { true }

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

        titleLabel.frame = NSRect(x: 22, y: 14, width: 200, height: 24)
        titleLabel.font = NSFont.systemFont(ofSize: 19, weight: .semibold)
        titleLabel.textColor = .labelColor
        addSubview(titleLabel)

        statusField.frame = NSRect(x: 22, y: 39, width: bounds.width - 44, height: 15)
        statusField.font = NSFont.systemFont(ofSize: 11)
        statusField.textColor = .secondaryLabelColor
        statusField.lineBreakMode = .byTruncatingTail
        addSubview(statusField)

        installedHeader.frame = NSRect(x: 22, y: 62, width: 200, height: 12)
        styleSection(installedHeader)
        addSubview(installedHeader)

        refreshButton.frame = NSRect(x: bounds.width - 84, y: 58, width: 62, height: 18)
        refreshButton.title = "Refresh"
        refreshButton.isBordered = false
        refreshButton.font = NSFont.systemFont(ofSize: 10.5, weight: .medium)
        refreshButton.contentTintColor = .controlAccentColor
        refreshButton.target = self
        refreshButton.action = #selector(refreshTapped)
        refreshButton.toolTip = "Reload the game catalogue and installed games"
        addSubview(refreshButton)

        installedScroll.frame = NSRect(x: 16, y: 78, width: bounds.width - 32, height: 112)
        installedScroll.hasHorizontalScroller = true
        installedScroll.hasVerticalScroller = false
        installedScroll.autohidesScrollers = true
        installedScroll.drawsBackground = false
        installedScroll.scrollerStyle = .overlay
        installedScroll.documentView = installedStack
        addSubview(installedScroll)

        installedEmpty.frame = NSRect(x: 22, y: 84, width: bounds.width - 44, height: 18)
        installedEmpty.font = NSFont.systemFont(ofSize: 11.5)
        installedEmpty.textColor = .secondaryLabelColor
        installedEmpty.alignment = .center
        installedEmpty.maximumNumberOfLines = 1
        installedEmpty.isHidden = true
        addSubview(installedEmpty)

        catalogHeader.frame = NSRect(x: 22, y: 198, width: 200, height: 12)
        styleSection(catalogHeader)
        addSubview(catalogHeader)

        catalogCount.frame = NSRect(x: bounds.width - 152, y: 198, width: 130, height: 12)
        catalogCount.font = NSFont.systemFont(ofSize: 10)
        catalogCount.textColor = .tertiaryLabelColor
        catalogCount.alignment = .right
        addSubview(catalogCount)

        catalogScroll.frame = NSRect(x: 16, y: 216, width: bounds.width - 32,
                                     height: bounds.height - 216 - 14)
        catalogScroll.autoresizingMask = [.width, .height]
        catalogScroll.hasVerticalScroller = true
        catalogScroll.autohidesScrollers = true
        catalogScroll.drawsBackground = false
        catalogScroll.scrollerStyle = .overlay
        catalogScroll.documentView = catalogStack
        addSubview(catalogScroll)

        catalogHint.font = NSFont.systemFont(ofSize: 11.5)
        catalogHint.textColor = .secondaryLabelColor
        catalogHint.alignment = .center
        catalogHint.maximumNumberOfLines = 3
        catalogHint.isHidden = true
        addSubview(catalogHint)
        layoutSections()
    }

    /// Empty shelf: the message takes one line and the catalogue moves up to
    /// use the space; with games installed the shelf keeps its 112 pt row.
    private func layoutSections() {
        let catalogTop: CGFloat = hasInstalled ? 216 : 130
        if hasInstalled {
            installedHeader.frame = NSRect(x: 22, y: 62, width: 200, height: 12)
            catalogHeader.frame = NSRect(x: 22, y: 198, width: 200, height: 12)
            catalogCount.frame = NSRect(x: bounds.width - 152, y: 198, width: 130, height: 12)
            installedEmpty.isHidden = true
        } else {
            installedHeader.frame = NSRect(x: 22, y: 62, width: 200, height: 12)
            catalogHeader.frame = NSRect(x: 22, y: 112, width: 200, height: 12)
            catalogCount.frame = NSRect(x: bounds.width - 152, y: 112, width: 130, height: 12)
            installedEmpty.isHidden = false
        }
        catalogScroll.frame = NSRect(x: 16, y: catalogTop, width: bounds.width - 32,
                                     height: bounds.height - catalogTop - 14)
        catalogHint.frame = NSRect(x: 16, y: catalogTop + 18, width: listWidth, height: 44)
    }

    required init?(coder: NSCoder) { fatalError() }

    private func styleSection(_ label: NSTextField) {
        label.font = NSFont.systemFont(ofSize: 10, weight: .semibold)
        label.textColor = .tertiaryLabelColor
    }

    @objc private func refreshTapped() { onRefresh?() }

    /// Rebuild the installed shelf: one tile per game, pick one to launch.
    func setInstalled(_ games: [PlayGame]) {
        let tileW: CGFloat = 78, tileH: CGFloat = 104
        let tiles = games.map { game -> NSView in
            let tile = PlayShelfTileView(game: game, width: tileW, height: tileH)
            tile.onActivate = { [weak self] in self?.onPlay?(game) }
            return tile
        }
        installedStack.setTiles(tiles, tileWidth: tileW, tileHeight: tileH, spacing: 8)
        hasInstalled = !games.isEmpty
        installedEmpty.stringValue = "No games on your iPod yet — install one from the list below."
        installedScroll.isHidden = !hasInstalled
        layoutSections()
    }

    /// Rebuild the installable-games list.
    func setCatalog(_ items: [PlayCatalogItem], loading: Bool, message: String?) {
        catalogRows.removeAll()
        var rows: [NSView] = []
        for item in items {
            let row = PlayCatalogRowView(item: item, width: listWidth)
            row.onInstall = { [weak self] in self?.onInstall?(item) }
            catalogRows[item.id] = row
            rows.append(row)
        }
        let local = PlayLocalFileRowView(width: listWidth,
                                         caption: isStoreBuild
                                            ? "A game ZIP or .ipg you own, from this Mac"
                                            : "A game ZIP or .ipg from this Mac")
        local.onActivate = { [weak self] in self?.onInstallFromFile?() }
        rows.append(local)
        catalogStack.setRows(rows, rowHeight: 64, spacing: 6, width: listWidth)

        catalogCount.stringValue = loading ? "Loading…" : (items.isEmpty ? "" : "\(items.count) games")
        catalogHint.stringValue = message ?? ""
        catalogHint.isHidden = message == nil
    }

    /// One row is installing: show its live phase (nil clears it).
    func setInstall(id: String?, phase: PlayInstallPhase?) {
        for (rowId, row) in catalogRows {
            row.setPhase(rowId == id ? phase : nil)
        }
    }

    /// Put the freshly rendered list back at its top.
    func resetScroll() {
        catalogScroll.contentView.scroll(to: .zero)
        catalogScroll.reflectScrolledClipView(catalogScroll.contentView)
        installedScroll.contentView.scroll(to: .zero)
        installedScroll.reflectScrolledClipView(installedScroll.contentView)
    }
}

/// The vPod Play controller: owns the main window, the launch contract and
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
    private var catalog: [PlayCatalogItem] = []
    private var catalogLoading = false
    private var installingId: String?
    private var installPhase: PlayInstallPhase?
    private var showingGame = false
    /// The game the host staged a launch request for on the current boot.
    private var requestedId: String?
    /// Invalidates delayed launch keystrokes and pending boot work.
    private var launchGeneration = 0
    /// Change game: stop the guest and go back to the game selection screen.
    func changeGame() {
        nowPlaying.deactivate()
        launchGeneration &+= 1
        requestedId = nil
        choreographySent = false
        lastLauncherStatus = ""
        homeView.statusText = ""
        showGame(playing: false)
        homeView.resetScroll()
        refreshInstalledGames()
        refreshCatalog()
        bridge.stop()
    }

    private var installSubject: String?
    private var autoInstallTried = false
    private var refreshedAfterBoot = false
    private var statusTimer: Timer?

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
        homeView.onInstall = { [weak self] item in self?.confirmInstall(item) }
        homeView.onInstallFromFile = { [weak self] in self?.catalogInstallFromFile(nil) }
        homeView.onRefresh = { [weak self] in
            self?.refreshInstalledGames()
            self?.refreshCatalog(forceRefresh: true)
        }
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
        refreshCatalog(forceRefresh: true)
        bootLastGame()
    }

    // MARK: - Installed games

    private static func mp4Atoms(_ bytes: [UInt8], _ start: Int, _ end: Int) -> [(String, Int, Int)] {
        var out: [(String, Int, Int)] = []
        var p = start
        while p + 8 <= end {
            let size = (Int(bytes[p]) << 24) | (Int(bytes[p + 1]) << 16) | (Int(bytes[p + 2]) << 8) | Int(bytes[p + 3])
            let kind = String(decoding: bytes[(p + 4)..<(p + 8)], as: UTF8.self)
            guard size >= 8, p + size <= end else { break }
            out.append((kind, p + 8, p + size))
            p += size
        }
        return out
    }

    /// Fields of an iTunesMetaData MP4: meta > ilst > key > data.
    private static func itunesFields(_ data: Data) -> [String: String] {
        let bytes = [UInt8](data)
        var out: [String: String] = [:]
        for (kind, a, end) in mp4Atoms(bytes, 0, bytes.count) where kind == "meta" {
            for (k2, ilst, ilstEnd) in mp4Atoms(bytes, a + 4, end) where k2 == "ilst" {
                for (key, item, itemEnd) in mp4Atoms(bytes, ilst, ilstEnd) {
                    for (k3, body, bodyEnd) in mp4Atoms(bytes, item, itemEnd) where k3 == "data" {
                        guard body + 8 <= bodyEnd else { continue }
                        guard let text = String(bytes: bytes[(body + 8)..<bodyEnd], encoding: .utf8)?
                            .trimmingCharacters(in: .whitespacesAndNewlines), !text.isEmpty else { continue }
                        if out[key] == nil { out[key] = text }
                    }
                }
            }
            if !out.isEmpty { break }
        }
        return out
    }

    /// Metadata extracted from the repo's click-wheel game packages, bundled
    /// next to the app's other resources. Installed bundle files win when present.
    private static let bundledPlayMetadata: [String: [String: Any]] = {
        var candidates: [String] = []
        if let res = Bundle.main.resourceURL?.appendingPathComponent("vpod/platform/macos/.build/games-metadata.json").path {
            candidates.append(res)
        }
        if let envPath = ProcessInfo.processInfo.environment["VPOD_GAMES_METADATA"], !envPath.isEmpty {
            candidates.append(envPath)
        }
        for path in candidates {
            guard let data = FileManager.default.contents(atPath: path),
                  let obj = try? JSONSerialization.jsonObject(with: data) as? [String: Any],
                  let games = obj["games"] as? [[String: Any]] else { continue }
            var map: [String: [String: Any]] = [:]
            for game in games {
                for key in ["id", "guid", "slug"] {
                    if let value = game[key] as? String, !value.isEmpty { map[value.uppercased()] = game }
                }
            }
            if !map.isEmpty { return map }
        }
        return [:]
    }()

    /// The RepriseOS homebrew catalogue's descriptions (bundled homebrew.json).
    private static let bundledHomebrew: [String: [String: Any]] = {
        var candidates: [String] = []
        if let res = Bundle.main.resourceURL?.appendingPathComponent("vpod/platform/macos/.build/games-homebrew.json").path {
            candidates.append(res)
        }
        if let envPath = ProcessInfo.processInfo.environment["VPOD_HOMEBREW_METADATA"], !envPath.isEmpty {
            candidates.append(envPath)
        }
        for path in candidates {
            guard let data = FileManager.default.contents(atPath: path),
                  let obj = try? JSONSerialization.jsonObject(with: data) as? [String: Any],
                  let entries = obj["entries"] as? [[String: Any]] else { continue }
            var map: [String: [String: Any]] = [:]
            for entry in entries {
                if let id = entry["id"] as? String, !id.isEmpty { map[id.uppercased()] = entry }
            }
            if !map.isEmpty { return map }
        }
        return [:]
    }()

    /// The click-wheel icons bundled beside the metadata (games-icons/).
    private static let bundledIconsDir: String? = {
        var candidates: [String] = []
        if let res = Bundle.main.resourceURL?.appendingPathComponent("vpod/platform/macos/.build/games-icons").path {
            candidates.append(res)
        }
        if let envPath = ProcessInfo.processInfo.environment["VPOD_GAMES_ICONS"], !envPath.isEmpty {
            candidates.append(envPath)
        }
        for path in candidates where FileManager.default.fileExists(atPath: path) {
            return path
        }
        return nil
    }()

    private static func icon(forMeta meta: [String: Any]?) -> NSImage? {
        guard let rel = meta?["icon"] as? String, !rel.isEmpty,
              let dir = bundledIconsDir else { return nil }
        let file = (rel as NSString).lastPathComponent
        return NSImage(contentsOfFile: dir + "/" + file)
    }

    /// Games on the drive: one bundle per folder under Reprise/Games, with
    /// name, version, developer, release date, description and artwork from
    /// Manifest.plist, iTunesMetaData, iTunesArtwork and the bundled metadata.
    private func scanInstalledGames() -> [PlayGame] {
        let dir = bridge.diskPath + "/Reprise/Games"
        guard let folders = try? FileManager.default.contentsOfDirectory(atPath: dir) else { return [] }
        var found: [PlayGame] = []
        for folder in folders.sorted() {
            let manifestPath = dir + "/" + folder + "/Manifest.plist"
            guard let data = FileManager.default.contents(atPath: manifestPath),
                  let plist = try? PropertyListSerialization.propertyList(from: data, format: nil) as? [String: Any]
            else { continue }
            let guid = (plist["GUID"] as? String) ?? ""
            let meta = Self.bundledPlayMetadata[folder.uppercased()] ?? Self.bundledPlayMetadata[guid.uppercased()]
            let fields: [String: String]
            if let md = FileManager.default.contents(atPath: dir + "/" + folder + "/iTunesMetaData") {
                fields = Self.itunesFields(md)
            } else {
                fields = [:]
            }
            let name = (meta?["name"] as? String) ?? fields["\u{00A9}nam"] ?? (plist["Name"] as? String) ?? folder
            let version = (meta?["version"] as? String) ?? (plist["Version"] as? String) ?? ""
            let developer = (meta?["developer"] as? String) ?? (meta?["publisher"] as? String)
                ?? fields["aART"] ?? fields["\u{00A9}ART"] ?? ""
            let released = String(((meta?["released"] as? String) ?? fields["\u{00A9}day"] ?? "").prefix(10))
            let summary = (meta?["description"] as? String) ?? fields["ldes"] ?? fields["desc"] ?? fields["\u{00A9}cmt"] ?? ""
            var icon: NSImage?
            let artwork = dir + "/" + folder + "/iTunesArtwork"
            if let img = NSImage(contentsOfFile: artwork) { icon = img }
            if icon == nil, let assets = try? FileManager.default.contentsOfDirectory(atPath: dir + "/" + folder + "/assets") {
                for file in assets where file.lowercased().hasSuffix(".png") || file.lowercased().hasSuffix(".jpg") {
                    if let img = NSImage(contentsOfFile: dir + "/" + folder + "/assets/" + file) {
                        icon = img
                        break
                    }
                }
            }
            if icon == nil { icon = Self.icon(forMeta: meta) }
            found.append(PlayGame(id: folder, name: name, version: version, developer: developer,
                                  released: released, summary: summary, icon: icon))
        }
        return found
    }

    func refreshInstalledGames() {
        games = scanInstalledGames()
        homeView.setInstalled(games)
    }

    // MARK: - Installable games catalogue

    /// Apple-owned click-wheel titles never appear in the vPod Play list.
    private static let appleOwnedIds: Set<String> = [
        "12345", "12346", "12345-COPY2", "11002", "11800", "11802", "33333", "33353",
    ]

    private static func isAppleOwned(_ id: String, _ meta: [String: Any]?) -> Bool {
        if appleOwnedIds.contains(id.uppercased()) { return true }
        let publisher = ((meta?["publisher"] as? String) ?? "") + " " + ((meta?["developer"] as? String) ?? "")
        return publisher.lowercased().contains("apple")
    }

    /// A row belongs in the main list: RepriseOS homebrew games everywhere,
    /// click-wheel games in the direct build only (the store variant installs
    /// those from a ZIP), and never an Apple-owned title.
    private static func listable(kind: String, id: String) -> Bool {
        guard kind == "game" || (kind == "clickwheel" && !isStoreBuild) else { return false }
        return !isAppleOwned(id, bundledPlayMetadata[id.uppercased()])
    }

    /// The combined RepriseOS + click-wheel catalogue as the main window's
    /// installable list: one row per game with its metadata and install state.
    /// `forceRefresh` re-fetches the homebrew and click-wheel catalogs so newly
    /// listed titles appear.
    func refreshCatalog(forceRefresh: Bool = false) {
        guard !catalogLoading else { return }
        catalogLoading = true
        if catalog.isEmpty {
            homeView.setCatalog([], loading: true, message: nil)
            homeView.statusText = "Loading the game catalogue…"
        }
        bridge.fetchCatalog(forceRefresh: forceRefresh) { [weak self] rows in
            guard let self else { return }
            self.catalogLoading = false
            self.catalog = rows
                .filter { Self.listable(kind: $0[0], id: $0[1]) }
                .map { self.catalogItem(from: $0) }
                .sorted { $0.name.localizedCaseInsensitiveCompare($1.name) == .orderedAscending }
            let message: String? = self.catalog.isEmpty
                ? (isStoreBuild
                    ? "RepriseOS homebrew games appear here when the catalogue is reachable.\nYou can also install a game ZIP or .ipg from this Mac."
                    : "The catalogue is empty — check the network connection, then Refresh.")
                : nil
            self.homeView.setCatalog(self.catalog, loading: false, message: message)
            if self.installingId == nil { self.homeView.statusText = "" }
            self.autoInstallIfRequested()
        }
    }

    /// Capture hook: VPOD_PLAY_AUTO_INSTALL=<catalog id> installs that game
    /// through the real stage -> apply -> restart path once the list loads.
    private func autoInstallIfRequested() {
        guard !autoInstallTried,
              let id = ProcessInfo.processInfo.environment["VPOD_PLAY_AUTO_INSTALL"], !id.isEmpty,
              let item = catalog.first(where: { $0.id == id }) else { return }
        autoInstallTried = true
        install(item)
    }

    private func catalogItem(from row: [String]) -> PlayCatalogItem {
        let kind = row[0], id = row[1], name = row[2], version = row[3]
        let bytes = Int(row[4]) ?? 0
        let state = row[5]
        let meta = Self.bundledPlayMetadata[id.uppercased()]
        let homebrew = Self.bundledHomebrew[id.uppercased()]
        let developer = (meta?["developer"] as? String)
            ?? (meta?["publisher"] as? String)
            ?? (homebrew?["author"] as? String)
            ?? (kind == "game" ? "RepriseOS Homebrew" : "iTunes Store")
        let released = String((((meta?["released"] as? String) ?? "")).prefix(10))
        let summary = (meta?["description"] as? String)
            ?? (homebrew?["description"] as? String) ?? ""
        return PlayCatalogItem(kind: kind, id: id, name: name, version: version,
                               developer: developer, released: released, summary: summary,
                               bytes: bytes, state: state, icon: Self.icon(forMeta: meta))
    }

    private func setInstallPhase(_ phase: PlayInstallPhase?) {
        installPhase = phase
        homeView.setInstall(id: installingId, phase: phase)
        if let id = installingId, let item = catalog.first(where: { $0.id == id }) {
            homeView.statusText = phase == nil ? "" : "Installing \(item.name) — \(phase?.label ?? "")"
        }
    }

    // MARK: - Boot and launch

    /// The status file the play-launcher extension writes as it reads the
    /// request, launches the row and sees the guest leave the game.
    private var launcherStatusPath: String {
        bridge.diskPath + "/Reprise/Data/Extensions/" + playExtensionId + "/status"
    }

    /// The request file the play-launcher extension reads at boot. The
    /// extension deletes it after the attempt, so every boot is one launch.
    private func stageLaunchRequest(_ id: String) {
        let dir = bridge.diskPath + "/Reprise/Data/Extensions/" + playExtensionId
        try? FileManager.default.createDirectory(atPath: dir, withIntermediateDirectories: true)
        // Drop the previous boot's status so an old "exit" never ends this one.
        try? FileManager.default.removeItem(atPath: launcherStatusPath)
        try? (id + "\n").write(toFile: dir + "/request", atomically: true, encoding: .utf8)
        seedUsbDebug()
    }

    /// RepriseOS USB Debug on by default for Play: the guest's extension
    /// reads its own setting store, so the host seeds the two keys (enabled
    /// true, disk mode false) before the guest boots. Settings layout:
    /// <key hex4> = {type=1 bool, bytes=4} + little-endian int32.
    private func seedUsbDebug() {
        let dir = bridge.diskPath + "/Reprise/Data/Extensions/usb-debug/.settings"
        try? FileManager.default.createDirectory(atPath: dir, withIntermediateDirectories: true)
        func put(_ key: String, _ value: Int32) {
            var data = Data([1, 4])
            var le = value.littleEndian
            withUnsafeBytes(of: &le) { data.append(contentsOf: $0) }
            try? data.write(to: URL(fileURLWithPath: dir + "/" + key), options: .atomic)
        }
        put("0003", 1)
        put("0002", 0)
    }

    /// Install or refresh the launcher extension on the drive. The runner's
    /// seeding keeps user-installed extensions, so this is an install, not a
    /// seed; an older copy is replaced so fixes reach existing drives.
    private func installLauncherExtensionOnce() {
        let built = Bundle.main.resourceURL?
            .appendingPathComponent("vpod/platform/macos/.build").path ?? ""
        installPlayExtension(playExtensionId,
                             env("VPOD_PLAY_RVX", built + "/" + playExtensionId + ".rvx"))
        installPlayExtension("play-usb-debug", built + "/play-usb-debug.rvx")
    }

    /// Install or refresh one of vPod Play's extensions on the drive when it
    /// differs from the bundled copy; an older copy is replaced so fixes land.
    private func installPlayExtension(_ id: String, _ src: String) {
        let dst = bridge.diskPath + "/Reprise/Extensions/" + id + ".rvx"
        guard !src.isEmpty, FileManager.default.fileExists(atPath: src),
              let fresh = try? Data(contentsOf: URL(fileURLWithPath: src)) else { return }
        if let old = try? Data(contentsOf: URL(fileURLWithPath: dst)), old == fresh { return }
        try? FileManager.default.createDirectory(atPath: bridge.diskPath + "/Reprise/Extensions",
                                                 withIntermediateDirectories: true)
        try? fresh.write(to: URL(fileURLWithPath: dst), options: .atomic)
    }

    private func bootLastGame() {
        installLauncherExtensionOnce()
        seedUsbDebug()
        if let last = UserDefaults.standard.string(forKey: playDefaultsLastGame),
           games.contains(where: { $0.id == last }) {
            requestedId = last
            stageLaunchRequest(last)
        }
        startStatusPolling()
        bridge.start()
    }

    /// Watch the launcher's status file: the guest reports a game exit from
    /// its ResetAfterGame hook, which is not the same as the game's window
    /// drop, so this is the reliable signal to leave the guest.
    private func startStatusPolling() {
        statusTimer?.invalidate()
        statusTimer = Timer.scheduledTimer(withTimeInterval: 0.25, repeats: true) { [weak self] _ in
            self?.pollLauncherStatus()
        }
    }

    private var lastLauncherStatus = ""

    private func pollLauncherStatus() {
        let text = (try? String(contentsOfFile: launcherStatusPath, encoding: .utf8)) ?? ""
        guard text != lastLauncherStatus else { return }
        lastLauncherStatus = text
        if text.contains("exit") && (showingGame || requestedId != nil) {
            handleGameExit()
        } else if text.contains("no-row") || text.contains("build-failed") || text.contains("svc-null") {
            if !showingGame && requestedId != nil {
                homeView.statusText = "Launching game (guest: \(text.replacingOccurrences(of: "v7 ", with: "")))…"
            }
        }
    }

    /// Expose the whole RepriseOS firmware in Play (default off: only the
    /// game and the Play window are ever shown).
    var exposeFirmware: Bool {
        get { UserDefaults.standard.bool(forKey: "vpod.play.exposeFirmware") }
        set { UserDefaults.standard.set(newValue, forKey: "vpod.play.exposeFirmware") }
    }

    func setExposeFirmware(_ on: Bool) {
        exposeFirmware = on
        if on && bridge.isRunning { showGame(playing: true) }
        if !on && requestedId == nil && showingGame { showGame(playing: false) }
    }

    /// Play a game: stage its request and boot the guest straight into it.
    func play(game: PlayGame) {
        guard !bridge.isDriveMounted else {
            homeView.statusText = "Unmount the drive in Finder to play."
            return
        }
        launchGeneration &+= 1
        choreographySent = false
        requestedId = game.id
        showGame(playing: false)
        UserDefaults.standard.set(game.id, forKey: playDefaultsLastGame)
        installLauncherExtensionOnce()
        stageLaunchRequest(game.id)
        homeView.statusText = "Starting \(game.name)…"
        if bridge.isRunning {
            bridge.restart()
        } else {
            bridge.start()
        }
    }

    // MARK: - Installing from the main window

    private func confirmInstall(_ item: PlayCatalogItem) {
        guard installingId == nil else { return }
        let notice = RestartNotice(kind: RestartNoticeKind(catalogKind: item.kind, remove: false),
                                   subjects: [item.name], phase: .before)
        let alert = NSAlert()
        alert.messageText = notice.beforeTitle()
        alert.informativeText = notice.beforeBody()
        alert.addButton(withTitle: notice.beforeConfirmButton())
        alert.addButton(withTitle: "Not Now")
        alert.beginSheetModal(for: window) { [weak self] reply in
            guard reply == .alertFirstButtonReturn else { return }
            self?.install(item)
        }
    }

    private func install(_ item: PlayCatalogItem) {
        guard installingId == nil else { return }
        installingId = item.id
        installSubject = item.name
        // Stage the launch request BEFORE the apply so the guest boots into
        // the new game once the install's own restart lands.
        requestedId = item.id
        UserDefaults.standard.set(item.id, forKey: playDefaultsLastGame)
        stageLaunchRequest(item.id)
        installLauncherExtensionOnce()
        setInstallPhase(.staging)
        bridge.changeCatalogItem(kind: item.kind, id: item.id, remove: false,
                                 subjects: [item.name],
                                 onPhase: { [weak self] wire in
                                     guard let self, let phase = PlayInstallPhase(wire: wire) else { return }
                                     self.setInstallPhase(phase)
                                 }) { [weak self] res in
            guard let self else { return }
            if !res.ok {
                let why = res.message.replacingOccurrences(of: "error\t", with: "")
                self.installingId = nil
                self.installSubject = nil
                self.installPhase = nil
                self.homeView.setInstall(id: nil, phase: nil)
                self.homeView.statusText = "Could not install \(item.name): \(why)"
                self.refreshInstalledGames()
                self.refreshCatalog()
            } else {
                self.installingId = nil
                self.installSubject = nil
                self.installPhase = nil
                self.homeView.setInstall(id: nil, phase: nil)
                self.refreshInstalledGames()
                self.refreshCatalog()
            }
        }
    }

    /// Games > Install from File…: an unencrypted zip or .ipg bundle, checked
    /// the way the RepriseOS homebrew installer accepts a package.
    @objc private func catalogInstallFromFile(_ sender: Any?) {
        let panel = NSOpenPanel()
        panel.title = "Install a Game from a File"
        panel.prompt = "Choose"
        panel.allowsMultipleSelection = false
        panel.canChooseDirectories = false
        panel.canChooseFiles = true
        var types: [UTType] = [.zip]
        if let ipg = UTType(filenameExtension: "ipg") { types.append(ipg) }
        panel.allowedContentTypes = types
        panel.beginSheetModal(for: window) { [weak self] reply in
            guard reply == .OK, let url = panel.url else { return }
            self?.inspectLocalGame(url)
        }
    }

    private func inspectLocalGame(_ url: URL) {
        homeView.statusText = "Checking \(url.lastPathComponent)…"
        bridge.inspectLocalGame(path: url.path) { [weak self] info, why in
            guard let self else { return }
            self.homeView.statusText = ""
            guard let info, info.count >= 3 else {
                self.homeView.statusText = why ?? "That file is not a zip or .ipg game bundle."
                return
            }
            let kind = info[0], id = info[1], name = info[2]
            let notice = RestartNotice(kind: RestartNoticeKind(catalogKind: kind, remove: false),
                                       subjects: [name], phase: .before)
            let alert = NSAlert()
            alert.messageText = notice.beforeTitle()
            alert.informativeText = notice.beforeBody()
            alert.addButton(withTitle: notice.beforeConfirmButton())
            alert.addButton(withTitle: "Not Now")
            alert.beginSheetModal(for: self.window) { [weak self] reply in
                guard reply == .alertFirstButtonReturn else { return }
                self?.installLocalGame(url: url, kind: kind, id: id, name: name)
            }
        }
    }

    private func installLocalGame(url: URL, kind: String, id: String, name: String) {
        guard installingId == nil else { return }
        installingId = id
        installSubject = name
        requestedId = id
        UserDefaults.standard.set(id, forKey: playDefaultsLastGame)
        stageLaunchRequest(id)
        installLauncherExtensionOnce()
        setInstallPhase(.staging)
        homeView.statusText = "Installing \(name) — Staging…"
        bridge.installLocalGame(path: url.path, kind: kind, name: name,
                                onPhase: { [weak self] wire in
                                    guard let self, let phase = PlayInstallPhase(wire: wire) else { return }
                                    self.setInstallPhase(phase)
                                }) { [weak self] res in
            guard let self else { return }
            if !res.ok {
                self.requestedId = nil
                self.installSubject = nil
                let why = res.message.replacingOccurrences(of: "error\t", with: "")
                self.installingId = nil
                self.installPhase = nil
                self.homeView.setInstall(id: nil, phase: nil)
                self.homeView.statusText = "Could not install \(name): \(why)"
                self.refreshInstalledGames()
                self.refreshCatalog()
            } else {
                self.installingId = nil
                self.installPhase = nil
                self.homeView.setInstall(id: nil, phase: nil)
                self.refreshInstalledGames()
                self.refreshCatalog()
            }
        }
    }

    // MARK: - Runner events (wired from the AppDelegate)

    private var choreographySent = false

    /// Open Extras > Games on a freshly booted Classic: the Games list build
    /// is what arms the play-launcher extension's launch, and the path is
    /// fixed on a fresh boot (selection starts at the top row). Calibrated
    /// 2027-01-01 against the RepriseOS 2.0.5 guest (Extras is the 5th main
    /// row, Games the 5th Extras row).
    private func sendLaunchChoreography() {
        guard !choreographySent, requestedId != nil else { return }
        choreographySent = true
        let generation = launchGeneration
        fputs("play: choreography armed\n", stderr)
        func step(_ delay: Double, _ body: @escaping () -> Void) {
            DispatchQueue.main.asyncAfter(deadline: .now() + delay) { [weak self] in
                guard let self, self.launchGeneration == generation,
                      self.requestedId != nil else { return }
                body()
            }
        }
        step(1.2) { [weak self] in self?.bridge.press("M") }              // main menu root
        step(2.0) { [weak self] in self?.bridge.wheelPulse(down: true, count: 4) }
        step(2.9) { [weak self] in self?.bridge.press("\n") }             // Extras
        step(4.2) { [weak self] in self?.bridge.wheelPulse(down: true, count: 4) }
        step(5.1) { [weak self] in self?.bridge.press("\n") }             // Games: the list builds here
    }

    func frameArrived() {
        if !refreshedAfterBoot {
            // The first boot seeds the drive: pick up any games it carried.
            refreshedAfterBoot = true
            refreshInstalledGames()
        }
        guard !showingGame else { return }
        // First frames of a boot that carries a launch request: drive the
        // guest to Extras > Games so the launcher can start the game. The
        // guest's own menus stay hidden unless the user asked to expose the
        // full firmware.
        if requestedId != nil {
            if exposeFirmware { showGame(playing: true) }
            sendLaunchChoreography()
        }
    }

    func gameLife(_ started: Bool) {
        fputs("play: gameLife(\(started))\n", stderr)
        if started {
            if !exposeFirmware { showGame(playing: true) }
            if let id = requestedId, let game = games.first(where: { $0.id == id }) ?? game(named: id) {
                nowPlaying.activate(name: game.name, icon: game.icon)
            } else if let id = requestedId {
                nowPlaying.activate(name: id, icon: nil)
            }
            homeView.statusText = ""
        } else {
            handleGameExit()
        }
    }

    /// The guest left the game: end the guest and return to the Play window,
    /// unless the full firmware is exposed (then the guest keeps running on
    /// the hardware view until the user turns the toggle off).
    private func handleGameExit() {
        guard showingGame || requestedId != nil else { return }
        nowPlaying.deactivate()
        launchGeneration &+= 1
        requestedId = nil
        choreographySent = false
        lastLauncherStatus = ""
        if exposeFirmware {
            showGame(playing: true)
            return
        }
        showGame(playing: false)
        refreshInstalledGames()
        refreshCatalog()
        bridge.stop()
    }

    func status(_ text: String) {
        if !showingGame { homeView.statusText = text }
    }

    private func game(named id: String) -> PlayGame? {
        games.first(where: { $0.id == id })
    }

    private func showGame(playing: Bool) {
        fputs("play: showGame(playing:\(playing))\n", stderr)
        guard showingGame != playing else { return }
        showingGame = playing
        hardware.isHidden = !playing
        homeView.isHidden = playing
        if !playing {
            refreshInstalledGames()
            homeView.resetScroll()
        }
    }
}

#endif
