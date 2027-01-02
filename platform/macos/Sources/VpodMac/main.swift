// main.swift: Application lifecycle, Simulator window assembly, popover
// routing, keyboard shortcuts, and scripted capture/verification support
// for vPod for macOS.

import Cocoa
import CoreGraphics
import UniformTypeIdentifiers

final class AppDelegate: NSObject, NSApplicationDelegate, NSWindowDelegate, NSMenuItemValidation {
    var window: SimulatorWindow!
    var rootView: NSView!
    var topBar: SimulatorTopBar!
    var hardwareView: IPodHardwareView!
    let bridge = RunnerBridge()
    let inputCapabilities: HostInputCapabilities = {
        let live = HostInputCapabilities.current()
        // Verification hook: renders and tests the mouse + trackpad layout
        // (1) or the trackpad-only layout (0) on any Mac.
        guard let forced = ProcessInfo.processInfo.environment["VPOD_MOUSE_CONNECTED"] else { return live }
        return HostInputCapabilities(model: live.model, trackpadCount: max(live.trackpadCount, 1),
                                     forceTouch: live.forceTouch,
                                     mouseCount: forced == "1" ? max(live.mouseCount, 1) : 0)
    }()
    var activePopover: NSPopover?
    /// No App Nap / idle system sleep while a guest runs; no idle display
    /// sleep while it plays, so the guest's own idle screen stays visible.
    private let hostPower = HostPower()
    /// Control Center / media keys for the guest (MediaPlayer + routing).
    let nowPlaying = NowPlayingCenter()
    private var nowPlayingLookupGen = 0
#if VPOD_PLAY
    // The games-only variety (VPOD_PLAY=1): home screen, launch and quit.
    var play: VpodPlayController?
#endif

    private var capturePath: String?
    private var didScheduleCapture = false
    private var didStartAutoKeys = false
    private var didShowAccessibilitySheet = false

    func applicationDidFinishLaunching(_ notification: Notification) {
        if let path = ProcessInfo.processInfo.environment["VPOD_CAPABILITIES_OUT"] {
            let line = "\(inputCapabilities.summary) · trackpads \(inputCapabilities.trackpadCount) · mice \(inputCapabilities.mouseCount) · forceTouch \(inputCapabilities.forceTouch)"
            try? line.write(toFile: path, atomically: true, encoding: .utf8)
        }
        capturePath = ProcessInfo.processInfo.environment["VPOD_CAPTURE_PATH"]
        if let appearance = ProcessInfo.processInfo.environment["VPOD_APPEARANCE"]?.lowercased(),
           appearance == "dark" || appearance == "light" {
            NSApp.appearance = NSAppearance(named: appearance == "dark" ? .darkAqua : .aqua)
        }

        // Store builds boot Rockbox by default: the RepriseOS guest stays locked
        // until the user imports their own reprise.bin.
        if isStoreBuild {
            #if VPOD_PLAY
            bridge.selectSystem(.reprise)   // Play store runs RepriseOS (homebrew games)
            #else
            let stored = UserDefaults.standard.string(forKey: "vpod.guestSystem")
            if stored == nil || (stored == GuestSystem.reprise.rawValue && !bridge.hasUserRepriseFirmware) {
                bridge.selectSystem(.rockbox)
            }
            #endif
        }

        window = SimulatorWindow(
            contentRect: NSRect(x: 0, y: 0, width: windowW, height: windowH),
            styleMask: [.borderless, .miniaturizable],
            backing: .buffered,
            defer: false
        )
#if VPOD_PLAY
        window.title = "vPod Play"
#else
        window.title = isStoreBuild ? "vPod — Digital Audio Player" : "vPod — iPod Classic Simulator"
#endif
        window.isOpaque = false
        window.backgroundColor = .clear
        window.hasShadow = false
        window.isMovableByWindowBackground = false
        window.isReleasedWhenClosed = false
        window.acceptsMouseMovedEvents = true // Mouse Lock tracks relative motion
        window.delegate = self

        rootView = NSView(frame: NSRect(x: 0, y: 0, width: windowW, height: windowH))
        rootView.wantsLayer = true
        rootView.layer?.backgroundColor = NSColor.clear.cgColor
        window.contentView = rootView

        let barRect = NSRect(
            x: simPadX,
            y: simPadBottom + chassisH + barChassisGap,
            width: chassisW,
            height: topBarH
        )
        topBar = SimulatorTopBar(
            frame: barRect,
            target: self,
            closeAction: #selector(closeApp),
            minAction: #selector(minimizeApp),
            systemAction: #selector(toggleSystemPopover),
            getMoreAction: #selector(showGetMore),
            audioAction: #selector(toggleAudioPopover),
            driveAction: #selector(toggleDrivePopover),
            settingsAction: #selector(toggleSettingsPopover)
        )
        rootView.addSubview(topBar)

        let bodyRect = NSRect(x: simPadX, y: simPadBottom, width: chassisW, height: chassisH)
        hardwareView = IPodHardwareView(frame: bodyRect, bridge: bridge)
        if ProcessInfo.processInfo.environment["VPOD_CAPTURE_ANY_WINDOW"] == "1" {
            // Verification hook: scripted captures run from a background shell
            // that cannot make the window key.
            hardwareView.captureWindowIsActive = { _ in true }
        }
        hardwareView.trackpadCaptureEnabled = WheelCaptureSettings.trackpadEnabled(capabilities: inputCapabilities)
        hardwareView.mouseLockEnabled = WheelCaptureSettings.mouseLockEnabled()
        hardwareView.onTrackpadLockNeedsAccessibility = { [weak self] in
            self?.showTrackpadLockAccessibilitySheet()
        }
        hardwareView.onPowerOnRequested = { [weak self] in self?.startIfDriveReady() }
        hardwareView.onUnmountRequested = { [weak self] in
            self?.bridge.unmountDriveAndResume { _ in }
        }
        hardwareView.onTrackpadWheelModeChanged = { [weak self] _ in
            self?.updateTopBar()
        }
        hardwareView.onQuickMenuRequested = { [weak self] event in
            guard let self else { return }
            self.showQuickMenu(event: event, from: self.hardwareView)
        }
        rootView.addSubview(hardwareView)
        topBar.holdControl.onToggle = { [weak self] in
            self?.hardwareView.toggleHoldSwitch()
        }
#if VPOD_PLAY
        // vPod Play: the games home replaces the idle Classic, the launch
        // contract boots straight into a game, and the guest ends on exit.
        play = VpodPlayController(bridge: bridge, window: window,
                                  hardware: hardwareView, topBar: topBar, root: rootView)
        play?.install()
#endif

        bindBridge()
        setupMainMenu()

        window.center()
        window.makeKeyAndOrderFront(nil)
        window.makeFirstResponder(hardwareView)
        NSApp.activate(ignoringOtherApps: true)

        updateTopBar()
        startAfterOnboarding()
        // Fallback timeout only if the guest never delivers a first frame.
        if capturePath != nil {
            let timeout = Double(env("VPOD_CAPTURE_TIMEOUT", "60.0")) ?? 60.0
            DispatchQueue.main.asyncAfter(deadline: .now() + timeout) { [weak self] in
                self?.maybeScheduleCapture()
            }
        }
    }

    // MARK: - First-run storage onboarding

