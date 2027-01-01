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
//   - SettingsPopoverController: wheel input capture toggles, Developer Menu
//     (Install Firmware Zip / Install Reprise Games Zip), and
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
#if VPOD_PLAY
    /// vPod Play's footer action returns to the game picker instead of
    /// restarting the guest in place.
    var onChangeGame: (() -> Void)?
#endif
    private var statusLabel: NSTextField!
    private var modeSegment: NSSegmentedControl!
    private var updateRepriseBtn: NSButton?
    private var updateRockboxBtn: NSButton?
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

        // Store builds boot Rockbox; the RepriseOS guest is listed only after
        // the user imported their own reprise.bin.
        // Store builds: regular vPod boots Rockbox and lists RepriseOS only after
        // a user import; vPod Play store is RepriseOS-only (homebrew games).
        let systems: [GuestSystem]
        if isStoreBuild {
            #if VPOD_PLAY
            systems = [.reprise]
            #else
            systems = [.rockbox, .podbox, .rockpod] + (bridge.hasUserRepriseFirmware ? [.reprise] : [])
            #endif
        } else {
            systems = [.reprise, .rockbox, .podbox, .rockpod]
        }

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

        if !isStoreBuild {
            // The RepriseOS setting: what the single iPod Classic entry boots.
            // App Store builds never see it and always boot RepriseOS.
            let repriseosToggle = NSButton(
                checkboxWithTitle: "RepriseOS (stock Classic firmware when off)",
                target: self,
                action: #selector(toggleRepriseos(_:))
            )
            repriseosToggle.state = bridge.repriseosEnabled ? .on : .off
            repriseosToggle.controlSize = .small
            repriseosToggle.toolTip = "What the iPod Classic entry boots. On: the RepriseOS engine and homebrew games. Off: the stock Apple Classic 2.0.5 firmware."
            stack.addArrangedSubview(repriseosToggle)
        }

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

        if !isStoreBuild {
            let bBtn = NSButton(title: "Update Rockbox", target: self, action: #selector(updateRockbox))
            bBtn.bezelStyle = .rounded
            bBtn.controlSize = .small
            updateRockboxBtn = bBtn
            updRow.addArrangedSubview(bBtn)
        }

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
#if VPOD_PLAY
        let footerTitle = "Change game"
#else
        let footerTitle = "Restart Guest"
#endif
        let restartBtn = NSButton(title: footerTitle, target: self, action: #selector(restartOrChangeGame))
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
        if let warning = bridge.realIpodForkWarning(for: sys), !confirmRealIpodChange(warning) {
            return
        }
        bridge.selectSystem(sys)
        onDismiss()
    }

    @objc private func toggleRepriseos(_ sender: NSButton) {
        bridge.setRepriseosEnabled(sender.state == .on)
    }

    /// Confirm a Rockbox build/fork change on an actual iPod Classic. The
    /// warning copy recommends vPod's own folder; "Show vPod Folder" reuses
    /// DriveSafety's reveal affordance.
    private func confirmRealIpodChange(_ message: String) -> Bool {
        let alert = NSAlert()
        alert.messageText = "This drive is an iPod Classic"
        alert.informativeText = message
        alert.alertStyle = .warning
        alert.addButton(withTitle: "Continue")
        alert.addButton(withTitle: "Cancel")
        alert.addButton(withTitle: "Show vPod Folder")
        let res = alert.runModal()
        if res == .alertThirdButtonReturn {
            DriveSafety.reveal(bridge.storeLocation ?? bridge.dataDir)
            return false
        }
        return res == .alertFirstButtonReturn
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
        guard !isStoreBuild else { return }
        let target = (bridge.activeSystem == .podbox || bridge.activeSystem == .rockpod)
            ? bridge.activeSystem.rawValue
            : "rockbox"
        runUpdate(target: target, label: target.capitalized)
    }

    private func runUpdate(target: String, label: String) {
        if ["rockbox", "podbox", "rockpod"].contains(target),
           let warning = bridge.realIpodUpdateWarning(), !confirmRealIpodChange(warning) {
            return
        }
        updateRepriseBtn?.isEnabled = false
        updateRockboxBtn?.isEnabled = false
        spinner.startAnimation(nil)
        // The before-notice: the guest stops and restarts for this update.
        statusLabel.stringValue = "vPod will stop the guest, update \(label), then restart it."
        bridge.updateFirmware(target: target, label: label) { [weak self] res in
            guard let self else { return }
            self.spinner.stopAnimation(nil)
            self.updateRepriseBtn?.isEnabled = true
            self.updateRockboxBtn?.isEnabled = true
            self.statusLabel.stringValue = res.ok ? res.message : "Update failed: \(res.message)"
        }
    }

    @objc private func restartOrChangeGame() {
#if VPOD_PLAY
        onChangeGame?()
#else
        bridge.restart()
#endif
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
    private var microphoneCheckbox: NSButton!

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
        headRow.addArrangedSubview(makeSectionHeader(isStoreBuild ? "Player Volume" : "iPod Volume"))
        volumeValueLabel = NSTextField(labelWithString: "\(Int(round(bridge.guestVolumePercent * 100)))%")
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
        muteButton.toolTip = isStoreBuild ? "Mute vPod without changing the player's volume" : "Mute vPod on this Mac without changing the iPod's volume"
        sliderRow.addArrangedSubview(muteButton)

        volumeSlider = NSSlider(value: Double(bridge.guestVolumePercent * 100), minValue: 0, maxValue: 100,
                                target: self, action: #selector(sliderChanged))
        volumeSlider.isContinuous = true
        volumeSlider.toolTip = isStoreBuild ? "The player's own volume. Moving it presses the volume keys; the slider follows the guest." : "The iPod's own volume. Moving it presses the inline remote's volume keys; the slider follows the guest."
        NotificationCenter.default.addObserver(self, selector: #selector(guestVolumeChanged),
                                               name: .vpodGuestVolumeChanged, object: nil)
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

        microphoneCheckbox = NSButton(checkboxWithTitle: "Share Mac microphone (Voice Memos)", target: self, action: #selector(toggleMicrophone))
        microphoneCheckbox.state = bridge.microphoneEnabled ? .on : .off
        microphoneCheckbox.controlSize = .small
        microphoneCheckbox.toolTip = "Presents a voice recorder accessory to the guest and feeds it this Mac's microphone input."
        stack.addArrangedSubview(microphoneCheckbox)

        self.view = root
    }

    @objc private func sliderChanged() {
        let pct = volumeSlider.doubleValue / 100.0
        bridge.setGuestVolume(percent: pct)
        if bridge.audio.isMuted && pct > 0.01 {
            bridge.audio.setMuted(false)
            muteButton.image = NSImage(systemSymbolName: "speaker.wave.2.fill", accessibilityDescription: "Mute")
        }
        volumeValueLabel.stringValue = "\(Int(round(pct * 100)))%"
        onUpdateIcon()
    }

    /// The guest reported a new volume: mirror it unless the user is dragging.
    @objc private func guestVolumeChanged() {
        let pct = bridge.guestVolumePercent * 100.0
        if !(volumeSlider.cell?.isHighlighted ?? false) {
            volumeSlider.doubleValue = pct
        }
        volumeValueLabel.stringValue = "\(Int(round(bridge.guestVolumePercent * 100)))%"
        onUpdateIcon()
    }

    deinit {
        NotificationCenter.default.removeObserver(self)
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

    @objc private func toggleMicrophone() {
        bridge.setMicrophoneEnabled(microphoneCheckbox.state == .on)
    }
}

// MARK: - Virtual Drive, Folder Sync & Apple Music Import Popover

final class DriveSyncPopoverController: NSViewController {
    private let bridge: RunnerBridge
    private let onUpdateIcon: () -> Void
    private var statsLabel: NSTextField!
    private var locationLabel: NSTextField!
    private var mountBtn: NSButton!
    private var musicPathLabel: NSTextField!
    private var videosPathLabel: NSTextField!
    private var photosPathLabel: NSTextField!
    private var syncBtn: NSButton!
    private var appleMusicBtn: NSButton!
    private var statusLabel: NSTextField!
    private var spinner: NSProgressIndicator!
    private var locationNote: NSTextField!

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

        let locationRow = NSStackView()
        locationRow.orientation = .horizontal
        locationRow.spacing = 8
        locationRow.alignment = .centerY
        locationLabel = makeCaption(bridge.storeLocation.map { ($0 as NSString).abbreviatingWithTildeInPath }
            ?? "App Support (private vPod folder)")
        locationLabel.lineBreakMode = .byTruncatingMiddle
        locationLabel.widthAnchor.constraint(equalToConstant: 190).isActive = true
        let chooseLocation = NSButton(title: "Change Location…", target: self,
                                      action: #selector(chooseDriveLocation))
        chooseLocation.bezelStyle = .rounded
        chooseLocation.controlSize = .mini
        let makeLocation = NSButton(title: "Make One for Me", target: self,
                                    action: #selector(makeDriveFolderAction))
        makeLocation.bezelStyle = .rounded
        makeLocation.controlSize = .mini
        let showLocation = NSButton(title: "Show vPod Folder", target: self,
                                    action: #selector(showDriveFolderAction))
        showLocation.bezelStyle = .rounded
        showLocation.controlSize = .mini
        locationRow.addArrangedSubview(locationLabel)
        locationRow.addArrangedSubview(chooseLocation)
        stack.addArrangedSubview(locationRow)

        let locationActions = NSStackView()
        locationActions.orientation = .horizontal
        locationActions.spacing = 8
        locationActions.addArrangedSubview(makeLocation)
        locationActions.addArrangedSubview(showLocation)
        stack.addArrangedSubview(locationActions)

        locationNote = makeCaption("vPod's own folder (Application Support) is the recommended home.")
        locationNote.widthAnchor.constraint(equalToConstant: 298).isActive = true
        stack.addArrangedSubview(locationNote)

        let freshRow = NSStackView()
        freshRow.orientation = .horizontal
        freshRow.spacing = 8
        freshRow.alignment = .centerY
        let freshLabel = makeCaption(isStoreBuild ? "Empties the drive's files." : "Empties the iPod drive's files.")
        freshLabel.lineBreakMode = .byTruncatingMiddle
        freshLabel.widthAnchor.constraint(equalToConstant: 190).isActive = true
        let startFresh = NSButton(title: "Start Fresh…", target: self, action: #selector(startFreshDrive))
        startFresh.bezelStyle = .rounded
        startFresh.controlSize = .mini
        freshRow.addArrangedSubview(freshLabel)
        freshRow.addArrangedSubview(startFresh)
        stack.addArrangedSubview(freshRow)

        let sep1 = makeSeparator()
        stack.addArrangedSubview(sep1)
        sep1.widthAnchor.constraint(equalToConstant: 298).isActive = true

        stack.addArrangedSubview(makeSectionHeader("Folder-to-iTunesDB Sync"))
        musicPathLabel = makeFolderRow(title: "Music", current: musicFolder, tag: 1, in: stack)
        videosPathLabel = makeFolderRow(title: "Videos", current: videosFolder, tag: 2, in: stack)
        photosPathLabel = makeFolderRow(title: "Photos", current: photosFolder, tag: 3, in: stack)

        let addRow = NSStackView()
        addRow.orientation = .horizontal
        addRow.spacing = 8
        addRow.alignment = .centerY
        let addBtn = NSButton(title: "Add To Library…", target: self, action: #selector(addToLibraryAction))
        addBtn.bezelStyle = .rounded
        addBtn.controlSize = .small
        let addCap = makeCaption(isStoreBuild ? "Copies picked songs into the drive's music folder." : "Copies picked songs into iPod_Control/Music the iTunes way.")
        addCap.widthAnchor.constraint(equalToConstant: 190).isActive = true
        addRow.addArrangedSubview(addCap)
        addRow.addArrangedSubview(addBtn)
        stack.addArrangedSubview(addRow)

        let actionRow = NSStackView()
        actionRow.orientation = .horizontal
        actionRow.spacing = 8

        syncBtn = NSButton(title: "Sync Folders", target: self, action: #selector(syncFolders))
        syncBtn.bezelStyle = .rounded
        syncBtn.controlSize = .small
        actionRow.addArrangedSubview(syncBtn)

        appleMusicBtn = NSButton(title: isStoreBuild ? "Import from Music Library" : "Import Apple Music", target: self, action: #selector(importAppleMusic))
        appleMusicBtn.bezelStyle = .rounded
        appleMusicBtn.controlSize = .small
        actionRow.addArrangedSubview(appleMusicBtn)

        spinner = NSProgressIndicator()
        spinner.style = .spinning
        spinner.controlSize = .small
        spinner.isDisplayedWhenStopped = false
        actionRow.addArrangedSubview(spinner)
        stack.addArrangedSubview(actionRow)

        statusLabel = makeCaption(isStoreBuild ? "Sync builds the music library, artwork and photos database." : "Sync builds iPod iTunesDB, Artwork, and Photos Database.")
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
            self.locationNote.stringValue = DriveSafety.recommendationLine(forLocation: self.bridge.storeLocation)
                ?? DriveSafety.recommendedLine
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

    /// Add To Library: pick files or folders; vPod stops the guest, copies
    /// the songs into iPod_Control/Music the iTunes way (podium-library),
    /// rebuilds the signed iTunesDB, then restarts — the library-sync notice.
    @objc private func addToLibraryAction() {
        guard !bridge.isDriveMounted else {
            statusLabel.stringValue = "Close the Open Drive first, then add to the library."
            return
        }
        setBusy(true, "vPod will stop the guest, add the songs, then restart it.")
        DriveSafety.pickMediaAndAdd(toLibrary: bridge, progress: { [weak self] line in
            self?.statusLabel.stringValue = line
        }, completion: { [weak self] res in
            guard let self else { return }
            if res.ok {
                let t = (res.json["tracks"] as? Int) ?? 0
                self.setBusy(false, t > 0 ? "Added \(t) item(s) — library synced, vPod restarted."
                                           : "Library synced — vPod restarted.")
            } else {
                self.setBusy(false, "Could not add to the library: \(res.message)")
            }
            self.refreshInfo()
        })
    }

    /// "Make One for Me": create a fresh "vPod Music" folder in Documents and
    /// claim it — no picking around in system folders required.
    @objc private func makeDriveFolderAction() {
        guard let made = DriveSafety.makeFolder() else {
            statusLabel.stringValue = "Could not create the folder in Documents."
            return
        }
        claimLocation(made)
    }

    /// Show vPod folder in Finder: the chosen place, or vPod's own folder.
    @objc private func showDriveFolderAction() {
        DriveSafety.reveal(bridge.storeLocation ?? bridge.dataDir)
    }

    /// Point the drive at `location` (shared by the picker and Make One).
    private func claimLocation(_ selected: String) {
        bridge.stop()
        statusLabel.stringValue = "Preparing vPod's store…"
        bridge.runDriveCtl(["init", "--location", selected]) { [weak self] res in
            guard let self else { return }
            if res.ok, (res.json["store"] as? Bool) == true {
                UserDefaults.standard.set(selected, forKey: RunnerBridge.storeLocationKey(dataDir: self.bridge.dataDir))
                let alert = NSAlert()
                alert.messageText = "Drive location saved"
                alert.informativeText = "vPod will quit now. Reopen it to use \((selected as NSString).abbreviatingWithTildeInPath)."
                alert.addButton(withTitle: "Quit vPod")
                alert.runModal()
                NSApp.terminate(nil)
            } else {
                self.statusLabel.stringValue = "Could not use that location: \(res.message)"
            }
        }
    }

    @objc private func chooseDriveLocation() {
        guard !bridge.isDriveMounted else {
            statusLabel.stringValue = "Close the Open Drive first, then choose a location."
            return
        }
        let panel = NSOpenPanel()
        panel.canChooseDirectories = true
        panel.canChooseFiles = false
        panel.allowsMultipleSelection = false
        panel.prompt = "Use This Location"
        panel.message = "The folder itself becomes the vPod drive; vPod keeps its metadata in .vpod-store inside it."
        guard panel.runModal() == .OK, let url = panel.url else { return }
        claimLocation(url.path)
    }

    /// Start fresh from the Drive settings: an explicit choice, asked twice,
    /// that empties the iPod drive (a root store's whole selected folder
    /// except .vpod-store, or a legacy nested drive) — never a volume root.
    @objc private func startFreshDrive() {
        guard !bridge.isDriveMounted else {
            statusLabel.stringValue = "Close the Open Drive first, then start fresh."
            return
        }
        if DriveSafety.isVolumeRoot(bridge.diskPath) {
            statusLabel.stringValue = "vPod never erases a drive root — choose Change Location… or Make One for Me."
            return
        }
        let confirm = NSAlert()
        confirm.messageText = "Start fresh from an empty drive?"
        var bodyText = DriveSafety.freshEraseLine(diskPath: bridge.diskPath, storeLocation: bridge.storeLocation)
        if let stakes = DriveSafety.musicLibraryStakesLine(forLocation: bridge.storeLocation) {
            bodyText += "\n\n" + stakes
        }
        if let steer = DriveSafety.recommendationLine(forLocation: bridge.storeLocation) {
            bodyText += "\n\n" + steer
        }
        confirm.informativeText = bodyText
        let erase = confirm.addButton(withTitle: "Empty vPod's Drive Files")
        erase.hasDestructiveAction = true
        confirm.addButton(withTitle: "Keep Everything")
        guard confirm.runModal() == .alertFirstButtonReturn else { return }
        bridge.beginPlannedRestart("Starting fresh…")
        setBusy(true, "Starting fresh…")
        bridge.freshDrive { [weak self] res in
            guard let self else { return }
            self.setBusy(false, res.ok ? "Drive is fresh." : "Could not start fresh: \(res.message)")
            self.bridge.endPlannedRestart()
            self.bridge.start()
            self.refreshInfo()
        }
    }

    @objc private func syncFolders() {
        if musicFolder.isEmpty && videosFolder.isEmpty && photosFolder.isEmpty {
            statusLabel.stringValue = "Choose at least one Music, Videos, or Photos folder first."
            return
        }
        // The before-notice: the guest stops for the sync and restarts after.
        setBusy(true, "vPod will stop the guest, sync the library, then restart it.")
        bridge.syncFolders(music: musicFolder, videos: videosFolder, photos: photosFolder) { [weak self] res in
            guard let self else { return }
            if res.ok {
                let t = (res.json["tracks"] as? Int) ?? 0
                let v = (res.json["videos"] as? Int) ?? 0
                let p = (res.json["photos"] as? Int) ?? 0
                self.setBusy(false, "Synced \(t) tracks, \(v) videos, \(p) photos — vPod restarted.")
            } else {
                self.setBusy(false, "Sync failed: \(res.message)")
            }
            self.refreshInfo()
        }
    }

    /// Read locally downloaded & purchased non-DRM tracks from macOS Music.app
    /// via Apple's native iTunesLibrary framework and sync them into iTunesDB.
    @objc private func importAppleMusic() {
        setBusy(true, isStoreBuild ? "Reading the local music library…" : "Reading local Apple Music library…")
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
                        self.setBusy(false, isStoreBuild ? "No local non-DRM tracks found in the music library." : "No local non-DRM tracks found in Apple Music.")
                    }
                    return
                }
                let listFile = self.bridge.dataDir + "/apple-music-import.txt"
                try localPaths.joined(separator: "\n").write(toFile: listFile, atomically: true, encoding: .utf8)
                DispatchQueue.main.async {
                    self.statusLabel.stringValue = isStoreBuild ? "Syncing \(localPaths.count) tracks…" : "Syncing \(localPaths.count) Apple Music tracks…"
                    let wasRunning = self.bridge.isRunning
                    self.bridge.stop()
                    self.bridge.runDriveCtl(["sync", self.bridge.diskPath, "--filelist", listFile]) { res in
                        try? FileManager.default.removeItem(atPath: listFile)
                        if res.ok {
                            let t = (res.json["tracks"] as? Int) ?? localPaths.count
                            self.setBusy(false, isStoreBuild ? "Imported \(t) local track(s)." : "Imported \(t) local Apple Music track(s).")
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
                    self.setBusy(false, isStoreBuild ? "Music library access unavailable: \(error.localizedDescription)" : "Apple Music access unavailable: \(error.localizedDescription)")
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
    private let trackpadCaptureEnabled: Bool
    private let mouseLockEnabled: Bool
    private let accessibilityTrusted: Bool
    private let capabilities: HostInputCapabilities
    private let onTrackpadCaptureChanged: (Bool) -> Void
    private let onMouseLockChanged: (Bool) -> Void
    private let onGrantAccessibility: () -> Void
    private var trackpadCheckbox: NSButton!
    private var mouseLockCheckbox: NSButton!
    private var devStatusLabel: NSTextField!
    private var gamingCheckbox: NSButton!
    private var gamingStatusLabel: NSTextField!

    init(bridge: RunnerBridge, trackpadCaptureEnabled: Bool,
         mouseLockEnabled: Bool,
         accessibilityTrusted: Bool, capabilities: HostInputCapabilities,
         onTrackpadCaptureChanged: @escaping (Bool) -> Void,
         onMouseLockChanged: @escaping (Bool) -> Void,
         onGrantAccessibility: @escaping () -> Void) {
        self.bridge = bridge
        self.trackpadCaptureEnabled = trackpadCaptureEnabled
        self.mouseLockEnabled = mouseLockEnabled
        self.accessibilityTrusted = accessibilityTrusted
        self.capabilities = capabilities
        self.onTrackpadCaptureChanged = onTrackpadCaptureChanged
        self.onMouseLockChanged = onMouseLockChanged
        self.onGrantAccessibility = onGrantAccessibility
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

        stack.addArrangedSubview(makeSectionHeader("Wheel Input"))
        trackpadCheckbox = NSButton(
            checkboxWithTitle: "Capture Trackpad on Click",
            target: self,
            action: #selector(trackpadToggled)
        )
        trackpadCheckbox.state = trackpadCaptureEnabled ? .on : .off
        trackpadCheckbox.controlSize = .small
        stack.addArrangedSubview(trackpadCheckbox)
        let trackpadCaption = makeCaption(accessibilityTrusted
            ? "\(capabilities.summary). Click inside the \(isStoreBuild ? "player" : "iPod"), then drag; the trackpad drives the wheel only and never moves the cursor, the mouse stays free. Press Esc to release. Auto-releases after 15 s idle."
            : "\(capabilities.summary). Click inside the \(isStoreBuild ? "player" : "iPod"), then drag; press any key to release. Auto-releases after 15 s idle. Without Accessibility the cursor is locked while the trackpad is captured, so trackpad input cannot move it.")
        trackpadCaption.maximumNumberOfLines = 5
        trackpadCaption.widthAnchor.constraint(equalToConstant: 278).isActive = true
        stack.addArrangedSubview(trackpadCaption)
        if !accessibilityTrusted {
            let grantBtn = NSButton(title: "Grant Accessibility for Mouse + Trackpad…", target: self, action: #selector(grantAccessibility))
            grantBtn.bezelStyle = .rounded
            grantBtn.controlSize = .small
            stack.addArrangedSubview(grantBtn)
        }

        mouseLockCheckbox = NSButton(
            checkboxWithTitle: "Mouse Lock on Click (regular mouse)",
            target: self,
            action: #selector(mouseLockToggled)
        )
        mouseLockCheckbox.state = mouseLockEnabled ? .on : .off
        mouseLockCheckbox.controlSize = .small
        stack.addArrangedSubview(mouseLockCheckbox)
        let mouseLockCaption = makeCaption("Opt-in: captures a regular mouse so moving it turns the wheel; press any key (or right-click) to release.")
        mouseLockCaption.maximumNumberOfLines = 3
        mouseLockCaption.widthAnchor.constraint(equalToConstant: 278).isActive = true
        stack.addArrangedSubview(mouseLockCaption)

        let sep1 = makeSeparator()
        stack.addArrangedSubview(sep1)
        sep1.widthAnchor.constraint(equalToConstant: 278).isActive = true

        stack.addArrangedSubview(makeSectionHeader("Developer Menu"))
        let devRow = NSStackView()
        devRow.orientation = .horizontal
        devRow.spacing = 8
        let fwZipBtn = NSButton(title: isStoreBuild ? "Import RepriseOS Firmware…" : "Install Firmware Zip…",
                                target: self, action: #selector(installFirmwareZip))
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
                ? "RepriseOS needs your own reprise.bin. Rockbox joins from its zip."
                : "Detects decrypted OSOS 2.0.5, Rockbox forks, or game bundles."
        )
        devStatusLabel.widthAnchor.constraint(equalToConstant: 278).isActive = true
        stack.addArrangedSubview(devStatusLabel)

        let sep2 = makeSeparator()
        stack.addArrangedSubview(sep2)
        sep2.widthAnchor.constraint(equalToConstant: 278).isActive = true

        stack.addArrangedSubview(makeSectionHeader("Gaming Extras"))
        gamingCheckbox = NSButton(
            checkboxWithTitle: "Gaming Extras (save states, pause & rewind)",
            target: self,
            action: #selector(gamingToggled)
        )
        gamingCheckbox.state = bridge.gamingExtrasEnabled ? .on : .off
        gamingCheckbox.controlSize = .small
        gamingCheckbox.toolTip = isStoreBuild ? "Save and restore the whole player at any point, pause the guest, and rewind the last minute of play. Default on in vPod Play." : "Save and restore the whole iPod at any point, pause the guest, and rewind the last minute of play. Default on in vPod Play."
        stack.addArrangedSubview(gamingCheckbox)
        let gamingCaption = makeCaption(bridge.gamingExtrasEnabled
            ? "On. Device menu › Gaming Extras: pause (⌘P), rewind (⌘W), step, save and load slots. States live beside vPod's data."
            : "Off. Turn on to add save states, pause and rewind to the Device menu; the guest restarts once to apply it.")
        gamingCaption.maximumNumberOfLines = 3
        gamingCaption.widthAnchor.constraint(equalToConstant: 278).isActive = true
        stack.addArrangedSubview(gamingCaption)
        gamingStatusLabel = makeCaption(gamingStatusLine())
        gamingStatusLabel.widthAnchor.constraint(equalToConstant: 278).isActive = true
        stack.addArrangedSubview(gamingStatusLabel)
        let gamingRow = NSStackView()
        gamingRow.orientation = .horizontal
        gamingRow.spacing = 8
        let pauseBtn = NSButton(title: bridge.gamingState?.paused == true ? "Resume" : "Pause",
                                target: self, action: #selector(gamingPause))
        pauseBtn.bezelStyle = .rounded
        pauseBtn.controlSize = .small
        pauseBtn.isEnabled = bridge.gamingExtrasEnabled
        let quickSaveBtn = NSButton(title: "Quick Save", target: self, action: #selector(gamingQuickSave))
        quickSaveBtn.bezelStyle = .rounded
        quickSaveBtn.controlSize = .small
        quickSaveBtn.isEnabled = bridge.gamingExtrasEnabled
        let quickLoadBtn = NSButton(title: "Quick Load", target: self, action: #selector(gamingQuickLoad))
        quickLoadBtn.bezelStyle = .rounded
        quickLoadBtn.controlSize = .small
        quickLoadBtn.isEnabled = bridge.gamingExtrasEnabled
        gamingRow.addArrangedSubview(pauseBtn)
        gamingRow.addArrangedSubview(quickSaveBtn)
        gamingRow.addArrangedSubview(quickLoadBtn)
        stack.addArrangedSubview(gamingRow)

        let sep3 = makeSeparator()
        stack.addArrangedSubview(sep3)
        sep3.widthAnchor.constraint(equalToConstant: 278).isActive = true

        stack.addArrangedSubview(makeSectionHeader("macOS Host Capabilities"))
        let capsActive = makeCaption(isStoreBuild ? "Active: 320×240 LCD · CoreAudio" : "Active: 320×240 LCD · CoreAudio · AAC · Get More")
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

    @objc private func trackpadToggled() {
        onTrackpadCaptureChanged(trackpadCheckbox.state == .on)
    }

    @objc private func mouseLockToggled() {
        onMouseLockChanged(mouseLockCheckbox.state == .on)
    }

    @objc private func grantAccessibility() {
        onGrantAccessibility()
    }

    private func gamingStatusLine() -> String {
        guard bridge.gamingExtrasEnabled else { return "Save states store about 100 MB per slot; rewind keeps about 48 MB." }
        guard let st = bridge.gamingState, st.enabled else {
            return "The runner reports its slots here once the guest is running."
        }
        let mb = Double(st.rewindBytes) / 1048576.0
        var line = st.summary
        if line.isEmpty { line = "Ready" }
        line += String(format: " · %d states · %.0f MB", st.rewindFrames, mb)
        if !st.slots.isEmpty { line += " · slots: " + st.slots.joined(separator: ", ") }
        return line
    }

    @objc private func gamingToggled() {
        bridge.setGamingExtras(gamingCheckbox.state == .on)
    }

    @objc private func gamingPause() {
        bridge.gamingTogglePause()
    }

    @objc private func gamingQuickSave() {
        bridge.gamingQuickSave()
    }

    @objc private func gamingQuickLoad() {
        bridge.gamingQuickLoad()
    }

    @objc private func installFirmwareZip() {
        let panel = NSOpenPanel()
        panel.canChooseFiles = true
        panel.canChooseDirectories = false
        var types: [UTType] = [.zip]
        if let bin = UTType(filenameExtension: "bin") { types.append(bin) }
        panel.allowedContentTypes = types
        panel.prompt = isStoreBuild ? "Import" : "Install Firmware"
        guard panel.runModal() == .OK, let url = panel.url else { return }
        devStatusLabel.stringValue = "Inspecting \(url.lastPathComponent)…"
        let wasRunning = bridge.isRunning
        bridge.stop()
        bridge.runDriveCtl(["install-firmware", url.path, bridge.diskPath]) { [weak self] res in
            guard let self else { return }
            self.devStatusLabel.stringValue = res.ok ? res.message : "Failed: \(res.message)"
            self.bridge.onStateChanged?()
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

// MARK: - Drive place helpers (root protection, steering copy, Make One)

/// Shared rules for the drive place, matching docs/STORAGE-UNIFIED.md: a
/// volume root is never erased, Start Fresh applies only to vPod's own
/// place, and the copy steers toward vPod's recommended home.
enum DriveSafety {
    /// Shown in the Drive popover under the location row.
    static let recommendedLine = "vPod's own folder (Application Support) is the recommended home."

    /// True when path is the root of a mounted volume — a card, stick, or a
    /// real device's disk. vPod never erases or resets a drive root.
    static func isVolumeRoot(_ path: String) -> Bool {
        let target = URL(fileURLWithPath: path).standardizedFileURL.path
        let volumes = FileManager.default.mountedVolumeURLs(includingResourceValuesForKeys: nil) ?? []
        return volumes.contains { $0.standardizedFileURL.path == target }
    }

    /// True when the volume holding path is not the boot disk.
    static func isExternalVolume(_ path: String) -> Bool {
        let values = try? URL(fileURLWithPath: path).resourceValues(forKeys: [.volumeIsInternalKey])
        return !(values?.volumeIsInternal ?? true)
    }

    /// Steering copy for a chosen place that is a whole external volume.
    static func recommendationLine(forLocation location: String?) -> String? {
        guard let location, !location.isEmpty else { return nil }
        guard isVolumeRoot(location) || isExternalVolume(location) else { return nil }
        return "vPod keeps its metadata in .vpod-store inside the chosen folder — vPod's own folder is still the recommended home."
    }

    /// The exact stakes sentence when the vPod place is the Mac's Music library.
    static func musicLibraryStakesLine(forLocation location: String?) -> String? {
        guard let location, !location.isEmpty else { return nil }
        let music = URL(fileURLWithPath: NSHomeDirectory() + "/Music").standardizedFileURL.path
        let std = URL(fileURLWithPath: location).standardizedFileURL.path
        guard std == music || std.hasPrefix(music + "/") else { return nil }
        return "This folder is your Mac's Music library — Start Fresh erases every file in it except vPod's .vpod-store metadata. Choose a dedicated folder or your Music library will lose files."
    }

    /// Honest Start Fresh scope: a root store's selected folder is the drive,
    /// so its files (including ones the user added there) are erased; a legacy
    /// nested store erases only `.vpod-store/drive`; the app folder erases only
    /// vPod's own folder.
    static func freshEraseLine(diskPath: String, storeLocation: String?) -> String {
        let disk = URL(fileURLWithPath: diskPath).standardizedFileURL.path
        if disk.hasSuffix("/.vpod-store/drive") {
            return "vPod's nested drive folder is erased: the music, videos, photos, extras and settings it holds. Files beside it in the selected location are never touched."
        }
        if let location = storeLocation, !location.isEmpty {
            return isStoreBuild ? "This selected folder is the player drive: every file and folder in it is erased (except vPod's .vpod-store metadata), including any files you added there. Nothing outside this folder is touched." : "This selected folder is the iPod drive: every file and folder in it is erased (except vPod's .vpod-store metadata), including any files you added there. Nothing outside this folder is touched."
        }
        return "vPod's own drive files are erased: the music, videos, photos, extras and settings in its app folder. Nothing outside vPod's folder is touched."
    }

    /// "Make One for Me": a new "vPod Music" folder in Documents (numbered
    /// when the name is taken). Returns the created path.
    static func makeFolder(named base: String = "vPod Music") -> String? {
        let docs = FileManager.default.urls(for: .documentDirectory, in: .userDomainMask).first
            ?? URL(fileURLWithPath: NSHomeDirectory() + "/Documents")
        var candidate = docs.appendingPathComponent(base, isDirectory: true)
        var n = 2
        while FileManager.default.fileExists(atPath: candidate.path) {
            candidate = docs.appendingPathComponent("\(base) \(n)", isDirectory: true)
            n += 1
        }
        do {
            try FileManager.default.createDirectory(at: candidate, withIntermediateDirectories: true)
            return candidate.path
        } catch {
            return nil
        }
    }

    /// Show vPod folder in Finder.
    static func reveal(_ path: String) {
        NSWorkspace.shared.open(URL(fileURLWithPath: path, isDirectory: true))
    }

    static let mediaExtensions: Set<String> = ["mp3", "m4a", "m4b", "wav", "aif", "aiff", "mp4", "m4v"]

    /// Add To Library: pick songs or folders; an explicit file list goes to
    /// addToLibrary (sync --filelist) so podium-library places every file the
    /// iTunes way and rebuilds the signed iTunesDB.
    static func pickMediaAndAdd(toLibrary bridge: RunnerBridge,
                                progress: @escaping (String) -> Void,
                                completion: @escaping (HelperResult) -> Void) {
        let panel = NSOpenPanel()
        panel.canChooseFiles = true
        panel.canChooseDirectories = true
        panel.allowsMultipleSelection = true
        panel.message = isStoreBuild ? "vPod copies the songs into the drive's music folder and rebuilds the library." : "vPod copies the songs into iPod_Control/Music the iTunes way and rebuilds the library."
        panel.prompt = "Add To Library"
        guard panel.runModal() == .OK, !panel.urls.isEmpty else { return }
        var files: [String] = []
        for picked in panel.urls {
            var isDir: ObjCBool = false
            if FileManager.default.fileExists(atPath: picked.path, isDirectory: &isDir), isDir.boolValue {
                let en = FileManager.default.enumerator(at: picked, includingPropertiesForKeys: nil)
                while let item = en?.nextObject() as? URL {
                    if mediaExtensions.contains(item.pathExtension.lowercased()) { files.append(item.path) }
                }
            } else if mediaExtensions.contains(picked.pathExtension.lowercased()) {
                files.append(picked.path)
            }
        }
        guard !files.isEmpty else {
            completion(HelperResult(ok: false, message: "No songs or videos in the chosen items.", json: [:]))
            return
        }
        progress("vPod will stop the guest, add \(files.count) item(s), then restart it.")
        bridge.addToLibrary(files) { res in
            completion(res)
        }
    }
}
