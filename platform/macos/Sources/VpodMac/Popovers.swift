// Popovers.swift: Native macOS Liquid Glass NSPopover panels for VpodMac.
//
// Provides origin-anchored controls for:
//   - SystemPopoverController: guest firmware selector (RepriseOS default or
//     Rockbox-branded store flavour), Performance vs Accurate emulation mode,
//     and live RepriseOS / Rockbox updaters.
//   - AudioPopoverController: quiet CoreAudio volume slider, mute toggle, live
//     sample rate & playback telemetry, and clicker audio toggle.
//   - DriveSyncPopoverController: Finder hdiutil mount/unmount, Mac Music/Videos/
//     Photos folder-to-iTunesDB sync, and local/purchased Apple Music library
//     import via iTunesLibrary.framework.
//   - SettingsPopoverController: Liquid Glass / Anodized chassis finish,
//     Developer Menu (Install Firmware Zip / Install Reprise Games Zip), and
//     capability-gating summary per .agents/rules/platform-parity.md.

import Cocoa
import iTunesLibrary
import UniformTypeIdentifiers

/// Whether this binary was compiled as the App Store Rockbox-branded flavour.
#if VPOD_STORE_BUILD
let isStoreBuild = true
#else
let isStoreBuild = false
#endif

/// Visual finish options for the iPod Classic Simulator shell.
enum ShellFinish: String, CaseIterable {
    case liquidSilver = "liquid-silver"
    case liquidBlack = "liquid-black"
    case anodizedSilver = "anodized-silver"

    var label: String {
        switch self {
        case .liquidSilver: return "Liquid Silver"
        case .liquidBlack: return "Liquid Obsidian"
        case .anodizedSilver: return "Anodized Silver"
        }
    }
}

private func makeSectionHeader(_ text: String) -> NSTextField {
    let label = NSTextField(labelWithString: text)
    label.font = NSFont.systemFont(ofSize: 11, weight: .semibold)
    label.textColor = NSColor.secondaryLabelColor
    return label
}

private func makeSeparator() -> NSBox {
    let sep = NSBox()
    sep.boxType = .separator
    return sep
}

private func makeCaption(_ text: String) -> NSTextField {
    let label = NSTextField(labelWithString: text)
    label.font = NSFont.systemFont(ofSize: 11, weight: .regular)
    label.textColor = NSColor.tertiaryLabelColor
    label.lineBreakMode = .byWordWrapping
    label.maximumNumberOfLines = 2
    return label
}

// MARK: - System Selector & Updaters Popover

final class SystemPopoverController: NSViewController {
    private let bridge: RunnerBridge
    private let onDismiss: () -> Void
    private var statusLabel: NSTextField!
    private var modeSegment: NSSegmentedControl!
    private var updateRepriseBtn: NSButton?
    private var updateRockboxBtn: NSButton!
    private var spinner: NSProgressIndicator!

    init(bridge: RunnerBridge, onDismiss: @escaping () -> Void) {
        self.bridge = bridge
        self.onDismiss = onDismiss
        super.init(nibName: nil, bundle: nil)
    }

    required init?(coder: NSCoder) { fatalError() }