    /// The onboarding asks once, on the first run: where the drive lives, and
    /// whether an existing drive keeps its files or starts fresh. A fresh
    /// start is only ever an explicit choice, here or from the Drive settings.
    ///
    /// Capture stages for the storage onboarding, seeded by scripts:
    /// VPOD_ONBOARDING=1 shows the location sheet, =2 the keep-or-fresh sheet
    /// on a drive that already holds content, =3 the start-fresh confirmation.
    private func startAfterOnboarding() {
#if VPOD_PLAY
        // vPod Play has no onboarding and no drive choice: it keeps its own
        // folder, and install() already booted the guest.
        return
#endif
        let defaults = UserDefaults.standard
        let forced = ProcessInfo.processInfo.environment["VPOD_ONBOARDING"] ?? ""
        switch forced {
        case "1": presentLocationStage(); return
        case "2": presentContentStage(); return
        case "3": presentConfirmStage(); return
        case "4": toggleDrivePopover(); return
        case "5": presentDriveRecovery(); return
        default: break
        }
        let scripted = ["VPOD_DISK", "VPOD_DRIVE_LOCATION", "VPOD_DRIVE_FOLDER",
                        "VPOD_DRIVE_MODE", "VPOD_SYSTEM", "VPOD_DATA_DIR",
                        "VPOD_CAPTURE_PATH"].contains {
            !(ProcessInfo.processInfo.environment[$0] ?? "").isEmpty
        }
        if !defaults.bool(forKey: "vpod.onboarded") && scripted {
            bridge.start()
            return
        }
        if defaults.bool(forKey: "vpod.onboarded") && forced.isEmpty {
            startIfDriveReady()
            return
        }
        presentLocationStage()
    }

    private func presentLocationStage() {
        let defaults = UserDefaults.standard
        let alert = NSAlert()
        alert.messageText = "Where should vPod keep its drive?"
        alert.informativeText = "vPod's folder is private to the app. A folder or a whole microSD card works too: the folder itself becomes the vPod drive and vPod keeps its metadata in .vpod-store inside it. Avoid choosing your Music library folder; use folder sync or Add To Library instead."
        alert.addButton(withTitle: "Use vPod's Folder")
        alert.addButton(withTitle: "Choose Folder or microSD…")
        alert.addButton(withTitle: "Make One for Me")
        alert.addButton(withTitle: "Not Now")
        alert.beginSheetModal(for: window) { [weak self] res in
            guard let self else { return }
            switch res {
            case .alertFirstButtonReturn:
                self.presentContentStage()
            case .alertSecondButtonReturn:
                self.chooseOnboardingLocation()
            case .alertThirdButtonReturn:
                self.makeOneAndChoose()
            default:
                defaults.set(true, forKey: "vpod.onboarded")
                self.startIfDriveReady()
            }
        }
    }

    /// Create a fresh empty place for vPod ("Make One for Me"): a new
    /// "vPod Music" folder in Documents, never over an existing one.
    private func makeOneAndChoose() {
        let dir = FileManager.default.urls(for: .documentDirectory, in: .userDomainMask).first
            ?? URL(fileURLWithPath: NSHomeDirectory() + "/Documents")
        var candidate = dir.appendingPathComponent("vPod Music", isDirectory: true)
        var n = 2
        while candidate.path != "/" && FileManager.default.fileExists(atPath: candidate.path) {
            candidate = dir.appendingPathComponent("vPod Music \(n)", isDirectory: true)
            n += 1
        }
        do {
            try FileManager.default.createDirectory(at: candidate, withIntermediateDirectories: true)
        } catch {
            hardwareView.statusText = "Could not create \(candidate.lastPathComponent): \(error.localizedDescription)"
            presentLocationStage()
            return
        }
        claimDriveLocation(candidate.path)
    }

    /// Claim a chosen place for the drive: mark the store, save the choice,
    /// and relaunch. Used by the folder picker and Make One for Me alike.
    private func claimDriveLocation(_ selected: String) {
        let defaults = UserDefaults.standard
        hardwareView.statusText = "Preparing vPod's store…"
        bridge.runDriveCtl(["init", "--location", selected]) { [weak self] res in
            guard let self else { return }
            if res.ok, (res.json["store"] as? Bool) == true {
                defaults.set(true, forKey: "vpod.onboarded")
                defaults.set(selected, forKey: RunnerBridge.storeLocationKey(dataDir: self.bridge.dataDir))
                let alert = NSAlert()
                alert.messageText = "Drive location saved"
                alert.informativeText = "vPod will quit now. Reopen it to use \((selected as NSString).abbreviatingWithTildeInPath)."
                alert.addButton(withTitle: "Quit vPod")
                alert.runModal()
                NSApp.terminate(nil)
            } else {
                self.hardwareView.statusText = "Could not use that location: \(res.message)"
                self.presentLocationStage()
            }
        }
    }

    private func chooseOnboardingLocation() {
        let defaults = UserDefaults.standard
        let panel = NSOpenPanel()
        panel.canChooseDirectories = true
        panel.canChooseFiles = false
        panel.allowsMultipleSelection = false
        panel.prompt = "Use This Location"
        panel.message = "The folder itself becomes the vPod drive; vPod keeps its metadata in .vpod-store inside it."
        guard panel.runModal() == .OK, let url = panel.url else {
            defaults.set(true, forKey: "vpod.onboarded")
            bridge.start()
            return
        }
        claimDriveLocation(url.path)
    }

    private func presentContentStage() {
        bridge.driveHasContent { [weak self] has in
            guard let self else { return }
            guard has else { self.finishOnboarding(); return }
            let alert = NSAlert()
            alert.messageText = "Keep what's on this drive?"
            alert.informativeText = isStoreBuild ? "Everything stays as it is — recommended. Start fresh only when you want an empty drive: that erases the drive's files, and never anything outside the drive folder." : "Everything stays as it is — recommended. Start fresh only when you want an empty drive: that erases the iPod drive's files, and never anything outside the drive folder."
            let keep = alert.addButton(withTitle: "Keep Everything")
            keep.keyEquivalent = "\r"
            let fresh = alert.addButton(withTitle: "Start Fresh…")
            fresh.hasDestructiveAction = true
            alert.beginSheetModal(for: self.window) { res in
                if res == .alertSecondButtonReturn {
                    self.presentConfirmStage()
                } else {
                    self.finishOnboarding()
                }
            }
        }
    }

    private func presentConfirmStage() {
        let alert = NSAlert()
        alert.messageText = "Start fresh from an empty drive?"
        var confirmCopy = DriveSafety.freshEraseLine(diskPath: bridge.diskPath, storeLocation: bridge.storeLocation)
        if let place = UserDefaults.standard.string(forKey: RunnerBridge.storeLocationKey(dataDir: bridge.dataDir)),
           let stakes = DriveSafety.musicLibraryStakesLine(forLocation: place) {
            confirmCopy += "\n\n" + stakes
        }
        alert.informativeText = confirmCopy
        let erase = alert.addButton(withTitle: "Erase vPod's Drive Files")
        erase.hasDestructiveAction = true
        let keep = alert.addButton(withTitle: "Keep Everything")
        keep.keyEquivalent = "\r"
        alert.beginSheetModal(for: window) { [weak self] res in
            guard let self else { return }
            guard res == .alertFirstButtonReturn else { self.finishOnboarding(); return }
            self.bridge.stop()
            self.bridge.beginPlannedRestart("Starting fresh…")
            self.hardwareView.statusText = "Starting fresh…"
            self.bridge.freshDrive { res in
                self.hardwareView.statusText = res.ok ? "Drive is fresh." : "Could not start fresh: \(res.message)"
                self.bridge.endPlannedRestart()
                self.finishOnboarding()
            }
        }
    }

