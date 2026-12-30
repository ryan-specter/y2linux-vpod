// main.swift: Application lifecycle, Simulator window assembly, popover
// routing, keyboard shortcuts, and scripted capture/verification support
// for vPod for macOS.

import Cocoa
import CoreGraphics

final class AppDelegate: NSObject, NSApplicationDelegate, NSWindowDelegate {
    var window: SimulatorWindow!
    var rootView: NSView!
    var topBar: SimulatorTopBar!
    var hardwareView: IPodHardwareView!
    let bridge = RunnerBridge()
    var activePopover: NSPopover?

    private var capturePath: String?
    private var didScheduleCapture = false
    private var didStartAutoKeys = false

    func applicationDidFinishLaunching(_ notification: Notification) {
        capturePath = ProcessInfo.processInfo.environment["VPOD_CAPTURE_PATH"]
        if let appearance = ProcessInfo.processInfo.environment["VPOD_APPEARANCE"]?.lowercased(),
           appearance == "dark" || appearance == "light" {
            NSApp.appearance = NSAppearance(named: appearance == "dark" ? .darkAqua : .aqua)
        }

        // Default to Rockbox on App Store compliant builds unless user installed firmware.
        if isStoreBuild && UserDefaults.standard.string(forKey: "vpod.guestSystem") == nil {
            bridge.selectSystem(.rockbox)
        }

        window = SimulatorWindow(
            contentRect: NSRect(x: 0, y: 0, width: windowW, height: windowH),
            styleMask: [.borderless, .miniaturizable],
            backing: .buffered,
            defer: false
        )
        window.title = isStoreBuild ? "Rockbox UI Simulator" : "vPod — iPod Classic Simulator"
        window.isOpaque = false
        window.backgroundColor = .clear
        window.hasShadow = false
        window.isMovableByWindowBackground = false
        window.isReleasedWhenClosed = false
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
            audioAction: #selector(toggleAudioPopover),
            driveAction: #selector(toggleDrivePopover),
            settingsAction: #selector(toggleSettingsPopover)
        )
        rootView.addSubview(topBar)

        let bodyRect = NSRect(x: simPadX, y: simPadBottom, width: chassisW, height: chassisH)
        hardwareView = IPodHardwareView(frame: bodyRect, bridge: bridge)
        if let fRaw = ProcessInfo.processInfo.environment["VPOD_FINISH"]
            ?? UserDefaults.standard.string(forKey: "vpod.finish"),
           let f = ShellFinish(rawValue: fRaw) {
            hardwareView.finish = f
        }
        hardwareView.onPowerOnRequested = { [weak self] in self?.bridge.start() }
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

        bindBridge()
        setupMainMenu()

        window.center()
        window.makeKeyAndOrderFront(nil)
        window.makeFirstResponder(hardwareView)
        NSApp.activate(ignoringOtherApps: true)