    override func loadView() {
        let root = NSView(frame: NSRect(x: 0, y: 0, width: 310, height: 10))
        let stack = NSStackView()
        stack.orientation = .vertical
        stack.alignment = .leading
        stack.spacing = 10
        stack.edgeInsets = NSEdgeInsets(top: 14, left: 16, bottom: 14, right: 16)
        stack.translatesAutoresizingMaskIntoConstraints = false
        root.addSubview(stack)

        NSLayoutConstraint.activate([
            stack.leadingAnchor.constraint(equalTo: root.leadingAnchor),
            stack.trailingAnchor.constraint(equalTo: root.trailingAnchor),
            stack.topAnchor.constraint(equalTo: root.topAnchor),
            stack.bottomAnchor.constraint(equalTo: root.bottomAnchor),
            stack.widthAnchor.constraint(equalToConstant: 310),
        ])

        let systems: [GuestSystem] = isStoreBuild
            ? [.rockbox, .podbox, .rockpod]
            : GuestSystem.allCases

        stack.addArrangedSubview(makeSectionHeader(isStoreBuild ? "Rockbox System" : "Guest Firmware"))

        let sysList = NSStackView()
        sysList.orientation = .vertical
        sysList.alignment = .leading
        sysList.spacing = 4
        for sys in systems {
            let row = makeSystemRow(sys)
            sysList.addArrangedSubview(row)
            row.widthAnchor.constraint(equalToConstant: 278).isActive = true
        }
        stack.addArrangedSubview(sysList)

        let sep1 = makeSeparator()
        stack.addArrangedSubview(sep1)
        sep1.widthAnchor.constraint(equalToConstant: 278).isActive = true

        stack.addArrangedSubview(makeSectionHeader("Emulation Mode"))
        modeSegment = NSSegmentedControl(
            labels: ["Performance (Default)", "Accurate"],
            trackingMode: .selectOne,
            target: self,
            action: #selector(modeChanged)
        )
        modeSegment.selectedSegment = (bridge.emulationMode == .performance) ? 0 : 1
        modeSegment.widthAnchor.constraint(equalToConstant: 278).isActive = true
        stack.addArrangedSubview(modeSegment)

        let modeDesc = makeCaption(bridge.emulationMode.detail)
        modeDesc.identifier = NSUserInterfaceItemIdentifier("modeDesc")
        stack.addArrangedSubview(modeDesc)

        let sep2 = makeSeparator()
        stack.addArrangedSubview(sep2)
        sep2.widthAnchor.constraint(equalToConstant: 278).isActive = true

        stack.addArrangedSubview(makeSectionHeader("Firmware Updates"))
        let updRow = NSStackView()
        updRow.orientation = .horizontal
        updRow.spacing = 8

        if !isStoreBuild {
            let rBtn = NSButton(title: "Update RepriseOS", target: self, action: #selector(updateReprise))
            rBtn.bezelStyle = .rounded
            rBtn.controlSize = .small
            updateRepriseBtn = rBtn
            updRow.addArrangedSubview(rBtn)
        }

        updateRockboxBtn = NSButton(title: "Update Rockbox", target: self, action: #selector(updateRockbox))
        updateRockboxBtn.bezelStyle = .rounded
        updateRockboxBtn.controlSize = .small
        updRow.addArrangedSubview(updateRockboxBtn)

        spinner = NSProgressIndicator()
        spinner.style = .spinning
        spinner.controlSize = .small
        spinner.isDisplayedWhenStopped = false
        updRow.addArrangedSubview(spinner)
        stack.addArrangedSubview(updRow)

        statusLabel = makeCaption("Ready · \(bridge.activeSystem.displayName)")
        statusLabel.widthAnchor.constraint(equalToConstant: 278).isActive = true
        stack.addArrangedSubview(statusLabel)

        let footerRow = NSStackView()
        footerRow.orientation = .horizontal
        footerRow.spacing = 8
        let restartBtn = NSButton(title: "Restart Guest", target: self, action: #selector(restartGuest))
        restartBtn.bezelStyle = .rounded
        restartBtn.controlSize = .small
        footerRow.addArrangedSubview(restartBtn)
        stack.addArrangedSubview(footerRow)

        self.view = root
    }

    private func makeSystemRow(_ system: GuestSystem) -> NSView {
        let isActive = (system == bridge.activeSystem)
        let btn = NSButton(title: "", target: self, action: #selector(pickSystem(_:)))
        btn.isBordered = false
        btn.wantsLayer = true
        btn.layer?.cornerRadius = 8
        btn.layer?.backgroundColor = isActive
            ? NSColor.controlAccentColor.withAlphaComponent(0.16).cgColor
            : NSColor.clear.cgColor
        btn.tag = GuestSystem.allCases.firstIndex(of: system) ?? 0
        btn.translatesAutoresizingMaskIntoConstraints = false
        btn.heightAnchor.constraint(equalToConstant: 38).isActive = true

        let title = NSTextField(labelWithString: system.displayName)
        title.font = NSFont.systemFont(ofSize: 12.5, weight: isActive ? .semibold : .medium)
        title.textColor = isActive ? NSColor.labelColor : NSColor.labelColor.withAlphaComponent(0.9)
        title.translatesAutoresizingMaskIntoConstraints = false

        let sub = NSTextField(labelWithString: system.subtitle)
        sub.font = NSFont.systemFont(ofSize: 10.5, weight: .regular)
        sub.textColor = NSColor.secondaryLabelColor
        sub.translatesAutoresizingMaskIntoConstraints = false

        btn.addSubview(title)
        btn.addSubview(sub)

        if isActive, let check = NSImage(systemSymbolName: "checkmark.circle.fill", accessibilityDescription: "Active") {
            let iv = NSImageView(image: check)
            iv.contentTintColor = NSColor.controlAccentColor
            iv.translatesAutoresizingMaskIntoConstraints = false
            btn.addSubview(iv)
            NSLayoutConstraint.activate([
                iv.trailingAnchor.constraint(equalTo: btn.trailingAnchor, constant: -10),
                iv.centerYAnchor.constraint(equalTo: btn.centerYAnchor),
                iv.widthAnchor.constraint(equalToConstant: 15),
                iv.heightAnchor.constraint(equalToConstant: 15),
            ])
        }

        NSLayoutConstraint.activate([
            title.leadingAnchor.constraint(equalTo: btn.leadingAnchor, constant: 10),
            title.topAnchor.constraint(equalTo: btn.topAnchor, constant: 4),
            sub.leadingAnchor.constraint(equalTo: btn.leadingAnchor, constant: 10),
            sub.bottomAnchor.constraint(equalTo: btn.bottomAnchor, constant: -4),
        ])
        return btn
    }

    @objc private func pickSystem(_ sender: NSButton) {
        let idx = sender.tag
        guard idx >= 0 && idx < GuestSystem.allCases.count else { return }
        let sys = GuestSystem.allCases[idx]
        bridge.selectSystem(sys)
        onDismiss()
    }

    @objc private func modeChanged() {
        let mode: EmulationMode = (modeSegment.selectedSegment == 0) ? .performance : .accurate
        bridge.setEmulationMode(mode)
        statusLabel.stringValue = "Switched to \(mode.displayName) mode · rebooting…"
    }

    @objc private func updateReprise() {
        runUpdate(target: "reprise", label: "RepriseOS")
    }

    @objc private func updateRockbox() {
        let target = (bridge.activeSystem == .podbox || bridge.activeSystem == .rockpod)
            ? bridge.activeSystem.rawValue
            : "rockbox"
        runUpdate(target: target, label: target.capitalized)
    }

    private func runUpdate(target: String, label: String) {
        updateRepriseBtn?.isEnabled = false
        updateRockboxBtn.isEnabled = false
        spinner.startAnimation(nil)
        statusLabel.stringValue = "Checking & updating \(label)…"
        bridge.updateFirmware(target: target) { [weak self] res in
            guard let self else { return }
            self.spinner.stopAnimation(nil)
            self.updateRepriseBtn?.isEnabled = true
            self.updateRockboxBtn.isEnabled = true
            self.statusLabel.stringValue = res.ok ? res.message : "Update failed: \(res.message)"
        }
    }

    @objc private func restartGuest() {
        bridge.restart()
        onDismiss()
    }
}

// MARK: - CoreAudio & Quiet Volume Popover

final class AudioPopoverController: NSViewController {
    private let bridge: RunnerBridge
    private let onUpdateIcon: () -> Void
    private var volumeSlider: NSSlider!
    private var volumeValueLabel: NSTextField!
    private var muteButton: NSButton!
    private var rateLabel: NSTextField!
    private var clickerCheckbox: NSButton!

    init(bridge: RunnerBridge, onUpdateIcon: @escaping () -> Void) {
        self.bridge = bridge
        self.onUpdateIcon = onUpdateIcon
        super.init(nibName: nil, bundle: nil)
    }

    required init?(coder: NSCoder) { fatalError() }

    override func loadView() {
        let root = NSView(frame: NSRect(x: 0, y: 0, width: 270, height: 10))
        let stack = NSStackView()
        stack.orientation = .vertical
        stack.alignment = .leading
        stack.spacing = 10
        stack.edgeInsets = NSEdgeInsets(top: 14, left: 16, bottom: 14, right: 16)
        stack.translatesAutoresizingMaskIntoConstraints = false
        root.addSubview(stack)

        NSLayoutConstraint.activate([
            stack.leadingAnchor.constraint(equalTo: root.leadingAnchor),
            stack.trailingAnchor.constraint(equalTo: root.trailingAnchor),
            stack.topAnchor.constraint(equalTo: root.topAnchor),
            stack.bottomAnchor.constraint(equalTo: root.bottomAnchor),
            stack.widthAnchor.constraint(equalToConstant: 270),
        ])

        let headRow = NSStackView()
        headRow.orientation = .horizontal
        headRow.distribution = .equalSpacing
        headRow.addArrangedSubview(makeSectionHeader("CoreAudio Output"))
        volumeValueLabel = NSTextField(labelWithString: "\(Int(round(bridge.audio.volume * 100)))%")
        volumeValueLabel.font = NSFont.monospacedDigitSystemFont(ofSize: 11, weight: .semibold)
        volumeValueLabel.textColor = NSColor.labelColor
        headRow.addArrangedSubview(volumeValueLabel)
        headRow.widthAnchor.constraint(equalToConstant: 238).isActive = true
        stack.addArrangedSubview(headRow)

        let sliderRow = NSStackView()
        sliderRow.orientation = .horizontal
        sliderRow.spacing = 8
        muteButton = NSButton(
            image: NSImage(systemSymbolName: bridge.audio.isMuted ? "speaker.slash.fill" : "speaker.wave.2.fill",
                           accessibilityDescription: "Mute") ?? NSImage(),
            target: self,
            action: #selector(toggleMute)
        )
        muteButton.isBordered = false
        sliderRow.addArrangedSubview(muteButton)

        volumeSlider = NSSlider(value: Double(bridge.audio.volume * 100), minValue: 0, maxValue: 100,
                                target: self, action: #selector(sliderChanged))
        volumeSlider.isContinuous = true
        volumeSlider.widthAnchor.constraint(equalToConstant: 205).isActive = true
        sliderRow.addArrangedSubview(volumeSlider)
        stack.addArrangedSubview(sliderRow)

        let rateKhz = String(format: "%.1f kHz", bridge.audio.sampleRate / 1000.0)
        let streamState = bridge.audio.isPlayingAudio ? "Playing" : "Idle"
        rateLabel = makeCaption("S16_LE Stereo · \(rateKhz) · \(streamState)")
        stack.addArrangedSubview(rateLabel)

        let sep = makeSeparator()
        stack.addArrangedSubview(sep)
        sep.widthAnchor.constraint(equalToConstant: 238).isActive = true

        clickerCheckbox = NSButton(checkboxWithTitle: "Click Wheel piezo audio", target: self, action: #selector(toggleClicker))
        clickerCheckbox.state = bridge.clickerEnabled ? .on : .off
        clickerCheckbox.controlSize = .small
        stack.addArrangedSubview(clickerCheckbox)

        self.view = root
    }

    @objc private func sliderChanged() {
        let pct = Float(volumeSlider.doubleValue / 100.0)
        bridge.audio.setVolume(pct)
        UserDefaults.standard.set(pct, forKey: "vpod.hostVolume")
        if bridge.audio.isMuted && pct > 0.01 {
            bridge.audio.setMuted(false)
            muteButton.image = NSImage(systemSymbolName: "speaker.wave.2.fill", accessibilityDescription: "Mute")
        }
        volumeValueLabel.stringValue = "\(Int(round(pct * 100)))%"
        onUpdateIcon()
    }

    @objc private func toggleMute() {
        let muted = !bridge.audio.isMuted
        bridge.audio.setMuted(muted)
        muteButton.image = NSImage(
            systemSymbolName: muted ? "speaker.slash.fill" : "speaker.wave.2.fill",
            accessibilityDescription: "Mute"
        )
        onUpdateIcon()
    }

    @objc private func toggleClicker() {
        bridge.setClickerEnabled(clickerCheckbox.state == .on)
    }
}

// MARK: - Virtual Drive, Folder Sync & Apple Music Import Popover

final class DriveSyncPopoverController: NSViewController {
    private let bridge: RunnerBridge
    private let onUpdateIcon: () -> Void
    private var statsLabel: NSTextField!
    private var mountBtn: NSButton!
    private var musicPathLabel: NSTextField!
    private var videosPathLabel: NSTextField!
    private var photosPathLabel: NSTextField!
    private var syncBtn: NSButton!
    private var appleMusicBtn: NSButton!
    private var statusLabel: NSTextField!
    private var spinner: NSProgressIndicator!

    private var musicFolder: String {
        get { UserDefaults.standard.string(forKey: "vpod.sync.music") ?? "" }
        set { UserDefaults.standard.set(newValue, forKey: "vpod.sync.music") }
    }
    private var videosFolder: String {
        get { UserDefaults.standard.string(forKey: "vpod.sync.videos") ?? "" }
        set { UserDefaults.standard.set(newValue, forKey: "vpod.sync.videos") }
    }
    private var photosFolder: String {
        get { UserDefaults.standard.string(forKey: "vpod.sync.photos") ?? "" }
        set { UserDefaults.standard.set(newValue, forKey: "vpod.sync.photos") }
    }

    init(bridge: RunnerBridge, onUpdateIcon: @escaping () -> Void) {
        self.bridge = bridge
        self.onUpdateIcon = onUpdateIcon
        super.init(nibName: nil, bundle: nil)
    }

    required init?(coder: NSCoder) { fatalError() }

    override func loadView() {
        let root = NSView(frame: NSRect(x: 0, y: 0, width: 330, height: 10))
        let stack = NSStackView()
        stack.orientation = .vertical
        stack.alignment = .leading
        stack.spacing = 10
        stack.edgeInsets = NSEdgeInsets(top: 14, left: 16, bottom: 14, right: 16)
        stack.translatesAutoresizingMaskIntoConstraints = false
        root.addSubview(stack)

        NSLayoutConstraint.activate([
            stack.leadingAnchor.constraint(equalTo: root.leadingAnchor),
            stack.trailingAnchor.constraint(equalTo: root.trailingAnchor),
            stack.topAnchor.constraint(equalTo: root.topAnchor),
            stack.bottomAnchor.constraint(equalTo: root.bottomAnchor),
            stack.widthAnchor.constraint(equalToConstant: 330),
        ])

        stack.addArrangedSubview(makeSectionHeader("vPod Drive"))
        statsLabel = makeCaption("Loading vPod drive…")
        statsLabel.widthAnchor.constraint(equalToConstant: 298).isActive = true
        stack.addArrangedSubview(statsLabel)

        mountBtn = NSButton(
            title: bridge.isDriveMounted ? "Close Drive & Resume Guest" : "Open vPod Drive in Finder",
            target: self,
            action: #selector(toggleMount)
        )
        mountBtn.bezelStyle = .rounded
        mountBtn.controlSize = .small
        stack.addArrangedSubview(mountBtn)

        let sep1 = makeSeparator()
        stack.addArrangedSubview(sep1)
        sep1.widthAnchor.constraint(equalToConstant: 298).isActive = true

        stack.addArrangedSubview(makeSectionHeader("Folder-to-iTunesDB Sync"))
        musicPathLabel = makeFolderRow(title: "Music", current: musicFolder, tag: 1, in: stack)
        videosPathLabel = makeFolderRow(title: "Videos", current: videosFolder, tag: 2, in: stack)
        photosPathLabel = makeFolderRow(title: "Photos", current: photosFolder, tag: 3, in: stack)

        let actionRow = NSStackView()
        actionRow.orientation = .horizontal
        actionRow.spacing = 8

        syncBtn = NSButton(title: "Sync Folders", target: self, action: #selector(syncFolders))
        syncBtn.bezelStyle = .rounded
        syncBtn.controlSize = .small
        actionRow.addArrangedSubview(syncBtn)

        appleMusicBtn = NSButton(title: "Import Apple Music", target: self, action: #selector(importAppleMusic))
        appleMusicBtn.bezelStyle = .rounded
        appleMusicBtn.controlSize = .small
        actionRow.addArrangedSubview(appleMusicBtn)

        spinner = NSProgressIndicator()
        spinner.style = .spinning
        spinner.controlSize = .small
        spinner.isDisplayedWhenStopped = false
        actionRow.addArrangedSubview(spinner)
        stack.addArrangedSubview(actionRow)

        statusLabel = makeCaption("Sync builds iPod iTunesDB, Artwork, and Photos Database.")
        statusLabel.widthAnchor.constraint(equalToConstant: 298).isActive = true
        stack.addArrangedSubview(statusLabel)

        self.view = root
        refreshInfo()
    }

    private func makeFolderRow(title: String, current: String, tag: Int, in parent: NSStackView) -> NSTextField {
        let row = NSStackView()
        row.orientation = .horizontal
        row.spacing = 8
        row.alignment = .centerY

        let lbl = NSTextField(labelWithString: title)
        lbl.font = NSFont.systemFont(ofSize: 11.5, weight: .medium)
        lbl.widthAnchor.constraint(equalToConstant: 46).isActive = true

        let pathLbl = NSTextField(labelWithString: current.isEmpty ? "Not set" : (current as NSString).abbreviatingWithTildeInPath)
        pathLbl.font = NSFont.systemFont(ofSize: 11)
        pathLbl.textColor = current.isEmpty ? NSColor.tertiaryLabelColor : NSColor.secondaryLabelColor
        pathLbl.lineBreakMode = .byTruncatingMiddle
        pathLbl.widthAnchor.constraint(equalToConstant: 175).isActive = true

        let pick = NSButton(title: "Choose…", target: self, action: #selector(chooseFolder(_:)))
        pick.bezelStyle = .rounded
        pick.controlSize = .mini
        pick.tag = tag

        row.addArrangedSubview(lbl)
        row.addArrangedSubview(pathLbl)
        row.addArrangedSubview(pick)
        parent.addArrangedSubview(row)
        return pathLbl
    }

    private func refreshInfo() {
        bridge.fetchDriveInfo { [weak self] info in
            guard let self else { return }
            if info.exists {
                let mountNote = info.mountedPath != nil ? " · Open" : ""
                let freeNote = info.freeMB > 0 ? ", \(Int(info.freeMB)) MB free" : ""
                let kind = info.isFolder ? "Folder drive" : "Virtual drive"
                self.statsLabel.stringValue =
                    "\(kind) · \(info.tracks) tracks · \(info.videos) videos · \(info.photos) photos · \(Int(info.sizeMB)) MB\(freeNote)\(mountNote)"
            } else {
                self.statsLabel.stringValue = "Preparing vPod drive…"
            }
            self.mountBtn.title = (info.mountedPath != nil)
                ? "Close Drive & Resume Guest"
                : (info.isFolder ? "Open Drive Folder & Pause Guest" : "Mount vPod Drive in Finder")
            self.onUpdateIcon()
        }
    }

    @objc private func toggleMount() {
        setBusy(true, bridge.isDriveMounted ? "Closing drive & resuming guest…" : "Opening vPod drive in Finder…")
        if bridge.isDriveMounted {
            bridge.unmountDriveAndResume { [weak self] res in
                self?.setBusy(false, res.ok ? "Drive unmounted & guest resumed." : "Unmount failed: \(res.message)")
                self?.refreshInfo()
            }
        } else {
            bridge.mountDriveInFinder { [weak self] res in
                let mp = (res.json["mountpoint"] as? String) ?? self?.bridge.diskPath ?? "/Volumes/VPOD"
                let label = self?.bridge.driveUsesFolder == true ? "Drive folder open at \(mp) (guest paused)." : "Mounted at \(mp) (guest paused)."
                self?.setBusy(false, res.ok ? label : "Open failed: \(res.message)")
                self?.refreshInfo()
            }
        }
    }

    @objc private func chooseFolder(_ sender: NSButton) {
        let panel = NSOpenPanel()
        panel.canChooseDirectories = true
        panel.canChooseFiles = false
        panel.allowsMultipleSelection = false
        panel.prompt = "Select Folder"
        guard panel.runModal() == .OK, let url = panel.url else { return }
        let path = url.path
        let short = (path as NSString).abbreviatingWithTildeInPath
        switch sender.tag {
        case 1:
            musicFolder = path
            musicPathLabel.stringValue = short
            musicPathLabel.textColor = .secondaryLabelColor
        case 2:
            videosFolder = path
            videosPathLabel.stringValue = short
            videosPathLabel.textColor = .secondaryLabelColor
        case 3:
            photosFolder = path
            photosPathLabel.stringValue = short
            photosPathLabel.textColor = .secondaryLabelColor
        default:
            break
        }
    }

    @objc private func syncFolders() {
        if musicFolder.isEmpty && videosFolder.isEmpty && photosFolder.isEmpty {
            statusLabel.stringValue = "Choose at least one Music, Videos, or Photos folder first."
            return
        }
        setBusy(true, "Building iTunesDB & Artwork…")
        bridge.syncFolders(music: musicFolder, videos: videosFolder, photos: photosFolder) { [weak self] res in
            guard let self else { return }
            if res.ok {
                let t = (res.json["tracks"] as? Int) ?? 0
                let v = (res.json["videos"] as? Int) ?? 0
                let p = (res.json["photos"] as? Int) ?? 0
                self.setBusy(false, "Synced \(t) tracks, \(v) videos, \(p) photos.")
            } else {
                self.setBusy(false, "Sync failed: \(res.message)")
            }
            self.refreshInfo()
        }
    }

    /// Read locally downloaded & purchased non-DRM tracks from macOS Music.app
    /// via Apple's native iTunesLibrary framework and sync them into iTunesDB.
    @objc private func importAppleMusic() {
        setBusy(true, "Reading local Apple Music library…")
        DispatchQueue.global(qos: .userInitiated).async { [weak self] in
            guard let self else { return }
            do {
                let lib = try ITLibrary(apiVersion: "1.1")
                let localPaths: [String] = lib.allMediaItems.compactMap { item in
                    guard !item.isDRMProtected,
                          let url = item.location,
                          url.isFileURL,
                          FileManager.default.fileExists(atPath: url.path) else {
                        return nil
                    }
                    return url.path
                }
                if localPaths.isEmpty {
                    DispatchQueue.main.async {
                        self.setBusy(false, "No local non-DRM tracks found in Apple Music.")
                    }
                    return
                }
                let listFile = self.bridge.dataDir + "/apple-music-import.txt"
                try localPaths.joined(separator: "\n").write(toFile: listFile, atomically: true, encoding: .utf8)
                DispatchQueue.main.async {
                    self.statusLabel.stringValue = "Syncing \(localPaths.count) Apple Music tracks…"
                    let wasRunning = self.bridge.isRunning
                    self.bridge.stop()
                    self.bridge.runDriveCtl(["sync", self.bridge.diskPath, "--filelist", listFile]) { res in
                        try? FileManager.default.removeItem(atPath: listFile)
                        if res.ok {
                            let t = (res.json["tracks"] as? Int) ?? localPaths.count
                            self.setBusy(false, "Imported \(t) local Apple Music track(s).")
                        } else {
                            self.setBusy(false, "Import failed: \(res.message)")
                        }
                        self.refreshInfo()
                        if wasRunning && !self.bridge.isDriveMounted {
                            self.bridge.start()
                        }
                    }
                }
            } catch {
                DispatchQueue.main.async {
                    self.setBusy(false, "Apple Music access unavailable: \(error.localizedDescription)")
                }
            }
        }
    }

    private func setBusy(_ busy: Bool, _ msg: String) {
        mountBtn.isEnabled = !busy
        syncBtn.isEnabled = !busy
        appleMusicBtn.isEnabled = !busy
        statusLabel.stringValue = msg
        if busy { spinner.startAnimation(nil) } else { spinner.stopAnimation(nil) }
    }
}

// MARK: - Appearance, Developer Menu & Capabilities Popover

final class SettingsPopoverController: NSViewController {
    private let bridge: RunnerBridge
    private let currentFinish: ShellFinish
    private let trackpadWheelActive: Bool
    private let onFinishChanged: (ShellFinish) -> Void
    private let onTrackpadWheelChanged: (Bool) -> Void
    private var finishSegment: NSSegmentedControl!
    private var trackpadCheckbox: NSButton!
    private var devStatusLabel: NSTextField!

    init(bridge: RunnerBridge, finish: ShellFinish, trackpadWheelActive: Bool,
         onFinishChanged: @escaping (ShellFinish) -> Void,
         onTrackpadWheelChanged: @escaping (Bool) -> Void) {
        self.bridge = bridge
        self.currentFinish = finish
        self.trackpadWheelActive = trackpadWheelActive
        self.onFinishChanged = onFinishChanged
        self.onTrackpadWheelChanged = onTrackpadWheelChanged
        super.init(nibName: nil, bundle: nil)
    }

    required init?(coder: NSCoder) { fatalError() }

    override func loadView() {
        let root = NSView(frame: NSRect(x: 0, y: 0, width: 310, height: 10))
        let stack = NSStackView()
        stack.orientation = .vertical
        stack.alignment = .leading
        stack.spacing = 10
        stack.edgeInsets = NSEdgeInsets(top: 14, left: 16, bottom: 14, right: 16)
        stack.translatesAutoresizingMaskIntoConstraints = false
        root.addSubview(stack)

        NSLayoutConstraint.activate([
            stack.leadingAnchor.constraint(equalTo: root.leadingAnchor),
            stack.trailingAnchor.constraint(equalTo: root.trailingAnchor),
            stack.topAnchor.constraint(equalTo: root.topAnchor),
            stack.bottomAnchor.constraint(equalTo: root.bottomAnchor),
            stack.widthAnchor.constraint(equalToConstant: 310),
        ])

        stack.addArrangedSubview(makeSectionHeader("Simulator Shell"))
        finishSegment = NSSegmentedControl(
            labels: ShellFinish.allCases.map { $0.label },
            trackingMode: .selectOne,
            target: self,
            action: #selector(finishChanged)
        )
        finishSegment.selectedSegment = ShellFinish.allCases.firstIndex(of: currentFinish) ?? 0
        finishSegment.widthAnchor.constraint(equalToConstant: 278).isActive = true
        stack.addArrangedSubview(finishSegment)

        trackpadCheckbox = NSButton(
            checkboxWithTitle: "Trackpad Wheel Mode (any key to exit)",
            target: self,
            action: #selector(trackpadToggled)
        )
        trackpadCheckbox.state = trackpadWheelActive ? .on : .off
        trackpadCheckbox.controlSize = .small
        stack.addArrangedSubview(trackpadCheckbox)

        let sep1 = makeSeparator()
        stack.addArrangedSubview(sep1)
        sep1.widthAnchor.constraint(equalToConstant: 278).isActive = true

        stack.addArrangedSubview(makeSectionHeader("Developer Menu"))
        let devRow = NSStackView()
        devRow.orientation = .horizontal
        devRow.spacing = 8
        let fwZipBtn = NSButton(title: "Install Firmware Zip…", target: self, action: #selector(installFirmwareZip))
        fwZipBtn.bezelStyle = .rounded
        fwZipBtn.controlSize = .small
        let gamesZipBtn = NSButton(title: "Reprise Games…", target: self, action: #selector(installGamesZip))
        gamesZipBtn.bezelStyle = .rounded
        gamesZipBtn.controlSize = .small
        devRow.addArrangedSubview(fwZipBtn)
        devRow.addArrangedSubview(gamesZipBtn)
        stack.addArrangedSubview(devRow)

        devStatusLabel = makeCaption(
            isStoreBuild
                ? "Store flavour · Supply your own decrypted OSOS 2.0.5 or Rockbox zip."
                : "Detects decrypted OSOS 2.0.5, Rockbox forks, or game bundles."
        )
        devStatusLabel.widthAnchor.constraint(equalToConstant: 278).isActive = true
        stack.addArrangedSubview(devStatusLabel)

        let sep2 = makeSeparator()
        stack.addArrangedSubview(sep2)
        sep2.widthAnchor.constraint(equalToConstant: 278).isActive = true

        stack.addArrangedSubview(makeSectionHeader("macOS Host Capabilities"))
        let capsActive = makeCaption("Active: 320×240 LCD · CoreAudio · YouTube Music · Get More · Power Off")
        capsActive.textColor = .secondaryLabelColor
        capsActive.widthAnchor.constraint(equalToConstant: 278).isActive = true
        stack.addArrangedSubview(capsActive)

        let capsHidden = makeCaption("Absent hardware (hidden): FM Radio Tuner · Y2 Wi-Fi/BT · USB Gadget")
        capsHidden.widthAnchor.constraint(equalToConstant: 278).isActive = true
        stack.addArrangedSubview(capsHidden)

        let utilRow = NSStackView()
        utilRow.orientation = .horizontal
        utilRow.spacing = 8
        let openData = NSButton(title: "Data Folder", target: self, action: #selector(openDataFolder))
        openData.bezelStyle = .rounded
        openData.controlSize = .small
        let openLog = NSButton(title: "Runner Log", target: self, action: #selector(openRunnerLog))
        openLog.bezelStyle = .rounded
        openLog.controlSize = .small
        utilRow.addArrangedSubview(openData)
        utilRow.addArrangedSubview(openLog)
        stack.addArrangedSubview(utilRow)

        self.view = root
    }

    @objc private func finishChanged() {
        let idx = finishSegment.selectedSegment
        guard idx >= 0 && idx < ShellFinish.allCases.count else { return }
        onFinishChanged(ShellFinish.allCases[idx])
    }

    @objc private func trackpadToggled() {
        onTrackpadWheelChanged(trackpadCheckbox.state == .on)
    }

    @objc private func installFirmwareZip() {
        let panel = NSOpenPanel()
        panel.canChooseFiles = true
        panel.canChooseDirectories = false
        panel.allowedContentTypes = [.zip]
        panel.prompt = "Install Firmware"
        guard panel.runModal() == .OK, let url = panel.url else { return }
        devStatusLabel.stringValue = "Inspecting \(url.lastPathComponent)…"
        let wasRunning = bridge.isRunning
        bridge.stop()
        bridge.runDriveCtl(["install-zip", url.path, bridge.diskPath]) { [weak self] res in
            guard let self else { return }
            self.devStatusLabel.stringValue = res.ok ? res.message : "Failed: \(res.message)"
            if wasRunning { self.bridge.start() }
        }
    }

    @objc private func installGamesZip() {
        let panel = NSOpenPanel()
        panel.canChooseFiles = true
        panel.canChooseDirectories = false
        panel.allowedContentTypes = [.zip]
        panel.prompt = "Install Games"
        guard panel.runModal() == .OK, let url = panel.url else { return }
        devStatusLabel.stringValue = "Installing games from \(url.lastPathComponent)…"
        let wasRunning = bridge.isRunning
        bridge.stop()
        bridge.runDriveCtl(["install-games", url.path, bridge.diskPath]) { [weak self] res in
            guard let self else { return }
            self.devStatusLabel.stringValue = res.ok ? res.message : "Failed: \(res.message)"
            if wasRunning { self.bridge.start() }
        }
    }

    @objc private func openDataFolder() {
        NSWorkspace.shared.open(URL(fileURLWithPath: bridge.dataDir))
    }

    @objc private func openRunnerLog() {
        guard !bridge.logPath.isEmpty else { return }
        NSWorkspace.shared.open(URL(fileURLWithPath: bridge.logPath))
    }
}