    private func finishOnboarding() {
        // Capture stages never record the answer: the owner's app asks its own
        // first-run question, and the defaults domain is shared by every build
        // on this Mac.
        if ProcessInfo.processInfo.environment["VPOD_ONBOARDING"] == nil {
            UserDefaults.standard.set(true, forKey: "vpod.onboarded")
        }
        startIfDriveReady()
    }

    // MARK: - Drive loss recovery (ejected card / unplugged stick / deleted folder)

    /// Boot only when the drive's place is reachable. A vanished folder or
    /// card gets the set-up-again sheet instead of a failing guest — the same
    /// drive-choice step as onboarding, nothing erased, firmware unchanged.
    private func startIfDriveReady() {
        if bridge.driveAvailable() {
            bridge.start()
            return
        }
        presentDriveRecovery()
    }

    /// The recovery sheet for a vanished drive place, offered at boot and
    /// when the watcher stops the guest. The `drive-removed` stop notices
    /// (effect `stop`) have already run through the restart-notice channel.
    private func presentDriveRecovery() {
        let alert = NSAlert()
        alert.messageText = "vPod's drive is gone"
        alert.informativeText = "The folder or card that held vPod's library is no longer there — it was ejected, unplugged, moved, or deleted. vPod stopped cleanly and nothing outside vPod's store was touched."
        alert.addButton(withTitle: "Set Up Drive Again…")
        alert.addButton(withTitle: "Use vPod's Folder")
        alert.addButton(withTitle: "Not Now")
        alert.beginSheetModal(for: window) { [weak self] res in
            guard let self else { return }
            switch res {
            case .alertFirstButtonReturn:
                self.rechooseDriveLocation()
            case .alertSecondButtonReturn:
                let ok = self.bridge.reapplyDriveLocation(nil)
                if ok.ok {
                    self.startIfDriveReady()
                } else {
                    self.hardwareView.statusText = "Could not use vPod's folder: \(ok.message)"
                }
            default:
                self.hardwareView.statusText = "No drive — set up vPod's drive from Drive & Folder Sync."
                self.refreshHardware()
            }
        }
    }

    /// Re-pick the folder or card after a removal: the picker copy is the
    /// store contract's, the place is claimed through the normal onboarding,
    /// and the guest boots on the remembered firmware.
    private func rechooseDriveLocation() {
        let panel = NSOpenPanel()
        panel.canChooseDirectories = true
        panel.canChooseFiles = false
        panel.prompt = "Use This Location"
        panel.message = "The folder itself becomes the vPod drive; vPod keeps its metadata in .vpod-store inside it."
        panel.beginSheetModal(for: window) { [weak self] res in
            guard let self, res == .OK, let url = panel.url else { return }
            let selected = url.path
            self.hardwareView.statusText = "Preparing vPod's store…"
            let ok = self.bridge.reapplyDriveLocation(selected)
            if ok.ok {
                self.startIfDriveReady()
            } else {
                self.hardwareView.statusText = "Could not use that location: \(ok.message)"
            }
        }
    }

    private func bindBridge() {
        bridge.onStatus = { [weak self] text in
            guard let self else { return }
            self.hardwareView.statusText = text
#if VPOD_PLAY
            self.play?.status(text)
#endif
            self.refreshHardware()
        }
        bridge.onBacklight = { [weak self] level in
            // The guest repeats the same level often; each redraw is costly.
            guard let self, self.hardwareView.backlightLevel != level else { return }
            self.hardwareView.backlightLevel = level
            self.refreshHardware()
        }
        bridge.onPiezoClickerChanged = { [weak self] on in
            self?.hardwareView.piezoClickerChanged(on)
        }
        bridge.onGamingState = { [weak self] st in
            guard let self else { return }
            var line = st.summary
            if !st.last.isEmpty {
                line = line.isEmpty ? st.last : line + " · " + st.last
            }
            if !line.isEmpty {
                self.hardwareView.statusText = line
#if VPOD_PLAY
                self.play?.status(line)
#endif
                self.refreshHardware()
            }
        }
        bridge.onStateChanged = { [weak self] in
            guard let self else { return }
            if !self.bridge.isRunning {
                self.nowPlaying.setPlaying(false)
            }
            self.hostPower.update(running: self.bridge.isRunning, playing: self.bridge.guestPlaying)
            self.updateTopBar()
            self.refreshHardware()
        }
        bridge.onRestartNotice = { [weak self] notice in
            guard let self else { return }
            switch notice.phase {
            case .before:
                // announce/notify: inline text, no gate. The ask sheets are
                // shown by the control that starts the action.
                self.topBar.systemBtn.title = notice.beforeLine()
                self.hardwareView.statusText = notice.beforeLine()
                self.refreshHardware()
            case .done:
                let line = notice.doneLine()
                self.topBar.systemBtn.title = line
                self.hardwareView.statusText = line
                self.refreshHardware()
                DispatchQueue.main.asyncAfter(deadline: .now() + 6) { [weak self] in
                    self?.updateTopBar()
                }
            }
        }
        bridge.onFrame = { [weak self] image in
            guard let self else { return }
            self.hardwareView.panelImage = image
#if VPOD_PLAY
            self.play?.frameArrived(image)
#endif
            self.maybeRunAutoKeys()
            self.maybeScheduleCapture()
        }
#if VPOD_PLAY
        bridge.onGameLife = { [weak self] started in
            self?.play?.gameLife(started)
        }
#endif
        bridge.onExit = { [weak self] code in
            guard let self else { return }
            if code == 75 { // the firmware asked for a restart
                self.bridge.restart()
                return
            }
            self.hardwareView.statusText = self.bridge.explainExit(code)
            self.refreshHardware()
        }
        bridge.onDriveRemoved = { [weak self] in
            // The watcher already ran the drive-removed stop notices; this
            // offers the set-up-again sheet on top of them.
            self?.presentDriveRecovery()
        }
        bridge.onBootFailed = { [weak self] in
            // The store did not open at boot (an uncleanly ejected card back
            // in place, a moved folder). Same sheet, no stop notices — the
            // guest never came up.
            self?.hardwareView.statusText = "vPod stopped. Set up its drive again to continue."
            self?.presentDriveRecovery()
        }
        bridge.audio.onStateChange = { [weak self] _, _ in
            self?.updateTopBar()
        }
        bridge.onGuestVolume = { [weak self] _ in
            NotificationCenter.default.post(name: .vpodGuestVolumeChanged, object: nil)
            self?.updateTopBar()
        }
        bridge.onPlayStateChanged = { [weak self] playing in
            self?.nowPlaying.setPlaying(playing)
            guard let self else { return }
            self.hostPower.update(running: self.bridge.isRunning, playing: playing)
        }
        bridge.onTrackChanged = { [weak self] path in
            self?.refreshNowPlaying(path: path)
        }
        nowPlaying.onCommand = { [weak self] command in
            guard let self else { return false }
            return self.bridge.handleMediaCommand(command, active: NSApp.isActive)
        }
    }