        updateTopBar()
        bridge.start()
        // Fallback timeout only if the guest never delivers a first frame.
        if capturePath != nil {
            let timeout = Double(env("VPOD_CAPTURE_TIMEOUT", "60.0")) ?? 60.0
            DispatchQueue.main.asyncAfter(deadline: .now() + timeout) { [weak self] in
                self?.maybeScheduleCapture()
            }
        }
    }

    private func bindBridge() {
        bridge.onStatus = { [weak self] text in
            guard let self else { return }
            self.hardwareView.statusText = text
            self.refreshHardware()
        }
        bridge.onBacklight = { [weak self] level in
            guard let self else { return }
            self.hardwareView.backlightLevel = level
            self.refreshHardware()
        }
        bridge.onStateChanged = { [weak self] in
            self?.updateTopBar()
            self?.refreshHardware()
        }
        bridge.onFrame = { [weak self] image in
            guard let self else { return }
            self.hardwareView.panelImage = image
            self.maybeRunAutoKeys()
            self.maybeScheduleCapture()
        }
        bridge.onExit = { [weak self] code in
            guard let self else { return }
            self.hardwareView.statusText = "Guest exited (\(code))"
            self.refreshHardware()
        }
        bridge.audio.onStateChange = { [weak self] _, _ in
            self?.updateTopBar()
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
        add("Restart Guest", #selector(restartGuestAction))
        menu.addItem(.separator())
        add("System & Updates…", #selector(toggleSystemPopover))
        add("Audio & Volume…", #selector(toggleAudioPopover))
        add("Drive & Folder Sync…", #selector(toggleDrivePopover))
        add("Shell & Developer…", #selector(toggleSettingsPopover))
        menu.addItem(.separator())
        let hold = NSMenuItem(title: "Hold Switch", action: #selector(toggleHoldFromMenu), keyEquivalent: "")
        hold.target = self
        hold.state = bridge.isHoldOn ? .on : .off
        menu.addItem(hold)
        add("Trackpad Wheel Mode", #selector(toggleTrackpadWheelMode))
        add(bridge.isDriveMounted ? "Unmount Finder Drive" : "Mount Finder Drive", #selector(toggleMountAction))
        NSMenu.popUpContextMenu(menu, with: event, for: view)
    }

    @objc private func toggleHoldFromMenu() {
        hardwareView.toggleHoldSwitch()
        updateTopBar()
    }

    private func updateTopBar() {
        topBar.update(
            system: bridge.activeSystem,
            mode: bridge.emulationMode,
            muted: bridge.audio.isMuted,
            playing: bridge.audio.isPlayingAudio,
            mounted: bridge.isDriveMounted,
            holdOn: bridge.isHoldOn
        )
        if hardwareView.trackpadWheelMode {
            topBar.systemBtn.title = "Press any key to exit"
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

    @objc private func toggleSettingsPopover() {
        let vc = SettingsPopoverController(
            bridge: bridge,
            finish: hardwareView.finish,
            trackpadWheelActive: hardwareView.trackpadWheelMode,
            onFinishChanged: { [weak self] newFinish in
                guard let self else { return }
                self.hardwareView.finish = newFinish
                UserDefaults.standard.set(newFinish.rawValue, forKey: "vpod.finish")
                self.refreshHardware()
            },
            onTrackpadWheelChanged: { [weak self] active in
                guard let self else { return }
                self.activePopover?.performClose(nil)
                self.activePopover = nil
                self.enableTrackpadWheelMode(active)
            }
        )
        togglePopover(from: topBar.settingsBtn, controller: vc)
    }

    @objc private func restartGuestAction() {
        bridge.restart()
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
                default: break
                }
            }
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
        devMenu.addItem(withTitle: "System & Updates…", action: #selector(toggleSystemPopover), keyEquivalent: "1")
        devMenu.addItem(withTitle: "Audio & Volume…", action: #selector(toggleAudioPopover), keyEquivalent: "2")
        devMenu.addItem(withTitle: "Drive & Folder Sync…", action: #selector(toggleDrivePopover), keyEquivalent: "3")
        devMenu.addItem(withTitle: "Shell & Developer…", action: #selector(toggleSettingsPopover), keyEquivalent: ",")
        devMenu.addItem(NSMenuItem.separator())
        devMenu.addItem(withTitle: "Trackpad Wheel Mode (Any Key to Exit)", action: #selector(toggleTrackpadWheelMode), keyEquivalent: "t")
        devMenu.addItem(withTitle: "Mount / Unmount Finder Drive", action: #selector(toggleMountAction), keyEquivalent: "m")
        devMenu.addItem(withTitle: "Restart Guest", action: #selector(restartGuestAction), keyEquivalent: "r")
        devItem.submenu = devMenu

        NSApp.mainMenu = mainMenu
    }

    func windowDidResignKey(_ notification: Notification) {
        hardwareView?.setTrackpadWheelMode(false)
    }

    func applicationDidResignActive(_ notification: Notification) {
        hardwareView?.setTrackpadWheelMode(false)
    }

    func applicationWillTerminate(_ notification: Notification) {
        hardwareView?.setTrackpadWheelMode(false)
        bridge.stop()
    }

    func applicationShouldTerminateAfterLastWindowClosed(_ sender: NSApplication) -> Bool { true }
}

let app = NSApplication.shared
let delegate = AppDelegate()
app.delegate = delegate
app.setActivationPolicy(.regular)
app.run()