    /// Resolve the track the guest opened from the drive's own iTunesDB and
    /// ArtworkDB (read-only vpod-media-ctl) and publish it to Now Playing.
    private func refreshNowPlaying(path: String) {
        nowPlayingLookupGen += 1
        let gen = nowPlayingLookupGen
        guard !path.isEmpty else {
            nowPlaying.setTrack(nil)
            return
        }
        let drive = bridge.diskPath
        let helper = bridge.macosDir + "/vpod-media-ctl"
        let outDir = bridge.dataDir + "/media"
        try? FileManager.default.createDirectory(atPath: outDir, withIntermediateDirectories: true)
        let artworkOut = outDir + "/vpod-nowplaying.png"
        DispatchQueue.global(qos: .userInitiated).async { [weak self] in
            let p = Process()
            p.executableURL = URL(fileURLWithPath: "/usr/bin/python3")
            p.arguments = [helper, "track", drive, path, "--artwork-out", artworkOut]
            let out = Pipe()
            p.standardOutput = out
            p.standardError = FileHandle.nullDevice
            var data = Data()
            if (try? p.run()) != nil {
                data = out.fileHandleForReading.readDataToEndOfFile()
                p.waitUntilExit()
            }
            let meta = TrackMetadata.parse(data)
            DispatchQueue.main.async { [weak self] in
                guard let self, self.nowPlayingLookupGen == gen else { return }
                self.nowPlaying.setTrack(meta)
            }
        }
    }

    private func refreshHardware() {
        hardwareView.syncPanelState()
        hardwareView.needsDisplay = true
        for sub in hardwareView.subviews where sub !== hardwareView.panelViewRef {
            sub.needsDisplay = true
        }
    }

    /// Right-click opens the vPod Quick Menu on pointer / scroll-wheel hosts.
    private func showQuickMenu(event: NSEvent, from view: NSView) {
        let menu = NSMenu(title: "vPod Quick Menu")
        func add(_ title: String, _ action: Selector?) {
            let item = NSMenuItem(title: title, action: action, keyEquivalent: "")
            item.target = self
            menu.addItem(item)
        }
#if VPOD_PLAY
        add("Change game", #selector(changeGameAction))
#else
        add("Restart Guest", #selector(restartGuestAction))
#endif
#if VPOD_PLAY
        if !isStoreBuild { add("Update RepriseOS & Extensions…", #selector(updateRepriseFromMenu)) }
#endif
        menu.addItem(.separator())
#if !VPOD_PLAY
        add("System & Updates…", #selector(toggleSystemPopover))
#endif
        add("Audio & Volume…", #selector(toggleAudioPopover))
#if !VPOD_PLAY
        add("Drive & Folder Sync…", #selector(toggleDrivePopover))
        if !isStoreBuild { add("Get More…", #selector(showGetMore)) }
        add("Sync Calendars from Mac…", #selector(syncCalendarsFromMac))
        add("Import Calendar (.ics)…", #selector(importCalendarFile))
        add("Settings & Developer…", #selector(toggleSettingsPopover))
#endif
        menu.addItem(.separator())
        let hold = NSMenuItem(title: "Hold Switch", action: #selector(toggleHoldFromMenu), keyEquivalent: "")
        hold.target = self
        hold.state = bridge.isHoldOn ? .on : .off
        menu.addItem(hold)
        add("Capture Trackpad Now", #selector(toggleTrackpadWheelMode))
        add("Capture Trackpad on Click", #selector(toggleTrackpadCapture(_:)))
        add("Mouse Lock on Click", #selector(toggleMouseLock(_:)))
        let battery = NSMenuItem(title: "Battery Status Passthrough", action: #selector(toggleBatteryPassthrough(_:)), keyEquivalent: "")
        battery.target = self
        battery.state = bridge.batteryPassthroughEnabled ? .on : .off
        menu.addItem(battery)
        if bridge.gamingExtrasEnabled {
            menu.addItem(.separator())
            add(bridge.gamingState?.paused == true ? "Resume" : "Pause", #selector(gamingTogglePause))
            add(bridge.gamingState?.last == "rewinding" ? "Stop Rewind" : "Rewind", #selector(gamingRewindToggle))
            add("Step Back", #selector(gamingStepBack))
            add("Step Forward", #selector(gamingStepForward))
            add("Quick Save State", #selector(gamingQuickSave))
            add("Quick Load State", #selector(gamingQuickLoad))
        }
        add(bridge.isDriveMounted ? "Unmount Finder Drive" : "Mount Finder Drive", #selector(toggleMountAction))
        NSMenu.popUpContextMenu(menu, with: event, for: view)
    }

    @objc private func toggleHoldFromMenu() {
        hardwareView.toggleHoldSwitch()
        updateTopBar()
    }

    /// The "+" toolbar button and Get More need the RepriseOS guest (the
    /// stock 2.0.5 body has no catalog) and the direct build's catalog.
    private var getMoreAvailable: Bool { !isStoreBuild && bridge.activeSystem == .reprise && bridge.repriseosEnabled }

    private func updateTopBar() {
        topBar.update(
            system: bridge.activeSystem,
            mode: bridge.emulationMode,
            muted: bridge.audio.isMuted,
            playing: bridge.audio.isPlayingAudio,
            mounted: bridge.isDriveMounted,
            holdOn: bridge.isHoldOn,
            getMoreAvailable: getMoreAvailable,
            capture: hardwareView.captureMode,
            captureReserved: hardwareView.reservedCaptureActive
        )
        // A staged install waits for a restart: keep that visible until it is
        // resolved (cleared by the next successful install).
        if let pending = bridge.pendingNoticeLine {
            topBar.systemBtn.title = pending
        }
    }

    // MARK: - Popover Routing

    private func togglePopover(from anchor: NSView, controller: NSViewController) {
        if let pop = activePopover, pop.isShown {
            let sameAnchor = (pop.positioningRect == anchor.bounds && pop.contentViewController?.classForCoder == controller.classForCoder)
            pop.performClose(nil)
            activePopover = nil
            if sameAnchor { return }
        }
        let pop = NSPopover()
        pop.contentViewController = controller
        pop.behavior = .transient
        pop.animates = true
        pop.show(relativeTo: anchor.bounds, of: anchor, preferredEdge: .maxY)
        activePopover = pop
    }

    @objc private func closeApp() {
        NSApp.terminate(nil)
    }

    @objc private func minimizeApp() {
        window.miniaturize(nil)
    }

    @objc private func toggleSystemPopover() {
        let vc = SystemPopoverController(bridge: bridge) { [weak self] in
            self?.activePopover?.performClose(nil)
            self?.activePopover = nil
        }
#if VPOD_PLAY
        vc.onChangeGame = { [weak self] in self?.play?.changeGame() }
#endif
        togglePopover(from: topBar.systemBtn, controller: vc)
    }

    @objc private func toggleAudioPopover() {
        let vc = AudioPopoverController(bridge: bridge) { [weak self] in
            self?.updateTopBar()
        }
        togglePopover(from: topBar.audioBtn, controller: vc)
    }

    @objc private func toggleDrivePopover() {
        let vc = DriveSyncPopoverController(bridge: bridge) { [weak self] in
            self?.updateTopBar()
        }
        togglePopover(from: topBar.driveBtn, controller: vc)
    }

#if VPOD_PLAY
    @objc private func toggleExposeFirmware() {
        let on = !UserDefaults.standard.bool(forKey: "vpod.play.exposeFirmware")
        play?.setExposeFirmware(on)
    }
#endif

    @objc private func toggleSettingsPopover() {
        let vc = SettingsPopoverController(
            bridge: bridge,
            trackpadCaptureEnabled: hardwareView.trackpadCaptureEnabled,
            mouseLockEnabled: hardwareView.mouseLockEnabled,
            accessibilityTrusted: TrackpadReservation.isTrusted,
            capabilities: inputCapabilities,
            onTrackpadCaptureChanged: { [weak self] on in
                self?.hardwareView.trackpadCaptureEnabled = on
                WheelCaptureSettings.setTrackpadEnabled(on)
                if on { self?.showTrackpadLockAccessibilitySheet() }
            },
            onMouseLockChanged: { [weak self] on in
                self?.hardwareView.mouseLockEnabled = on
                WheelCaptureSettings.setMouseLockEnabled(on)
            },
            onGrantAccessibility: { [weak self] in
                self?.showTrackpadLockAccessibilitySheet(force: true)
            }
        )
        togglePopover(from: topBar.settingsBtn, controller: vc)
    }

    /// Trackpad lock and Accessibility. With Accessibility granted, trackpad
    /// capture installs the lock event tap: the trackpad drives only the iPod
    /// wheel, never moves the cursor, and a Bluetooth/USB mouse keeps control
    /// of the cursor across macOS. Without it, trackpad capture locks the
    /// cursor (warped, disassociated, hidden) so trackpad input still cannot
    /// move it. Ask macOS for the permission and explain both states.
    private func showTrackpadLockAccessibilitySheet(force: Bool = false) {
        guard force || !didShowAccessibilitySheet else { return }
        didShowAccessibilitySheet = true
        _ = TrackpadReservation.requestTrust()
        let alert = NSAlert()
        alert.messageText = "Keep using the mouse while the trackpad drives vPod"
        alert.informativeText = "Trackpad input is locked to vPod and never moves the cursor. Without Accessibility the cursor is locked too while the trackpad is captured. Allow vPod in System Settings › Privacy & Security › Accessibility to keep moving the cursor with your mouse while the trackpad drives the \(isStoreBuild ? "player" : "iPod") wheel."
        alert.addButton(withTitle: "Open System Settings")
        alert.addButton(withTitle: "Not Now")
        alert.beginSheetModal(for: window) { response in
            if response == .alertFirstButtonReturn,
               let url = URL(string: "x-apple.systempreferences:com.apple.preference.security?Privacy_Accessibility") {
                NSWorkspace.shared.open(url)
            }
        }
    }

    // MARK: - Get More

    /// Show the RepriseOS catalog as a menu. Choosing an item installs it, or
    /// removes it when checked, and restarts the guest.
    @objc private func showGetMore() {
        guard bridge.activeSystem == .reprise, bridge.repriseosEnabled, !bridge.isDriveMounted else {
            showGetMoreAlert("Get More needs iPod Classic", "Start iPod Classic with RepriseOS and unmount the Finder drive first.")
            return
        }
        // Re-fetch the remote catalog first so newly listed RepriseOS homebrew
        // games show up without waiting for the cache TTL.
        bridge.fetchCatalog(forceRefresh: true) { [weak self] rows in
            guard let self else { return }
            let menu = NSMenu(title: "Get More")
            menu.addItem(withTitle: "Choose an item to install or remove it", action: nil, keyEquivalent: "")
            for (kind, title) in [("game", "Games"), ("app", "Apps"), ("extension", "Extensions")] {
                let sub = NSMenu(title: title)
                if kind == "game" {
                    // One combined games list: RepriseOS homebrew games and
                    // click-wheel archive games sorted together by name.
                    let games = rows.filter { $0[0] == "game" || $0[0] == "clickwheel" }
                        .sorted { $0[2].localizedCaseInsensitiveCompare($1[2]) == .orderedAscending }
                    for row in games {
                        let item = NSMenuItem(title: self.getMoreTitle(row), action: #selector(self.getMoreChosen(_:)), keyEquivalent: "")
                        item.target = self
                        item.representedObject = row
                        item.state = (row[5] == "installed" || row[5] == "update") ? .on : .off
                        sub.addItem(item)
                    }
                    if games.isEmpty {
                        let note = NSMenuItem(title: "The catalog could not be reached — check the network connection", action: nil, keyEquivalent: "")
                        note.isEnabled = false
                        sub.addItem(note)
                    }
                    if !sub.items.isEmpty { sub.addItem(.separator()) }
                    // Games > Install from File… is always offered, and is
                    // the fallback when the catalog cannot be reached.
                    let pick = NSMenuItem(title: "Install from File…", action: #selector(self.getMoreInstallFromFile(_:)), keyEquivalent: "")
                    pick.target = self
                    sub.addItem(pick)
                } else {
                    for row in rows where row[0] == kind {
                        let item = NSMenuItem(title: self.getMoreTitle(row), action: #selector(self.getMoreChosen(_:)), keyEquivalent: "")
                        item.target = self
                        item.representedObject = row
                        item.state = (row[5] == "installed" || row[5] == "update") ? .on : .off
                        sub.addItem(item)
                    }
                }
                guard !sub.items.isEmpty else { continue }
                menu.addItem(withTitle: title, action: nil, keyEquivalent: "").submenu = sub
            }
            menu.popUp(positioning: nil, at: NSPoint(x: self.topBar.getMoreBtn.frame.midX, y: self.topBar.bounds.minY), in: self.topBar)
        }
    }

    private func getMoreTitle(_ row: [String]) -> String {
        var title = "\(row[2])  \(row[3])"
        switch row[5] {
        case "update": title += "  — Update"
        case "staged": title += "  — Restart needed"
        default: break
        }
        return title
    }

    @objc private func getMoreChosen(_ sender: NSMenuItem) {
        guard let row = sender.representedObject as? [String] else { return }
        let remove = row[5] == "installed"
        // The before-notice is an ask: the user can decline or delay before
        // anything is downloaded and the guest restarts.
        let notice = RestartNotice(kind: RestartNoticeKind(catalogKind: row[0], remove: remove),
                                   subjects: [row[2]], phase: .before)
        let alert = NSAlert()
        alert.messageText = notice.beforeTitle()
        alert.informativeText = notice.beforeBody()
        alert.addButton(withTitle: notice.beforeConfirmButton())
        alert.addButton(withTitle: "Not Now")
        alert.beginSheetModal(for: window) { [weak self] reply in
            guard reply == .alertFirstButtonReturn else { return }
            self?.runGetMoreChange(row: row, remove: remove)
        }
    }

    /// Games > Install from File…: pick an unencrypted zip or .ipg game
    /// bundle, check it the way the RepriseOS installer accepts homebrew,
    /// ask, then stage it and restart into it.
    @objc private func getMoreInstallFromFile(_ sender: Any?) {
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
            self?.inspectAndAskLocalGame(url)
        }
    }

    private func inspectAndAskLocalGame(_ url: URL) {
        topBar.systemBtn.title = "Checking \(url.lastPathComponent)…"
        bridge.inspectLocalGame(path: url.path) { [weak self] info, why in
            guard let self else { return }
            self.updateTopBar()
            guard let info, info.count >= 3 else {
                self.showGetMoreAlert("Could not install \(url.lastPathComponent)",
                                      why ?? "That file is not a zip or .ipg game bundle.")
                return
            }
            let kind = info[0], name = info[2]
            let notice = RestartNotice(kind: RestartNoticeKind(catalogKind: kind, remove: false),
                                       subjects: [name], phase: .before)
            let alert = NSAlert()
            alert.messageText = notice.beforeTitle()
            alert.informativeText = notice.beforeBody()
            alert.addButton(withTitle: notice.beforeConfirmButton())
            alert.addButton(withTitle: "Not Now")
            alert.beginSheetModal(for: self.window) { [weak self] reply in
                guard reply == .alertFirstButtonReturn else { return }
                self?.runLocalGameInstall(url: url, kind: kind, name: name)
            }
        }
    }

    private func runLocalGameInstall(url: URL, kind: String, name: String) {
        topBar.systemBtn.title = "Installing \(name)…"
        bridge.installLocalGame(path: url.path, kind: kind, name: name) { [weak self] res in
            guard let self else { return }
            if res.ok {
                DispatchQueue.main.asyncAfter(deadline: .now() + 6.5) { [weak self] in
                    self?.updateTopBar()
                }
            } else {
                self.updateTopBar()
                let why = res.message.replacingOccurrences(of: "error\t", with: "")
                self.showGetMoreAlert("Could not install \(name)", why)
            }
        }
    }

    private func runGetMoreChange(row: [String], remove: Bool) {
        topBar.systemBtn.title = remove ? "Removing \(row[2])…" : "Downloading \(row[2])…"
        bridge.changeCatalogItem(kind: row[0], id: row[1], remove: remove, subjects: [row[2]]) { [weak self] res in
            guard let self else { return }
            if res.ok {
                // The done notice owns the top bar line for a few seconds.
                DispatchQueue.main.asyncAfter(deadline: .now() + 6.5) { [weak self] in
                    self?.updateTopBar()
                }
            } else {
                self.updateTopBar()
                let why = res.message.replacingOccurrences(of: "error\t", with: "")
                self.showGetMoreAlert("Could not change \(row[2])", why)
            }
        }
    }

    private func showGetMoreAlert(_ title: String, _ text: String) {
        let alert = NSAlert()
        alert.messageText = title
        alert.informativeText = text
        alert.beginSheetModal(for: window)
    }

    /// Device menu: read Mac Calendar with EventKit, write Calendars/vPod.ics
    /// on the guest drive, restart the guest.
    @objc private func syncCalendarsFromMac() {
        VpodCalendarSync.buildICS { [weak self] result in
            guard let self else { return }
            switch result {
            case .failure(let why):
                self.showGetMoreAlert("Could not read Mac Calendar", why)
            case .success(let ics):
                let tmp = NSTemporaryDirectory() + "vpod-calendar-\(UUID().uuidString).ics"
                do {
                    try ics.write(toFile: tmp, atomically: true, encoding: .utf8)
                } catch {
                    self.showGetMoreAlert("Could not prepare the calendar", error.localizedDescription)
                    return
                }
                self.topBar.systemBtn.title = "Syncing calendars…"
                self.bridge.saveCalendar(icsPath: tmp, name: VpodCalendarSync.syncedName) { [weak self] res in
                    try? FileManager.default.removeItem(atPath: tmp)
                    guard let self else { return }
                    self.updateTopBar()
                    if res.ok {
                        self.showGetMoreAlert("Calendars synced",
                            (res.json["events"] as? Int).map { "\($0) event(s) copied to vPod's Calendars app." }
                                ?? "Events copied to vPod's Calendars app.")
                    } else {
                        self.showGetMoreAlert("Could not sync calendars", res.message)
                    }
                }
            }
        }
    }

    /// Device menu: import a local iCalendar file into Calendars/.
    @objc private func importCalendarFile() {
        let panel = NSOpenPanel()
        panel.title = "Import a Calendar (.ics)"
        panel.prompt = "Import"
        panel.allowsMultipleSelection = false
        panel.canChooseDirectories = false
        panel.canChooseFiles = true
        if let ics = UTType(filenameExtension: "ics") {
            panel.allowedContentTypes = [ics]
        } else {
            panel.allowedFileTypes = ["ics"]
        }
        panel.beginSheetModal(for: window) { [weak self] reply in
            guard reply == .OK, let url = panel.url, let self else { return }
            self.topBar.systemBtn.title = "Importing calendar…"
            self.bridge.saveCalendar(icsPath: url.path, name: nil) { [weak self] res in
                guard let self else { return }
                self.updateTopBar()
                if res.ok {
                    let events = (res.json["events"] as? Int).map { " (\($0) event(s))" } ?? ""
                    self.showGetMoreAlert("Calendar imported", "\(url.lastPathComponent)\(events) is now in Calendars on the vPod drive.")
                } else {
                    self.showGetMoreAlert("Could not import calendar", res.message)
                }
            }
        }
    }

    /// Device/Quick Menu: download the latest RepriseOS release and vPod
    /// extensions, stop the guest, apply while stopped, then restart.
    @objc private func updateRepriseFromMenu() {
        guard !isStoreBuild else { return }
        guard !bridge.isDriveMounted else {
            showGetMoreAlert("Close the Open Drive first", "Unmount the Finder drive, then update RepriseOS.")
            return
        }
        let alert = NSAlert()
        alert.messageText = "Update RepriseOS and extensions?"
        alert.informativeText = "vPod will download the latest RepriseOS release and the vPod extensions, verify them, stop the guest, install them, then restart it. Your drive and games stay in place."
        alert.addButton(withTitle: "Update")
        alert.addButton(withTitle: "Not Now")
        alert.beginSheetModal(for: window) { [weak self] reply in
            guard reply == .alertFirstButtonReturn, let self else { return }
            self.topBar.systemBtn.title = "Updating RepriseOS…"
            self.bridge.updateFirmware(target: "reprise", label: "RepriseOS") { [weak self] res in
                guard let self else { return }
                self.updateTopBar()
#if VPOD_PLAY
                if res.ok { self.play?.status(res.message) }
#endif
                if !res.ok {
                    self.showGetMoreAlert("Could not update RepriseOS",
                                         res.message.replacingOccurrences(of: "error\t", with: ""))
                }
            }
        }
    }

    @objc private func restartGuestAction() {
        bridge.restart()
    }

#if VPOD_PLAY
    @objc private func changeGameAction() {
        play?.changeGame()
    }
#endif

    /// Device menu Add To Library: the same flow as the Drive popover's —
    /// the songs are copied into iPod_Control/Music the iTunes way, artwork
    /// from their tags lands in iPod_Control/Artwork, and the library syncs
    /// under the restart-notice contract.
    @objc private func addToLibraryFromMenu() {
        guard !bridge.isDriveMounted else {
            hardwareView.statusText = "Close the Open Drive first, then add to the library."
            refreshHardware()
            return
        }
        hardwareView.statusText = "vPod will stop the guest, add to the library, then restart it."
        refreshHardware()
        DriveSafety.pickMediaAndAdd(toLibrary: bridge, progress: { [weak self] line in
            self?.hardwareView.statusText = line
            self?.refreshHardware()
        }, completion: { [weak self] res in
            guard let self else { return }
            self.hardwareView.statusText = res.ok ? "Library synced — vPod restarted."
                                                  : "Could not add to the library: \(res.message)"
            self.refreshHardware()
        })
    }

    private func enableTrackpadWheelMode(_ enabled: Bool) {
        guard hardwareView.setTrackpadWheelMode(enabled) else {
            let alert = NSAlert()
            alert.messageText = enabled ? "Trackpad Wheel Mode unavailable" : "Could not release the cursor"
            alert.informativeText = enabled
                ? "vPod could not capture the cursor. Try again while the vPod window is active."
                : "Press any key to try again."
            alert.beginSheetModal(for: window)
            return
        }
    }

    @objc private func toggleTrackpadWheelMode() {
        enableTrackpadWheelMode(!hardwareView.trackpadWheelMode)
    }

    @objc private func toggleBatteryPassthrough(_ sender: Any?) {
        bridge.setBatteryPassthrough(!bridge.batteryPassthroughEnabled)
    }

    // MARK: - Gaming Extras (save states, pause, rewind)

    @objc private func gamingTogglePause() {
        bridge.gamingTogglePause()
    }

    @objc private func gamingRewindToggle() {
        let holding = bridge.gamingState?.last == "rewinding"
        bridge.gamingRewindHold(!holding)
    }

    @objc private func gamingStepBack() {
        bridge.gamingStep(false)
    }

    @objc private func gamingStepForward() {
        bridge.gamingStep(true)
    }

    @objc private func gamingQuickSave() {
        bridge.gamingQuickSave()
    }

    @objc private func gamingQuickLoad() {
        bridge.gamingQuickLoad()
    }

    @objc private func gamingSaveSlot(_ sender: NSMenuItem) {
        bridge.gamingSave("slot\(sender.tag)")
    }

    @objc private func gamingLoadSlot(_ sender: NSMenuItem) {
        bridge.gamingLoad("slot\(sender.tag)")
    }

    @objc private func toggleTrackpadCapture(_ sender: Any?) {
        let on = !hardwareView.trackpadCaptureEnabled
        hardwareView.trackpadCaptureEnabled = on
        WheelCaptureSettings.setTrackpadEnabled(on)
        updateTopBar()
        if on { showTrackpadLockAccessibilitySheet() }
    }

    @objc private func toggleMouseLock(_ sender: Any?) {
        let on = !hardwareView.mouseLockEnabled
        hardwareView.mouseLockEnabled = on
        WheelCaptureSettings.setMouseLockEnabled(on)
        updateTopBar()
    }

    func validateMenuItem(_ menuItem: NSMenuItem) -> Bool {
        if menuItem.action == #selector(toggleBatteryPassthrough(_:)) {
            menuItem.state = bridge.batteryPassthroughEnabled ? .on : .off
        }
        if menuItem.action == #selector(toggleTrackpadCapture(_:)) {
            menuItem.state = hardwareView.trackpadCaptureEnabled ? .on : .off
        }
        if menuItem.action == #selector(toggleMouseLock(_:)) {
            menuItem.state = hardwareView.mouseLockEnabled ? .on : .off
        }
        let gamingActions = [#selector(gamingTogglePause), #selector(gamingRewindToggle),
                             #selector(gamingStepBack), #selector(gamingStepForward),
                             #selector(gamingQuickSave), #selector(gamingQuickLoad),
                             #selector(gamingSaveSlot(_:)), #selector(gamingLoadSlot(_:))]
        if let action = menuItem.action, gamingActions.contains(action) {
            let live = bridge.gamingExtrasEnabled && bridge.isRunning
            menuItem.isEnabled = live
            if action == #selector(gamingTogglePause) {
                menuItem.title = bridge.gamingState?.paused == true ? "Resume" : "Pause"
            }
            if action == #selector(gamingRewindToggle) {
                menuItem.state = bridge.gamingState?.last == "rewinding" ? .on : .off
            }
            return live
        }
        return true
    }

    @objc private func toggleMountAction() {
        if bridge.isDriveMounted {
            bridge.unmountDriveAndResume { _ in }
        } else {
            bridge.mountDriveInFinder { _ in }
        }
    }

    // MARK: - Automated Key Sequence & Screenshot Verification Support

    private func maybeRunAutoKeys() {
        guard !didStartAutoKeys,
              let spec = ProcessInfo.processInfo.environment["VPOD_AUTO_KEYS"],
              !spec.isEmpty else { return }
        didStartAutoKeys = true
        var t: Double = 0.0
        for raw in spec.split(separator: ",") {
            let tok = raw.trimmingCharacters(in: .whitespaces).lowercased()
            if tok.hasPrefix("wait:") {
                t += Double(tok.dropFirst(5)) ?? 0.5
                continue
            }
            let delay = t
            t += 0.22
            DispatchQueue.main.asyncAfter(deadline: .now() + delay) { [weak self] in
                guard let self else { return }
                switch tok {
                case "down", "s", "e": self.bridge.wheelPulse(down: true)
                case "up", "w", "q": self.bridge.wheelPulse(down: false)
                case "enter", "select": self.bridge.press("\n", releaseDelay: 0.07)
                case "menu", "back": self.bridge.press("M", releaseDelay: 0.085)
                case "play", "space": self.bridge.press("P", releaseDelay: 0.085)
                case "next", "right": self.bridge.press("F", releaseDelay: 0.085)
                case "prev", "left": self.bridge.press("B", releaseDelay: 0.085)
                case "popover:system": self.toggleSystemPopover()
                case "popover:audio": self.toggleAudioPopover()
                case "popover:drive": self.toggleDrivePopover()
                case "popover:settings": self.toggleSettingsPopover()
                case "hold": self.bridge.toggleHold()
                case "getmore": self.showGetMore()
                case "capture:trackpad": self.attemptCapture(.trackpad)
                case "capture:mouse": self.attemptCapture(.mouse)
                case "release": self.hardwareView.setWheelCapture(nil)
                default: break
                }
            }
        }
    }

    /// Scripted captures wait for the window to become active; a background
    /// launch can still be waiting for activation when the auto-key fires.
    private func attemptCapture(_ mode: WheelCapture, attempts: Int = 16) {
        if hardwareView.setWheelCapture(mode) { return }
        guard attempts > 0 else { return }
        DispatchQueue.main.asyncAfter(deadline: .now() + 0.25) { [weak self] in
            self?.attemptCapture(mode, attempts: attempts - 1)
        }
    }

    private func maybeScheduleCapture() {
        guard let path = capturePath, !didScheduleCapture else { return }
        didScheduleCapture = true
        let delay = Double(env("VPOD_CAPTURE_DELAY", "1.2")) ?? 1.2
        let quitAfter = (ProcessInfo.processInfo.environment["VPOD_CAPTURE_QUIT"] == "1")
        DispatchQueue.main.asyncAfter(deadline: .now() + delay) { [weak self] in
            guard let self else { return }
            self.writeWindowPNG(to: path)
            // Also write telemetry JSON if requested for audio/frame verification.
            if let statsPath = ProcessInfo.processInfo.environment["VPOD_STATS_PATH"], !statsPath.isEmpty {
                let stats: [String: Any] = [
                    "system": self.bridge.activeSystem.rawValue,
                    "mode": self.bridge.emulationMode.rawValue,
                    "frames": self.bridge.frameCount,
                    "sample_rate_hz": self.bridge.audio.sampleRate,
                    "pcm_bytes": self.bridge.audio.totalBytesReceived,
                    "pcm_non_silent_bytes": self.bridge.audio.nonSilentBytesReceived,
                    "is_playing": self.bridge.audio.isPlayingAudio,
                    "host_volume": self.bridge.audio.volume,
                    "guest_volume_cb": self.bridge.guestVolumeCb,
                    "guest_volume_percent": self.bridge.guestVolumePercent,
                    "guest_playing": self.bridge.guestPlaying,
                    "now_playing_path": self.bridge.nowPlayingPath,
                    "now_playing_title": self.nowPlaying.model.title,
                    "now_playing_artist": self.nowPlaying.model.artist,
                    "now_playing_album": self.nowPlaying.model.album,
                    "now_playing_playing": self.nowPlaying.model.playing,
                    "now_playing_published": self.nowPlaying.model.shouldPublish,
                    "audio_underruns": self.bridge.audio.underruns,
                ]
                if let d = try? JSONSerialization.data(withJSONObject: stats, options: .prettyPrinted) {
                    try? d.write(to: URL(fileURLWithPath: statsPath))
                }
            }
            if quitAfter {
                DispatchQueue.main.asyncAfter(deadline: .now() + 0.15) {
                    NSApp.terminate(nil)
                }
            }
        }
    }

    /// Capture the rendered Simulator window via the system screencapture tool
    /// (so behindWindow vibrancy and popovers show), falling back to AppKit.
    private func writeWindowPNG(to path: String) {
        let p = Process()
        p.executableURL = URL(fileURLWithPath: "/usr/sbin/screencapture")
        p.arguments = ["-l", String(window.windowNumber), "-x", path]
        p.standardOutput = FileHandle.nullDevice
        p.standardError = FileHandle.nullDevice
        try? p.run()
        p.waitUntilExit()
        if p.terminationStatus == 0,
           let data = try? Data(contentsOf: URL(fileURLWithPath: path)),
           data.count > 1000 { return }
        guard let rep = rootView.bitmapImageRepForCachingDisplay(in: rootView.bounds) else { return }
        rootView.cacheDisplay(in: rootView.bounds, to: rep)
        if let png = rep.representation(using: .png, properties: [:]) {
            try? png.write(to: URL(fileURLWithPath: path))
        }
    }

    // MARK: - Native Menu Bar

    private func setupMainMenu() {
        let mainMenu = NSMenu()

        let appItem = NSMenuItem()
        mainMenu.addItem(appItem)
        let appMenu = NSMenu()
        appMenu.addItem(withTitle: "About vPod", action: #selector(NSApplication.orderFrontStandardAboutPanel(_:)), keyEquivalent: "")
        appMenu.addItem(NSMenuItem.separator())
        appMenu.addItem(withTitle: "Quit vPod", action: #selector(NSApplication.terminate(_:)), keyEquivalent: "q")
        appItem.submenu = appMenu

        let devItem = NSMenuItem()
        mainMenu.addItem(devItem)
        let devMenu = NSMenu(title: "Device")
#if !VPOD_PLAY
        devMenu.addItem(withTitle: "System & Updates…", action: #selector(toggleSystemPopover), keyEquivalent: "1")
#endif
        devMenu.addItem(withTitle: "Audio & Volume…", action: #selector(toggleAudioPopover), keyEquivalent: "2")
#if !VPOD_PLAY
        devMenu.addItem(withTitle: "Drive & Folder Sync…", action: #selector(toggleDrivePopover), keyEquivalent: "3")
        devMenu.addItem(withTitle: "Add To Library…", action: #selector(addToLibraryFromMenu), keyEquivalent: "l")
        devMenu.addItem(withTitle: "Sync Calendars from Mac…", action: #selector(syncCalendarsFromMac), keyEquivalent: "")
        devMenu.addItem(withTitle: "Import Calendar (.ics)…", action: #selector(importCalendarFile), keyEquivalent: "")
        if !isStoreBuild {
            devMenu.addItem(withTitle: "Get More…", action: #selector(showGetMore), keyEquivalent: "g")
        }
        devMenu.addItem(withTitle: "Settings & Developer…", action: #selector(toggleSettingsPopover), keyEquivalent: ",")
#endif
        if !isStoreBuild {
            devMenu.addItem(withTitle: "Update RepriseOS & Extensions…", action: #selector(updateRepriseFromMenu), keyEquivalent: "u")
        }
        devMenu.addItem(NSMenuItem.separator())
        devMenu.addItem(withTitle: "Trackpad Wheel Mode (Any Key to Exit)", action: #selector(toggleTrackpadWheelMode), keyEquivalent: "t")
        devMenu.addItem(withTitle: "Capture Trackpad on Click", action: #selector(toggleTrackpadCapture(_:)), keyEquivalent: "")
        devMenu.addItem(withTitle: "Mouse Lock on Click", action: #selector(toggleMouseLock(_:)), keyEquivalent: "")
        devMenu.addItem(withTitle: "Battery Status Passthrough", action: #selector(toggleBatteryPassthrough(_:)), keyEquivalent: "")
#if VPOD_PLAY
        devMenu.addItem(withTitle: "Expose Full Firmware", action: #selector(toggleExposeFirmware), keyEquivalent: "")
#endif
        devMenu.addItem(withTitle: "Mount / Unmount Finder Drive", action: #selector(toggleMountAction), keyEquivalent: "m")
        let gamingItem = NSMenuItem()
        gamingItem.title = "Gaming Extras"
        let gamingMenu = NSMenu(title: "Gaming Extras")
        func gadd(_ title: String, _ action: Selector, _ key: String = "") {
            let it = NSMenuItem(title: title, action: action, keyEquivalent: key)
            it.target = self
            gamingMenu.addItem(it)
        }
        gadd("Pause / Resume", #selector(gamingTogglePause), "p")
        gadd("Rewind (press to start, again to stop)", #selector(gamingRewindToggle), "w")
        gadd("Step Back", #selector(gamingStepBack), "[")
        gadd("Step Forward", #selector(gamingStepForward), "]")
        gamingMenu.addItem(.separator())
        gadd("Quick Save State", #selector(gamingQuickSave), "s")
        gadd("Quick Load State", #selector(gamingQuickLoad), "S")
        gamingMenu.addItem(.separator())
        for i in 1...3 {
            let save = NSMenuItem(title: "Save Slot \(i)", action: #selector(gamingSaveSlot(_:)), keyEquivalent: "")
            save.tag = i
            save.target = self
            gamingMenu.addItem(save)
            let load = NSMenuItem(title: "Load Slot \(i)", action: #selector(gamingLoadSlot(_:)), keyEquivalent: "")
            load.tag = i
            load.target = self
            gamingMenu.addItem(load)
        }
        gamingItem.submenu = gamingMenu
        devMenu.addItem(gamingItem)
#if VPOD_PLAY
        devMenu.addItem(withTitle: "Change game", action: #selector(changeGameAction), keyEquivalent: "r")
#else
        devMenu.addItem(withTitle: "Restart Guest", action: #selector(restartGuestAction), keyEquivalent: "r")
#endif
        devItem.submenu = devMenu

        NSApp.mainMenu = mainMenu
    }

    func windowDidResignKey(_ notification: Notification) {
        hardwareView?.handleFocusLoss()
    }

    func applicationDidBecomeActive(_ notification: Notification) {
        nowPlaying.setActive(true)
    }

    func applicationDidResignActive(_ notification: Notification) {
        nowPlaying.setActive(false)
        hardwareView?.handleFocusLoss()
    }

    func applicationWillTerminate(_ notification: Notification) {
        hostPower.end()
        _ = hardwareView?.setWheelCapture(nil)
        bridge.stop()
    }

    func applicationShouldTerminateAfterLastWindowClosed(_ sender: NSApplication) -> Bool { true }
}

let app = NSApplication.shared
let delegate = AppDelegate()
app.delegate = delegate
app.setActivationPolicy(.regular)
app.run()
