// UIKit app: scene setup, the host view that shows guest frames and feeds
// touches to VpodTouchWheel, and the Controls menu. Layout follows the
// window's size and reserved regions, never the device model.

#if canImport(UIKit) && os(iOS)
import UIKit
import MediaPlayer
import UniformTypeIdentifiers

@main
final class VpodAppDelegate: UIResponder, UIApplicationDelegate {
    func application(_ application: UIApplication, configurationForConnecting session: UISceneSession,
                     options: UIScene.ConnectionOptions) -> UISceneConfiguration {
        let c = UISceneConfiguration(name: nil, sessionRole: session.role)
        // An external display only mirrors; the one guest stays on the phone.
        if session.role == .windowApplication { c.delegateClass = VpodSceneDelegate.self }
        return c
    }
}

final class VpodSceneDelegate: UIResponder, UIWindowSceneDelegate {
    var window: UIWindow?
    /// One guest per process: the runner keeps global state.
    static let host = VpodHostViewController()
    /// Blank screen under the host, so the navigation controller has a system
    /// back button and back swipe. Tapping the back button is MENU/BACK and
    /// never pops; the back swipe is the wheel's left-edge swipe.
    private static let root: UIViewController = {
        let vc = UIViewController()
        vc.title = "Menu"
        vc.view.backgroundColor = .black
        return vc
    }()

    func scene(_ scene: UIScene, willConnectTo session: UISceneSession, options: UIScene.ConnectionOptions) {
        guard let ws = scene as? UIWindowScene else { return }
        let w = UIWindow(windowScene: ws)
        if let parent = Self.host.parent {
            Self.host.willMove(toParent: nil)
            Self.host.view.removeFromSuperview()
            Self.host.removeFromParent()
            parent.dismiss(animated: false)
        }
        let nav = UINavigationController(rootViewController: Self.root)
        nav.setViewControllers([Self.root, Self.host], animated: false)
        nav.setNavigationBarHidden(true, animated: false)
        nav.interactivePopGestureRecognizer?.isEnabled = false
        if #available(iOS 26.0, *) { nav.interactiveContentPopGestureRecognizer?.isEnabled = false }
        w.rootViewController = nav
        w.makeKeyAndVisible()
        window = w
    }
    func sceneWillResignActive(_ scene: UIScene) { Self.host.suspend() }
    func sceneDidBecomeActive(_ scene: UIScene) { Self.host.resume() }
}

/// View that draws through a closure and never takes touches.
private final class Canvas: UIView {
    var paint: (CGContext) -> Void = { _ in }
    override init(frame: CGRect) {
        super.init(frame: frame)
        isOpaque = false
        backgroundColor = .clear
        isUserInteractionEnabled = false
        contentMode = .redraw
    }
    required init?(coder: NSCoder) { fatalError() }
    override func draw(_ rect: CGRect) {
        if let ctx = UIGraphicsGetCurrentContext() { paint(ctx) }
    }
}

/// Root view. Reads reserved regions in updateConstraints, where UIKit
/// tracks them and calls again when the fold changes.
private final class Surface: UIView {
    var fold: CGRect?
    var occlusions: [CGRect] = []
    var onTouch: (Set<UITouch>, UITouch.Phase, UIEvent?) -> Void = { _, _, _ in }

    override class var requiresConstraintBasedLayout: Bool { true }

    override func updateConstraints() {
        readRegions()
        super.updateConstraints()
    }

    /// Refresh `fold` and `occlusions` from UIKit. Does nothing before iOS 27.1.
    func readRegions() {
        #if VPOD_DUO_SDK
        if #available(iOS 27.1, *) {
            // The inactive fold counts too, so folding leaves the controls in place.
            // A flat fold may have no thickness; keep a 40 pt band either way.
            let f = reservedRegions(kind: .division, options: .includeInactive).first.map { r -> CGRect in
                let b = r.frame
                return b.insetBy(dx: -max(0, 40 - b.width) / 2, dy: -max(0, 40 - b.height) / 2)
            }
            let o = reservedRegions(kind: .occlusion).map(\.frame)
            if f != fold || o != occlusions { fold = f; occlusions = o; setNeedsLayout() }
        }
        #endif
    }
    override func touchesBegan(_ t: Set<UITouch>, with e: UIEvent?) { onTouch(t, .began, e) }
    override func touchesMoved(_ t: Set<UITouch>, with e: UIEvent?) { onTouch(t, .moved, e) }
    override func touchesEnded(_ t: Set<UITouch>, with e: UIEvent?) { onTouch(t, .ended, e) }
    override func touchesCancelled(_ t: Set<UITouch>, with e: UIEvent?) { onTouch(t, .cancelled, e) }
}

final class VpodHostViewController: UIViewController, UIDocumentPickerDelegate, MPMediaPickerControllerDelegate {
    private let defaults = UserDefaults.standard
    private let session = VpodSession()
    private let input: VpodInput
    private let wheel = VpodTouchWheel()
    private let haptics = VpodHaptics()
    private lazy var media = VpodMediaSessionBridge { [weak self] in self?.session.send($0) }
    private lazy var gamepad = VpodGamepadBridge(
        onKeys: { [weak self] in guard let self else { return }; self.lastInput = self.now; self.session.send($0) },
        onMenu: { [weak self] in self?.menuButton.sendActions(for: .menuActionTriggered) },
        onRewind: { [weak self] in
            guard let self, VpodGamingExtrasSettings.isEnabled(self.defaults) else { return }
            self.session.sendGamingCommand("rewind", "back")
        }
    )

    private let surface = Surface()
    private let body = Canvas()
    private let feedback = Canvas()
    private let panel = UIView()
    private let status = UILabel()
    private let hint = UILabel()
    private let overlay = VpodFloatingWheelView()
    private let holdButton = UIButton(type: .system)
    private let menuButton = UIButton(type: .system)

    private var layout: VpodLayout?
    private var link: CADisplayLink?
    private var ids: [ObjectIdentifier: Int] = [:]
    private var nextID = 0
    private var pickingFirmware = false
    private var savedBrightness: CGFloat?
    private var firstLevel: Int?
    private var lastBatteryJson: String?
    private var lastInput = -100.0
    private var stopped = false
    private var didStart = false
    private var rewindEnabled = false
    #if VPOD_PLAY
    private var playGameRunning = false
    private var exposeFullFirmware: Bool {
        get { defaults.bool(forKey: "vpod.play.exposeFullFirmware") }
        set { defaults.set(newValue, forKey: "vpod.play.exposeFullFirmware") }
    }
    #endif

    private var fullSurface: Bool {
        get { defaults.bool(forKey: "fullSurface") }
        set { defaults.set(newValue, forKey: "fullSurface") }
    }

    init() {
        #if VPOD_STORE_BUILD
        let flavour = VpodBuildFlavour.storeCompliant
        #else
        let flavour = VpodBuildFlavour.sideload
        #endif
        let d = UserDefaults.standard
        input = VpodInput(flavour: flavour,
                          mode: VpodEmulationMode(rawValue: d.string(forKey: "mode") ?? "") ?? .performance,
                          system: VpodGuestSystem(rawValue: d.string(forKey: "system") ?? ""),
                          isPhone: UIDevice.current.userInterfaceIdiom == .phone,
                          devUnlocked: d.bool(forKey: "devUnlocked"))
        // Older installs that had picked the stock firmware fold into iPod
        // Classic with the RepriseOS toggle off.
        let legacyStock = input.system == .osos
        if legacyStock {
            input.system = .repriseOS
            d.set(VpodGuestSystem.repriseOS.rawValue, forKey: "system")
        }
        let storedRaw: Bool? = d.object(forKey: "rawFirmware") == nil ? nil : d.bool(forKey: "rawFirmware")
        input.rawFirmware = VpodInput.restoredRawFirmware(stored: storedRaw, legacyStock: legacyStock)
        super.init(nibName: nil, bundle: nil)
    }
    required init?(coder: NSCoder) { fatalError() }

    override func loadView() { view = surface }
    override var canBecomeFirstResponder: Bool { true }
    // Keep a spin near the bottom edge from leaving the app, and let the
    // left-edge back swipe reach the wheel on iPhone Duo's inner display,
    // where the system otherwise claims side-edge swipes first.
    override var preferredScreenEdgesDeferringSystemGestures: UIRectEdge { [.bottom, .left, .right] }
    override var prefersHomeIndicatorAutoHidden: Bool { true }

    private var dark: Bool { traitCollection.userInterfaceStyle == .dark }
    private var now: Double { CACurrentMediaTime() }

    override func viewDidLoad() {
        super.viewDidLoad()
        surface.isMultipleTouchEnabled = true
        surface.onTouch = { [weak self] in self?.touch($0, $1, $2) }
        #if VPOD_DUO_SDK
        if #available(iOS 27.1, *) {
            // The hinge only prompts a fresh read; layout comes from the regions.
            surface.addInteraction(UIHingeInteraction { [weak self] _, _ in self?.surface.setNeedsLayout() })
        }
        #endif

        body.paint = { [unowned self] ctx in
            guard let l = self.layout else { return }
            VpodWheelArt.drawBody(ctx, bounds: self.body.bounds, screen: l.screen, dark: self.dark)
            if let w = l.wheel { VpodWheelArt.drawWheel(ctx, w, dark: self.dark) }
        }
        feedback.paint = { [unowned self] ctx in
            guard let w = self.layout?.wheel, self.wheel.onFixedWheel else { return }
            ctx.translateBy(x: -self.feedback.frame.minX, y: -self.feedback.frame.minY)
            VpodWheelArt.drawFeedback(ctx, w, held: self.wheel.heldButtons, finger: self.wheel.finger, dark: self.dark)
        }
        panel.backgroundColor = .black
        panel.isUserInteractionEnabled = false
        panel.layer.cornerRadius = 4
        panel.layer.masksToBounds = true
        panel.layer.magnificationFilter = .nearest
        panel.layer.minificationFilter = .trilinear
        panel.isAccessibilityElement = true
        panel.accessibilityLabel = "iPod screen"
        // VoiceOver takes raw touches, so the wheel's actions are offered here too.
        let actions: [(String, [UInt8])] = [("Scroll Down", [VpodKeyByte.wheelDown]), ("Scroll Up", [VpodKeyByte.wheelUp])]
            + VpodWheelButton.allCases.map { ($0.name, $0.click) }
        panel.accessibilityCustomActions = actions.map { name, bytes in
            UIAccessibilityCustomAction(name: name) { [weak self] _ in
                guard let self, !input.holdOn, session.running else { return false }
                session.send(bytes)
                return true
            }
        }

        status.numberOfLines = 0
        status.textAlignment = .center
        status.font = .systemFont(ofSize: 15, weight: .medium)
        status.textColor = UIColor(white: 0.85, alpha: 1)
        hint.text = "Backlight is low"
        hint.font = .systemFont(ofSize: 12, weight: .semibold)
        hint.textColor = .systemYellow
        hint.textAlignment = .center
        hint.backgroundColor = UIColor(white: 0, alpha: 0.7)
        hint.isHidden = true

        holdButton.addAction(UIAction { [weak self] _ in self?.toggleHold() }, for: .primaryActionTriggered)
        holdButton.accessibilityLabel = "Hold switch"
        menuButton.showsMenuAsPrimaryAction = true
        menuButton.menu = UIMenu(children: [UIDeferredMenuElement.uncached { [weak self] done in done(self?.menuItems() ?? []) }])

        [body, feedback, panel, status, hint, overlay, holdButton, menuButton].forEach(surface.addSubview)

        wheel.feel = VpodWheelFeel(rawValue: defaults.string(forKey: "feel") ?? "") ?? .stepped
        wheel.pressureEnabled = traitCollection.forceTouchCapability == .available
        wheel.send = { [unowned self] in lastInput = now; session.send($0) }
        haptics.enabled = !defaults.bool(forKey: "noHaptics")
        // The system back button (iPhone Duo's bar, or a navigation bar) is
        // the iPod MENU/BACK button. Setting backAction replaces the pop, so
        // the host screen stays.
        if #available(iOS 16.0, *) {
            navigationItem.backAction = UIAction(title: "Menu", image: UIImage(systemName: "chevron.backward")) { [weak self] _ in
                self?.backToMenu()
            }
        }
        session.muted = defaults.bool(forKey: "muted")
        UIDevice.current.isBatteryMonitoringEnabled = true
        for name in [UIDevice.batteryLevelDidChangeNotification, UIDevice.batteryStateDidChangeNotification] {
            NotificationCenter.default.addObserver(forName: name, object: nil, queue: .main) { [weak self] _ in
                self?.updateBattery()
            }
        }
        Timer.scheduledTimer(withTimeInterval: 1.0, repeats: true) { [weak self] _ in self?.updateBattery() }

        session.onFrame = { [unowned self] img in
            CATransaction.begin()
            CATransaction.setDisableActions(true)
            panel.layer.contents = img
            CATransaction.commit()
            status.isHidden = true
        }
        session.onEvent = { [unowned self] in handle($0, $1) }
        session.onStatus = { [unowned self] in show($0) }
        session.onStopped = { [unowned self] reset in
            if reset { boot(); return }
            wheel.cancel(time: now)
            stopped = true
            setDisplayAwake(false)
            refresh()
            show("\(input.system.title) stopped.\nTap the centre button to start it again.")
        }
        if #available(iOS 17.0, *) {
            registerForTraitChanges([UITraitUserInterfaceStyle.self, UITraitForceTouchCapability.self]) { (vc: VpodHostViewController, _) in
                vc.traitsChanged()
            }
            #if VPOD_DUO_SDK
            if #available(iOS 27.1, *) {
                registerForTraitChanges(UITraitCollection.systemTraitsAffectingVerticalBarEdge) { (vc: VpodHostViewController, _) in
                    vc.view.setNeedsLayout()
                }
            }
            #endif
        }
        media.activate()
        gamepad.start()
        updateBar()
    }

    /// Dark mode, Force Touch availability and the Duo vertical bar are read
    /// again when traits change. iOS 17+ uses registerForTraitChanges; older
    /// iOS (iPhone 6s runs iOS 15) uses traitCollectionDidChange.
    private func traitsChanged() {
        wheel.pressureEnabled = traitCollection.forceTouchCapability == .available
        body.setNeedsDisplay()
        updateBar()
        view.setNeedsLayout()
    }

    override func traitCollectionDidChange(_ previous: UITraitCollection?) {
        super.traitCollectionDidChange(previous)
        if #available(iOS 17.0, *) { return }
        traitsChanged()
    }

    override func viewDidAppear(_ animated: Bool) {
        super.viewDidAppear(animated)
        becomeFirstResponder()
        guard !didStart else { return }
        didStart = true
        startAfterOnboarding()
    }

    /// iPhone Duo presents bars (and their back button) vertically along the
    /// side of the display in some poses. Show the navigation bar there so the
    /// system back button is available and mapped to MENU/BACK; ordinary
    /// phones and iPads keep the bar hidden and use the on-screen wheel.
    private var usesVerticalBar: Bool {
        #if VPOD_DUO_SDK
        if #available(iOS 27.1, *) { return traitCollection.verticalBarEdge != .unspecified }
        #endif
        return false
    }

    private func updateSystemBar() {
        guard let nav = navigationController else { return }
        let show = usesVerticalBar
        if nav.isNavigationBarHidden == show { nav.setNavigationBarHidden(!show, animated: false) }
    }

    /// The system back button is the iPod MENU/BACK button.
    private func backToMenu() {
        guard session.running, !input.holdOn else { return }
        lastInput = now
        session.send(VpodWheelButton.menu.click)
        haptics.play(.click)
    }

    private var driveDeletedNoticeShown = false

    private func boot() {
        wheel.cancel(time: now)
        wheel.clickerOn = true // a fresh runner reports its clicker state (kind 8)
        haptics.clickerOn = true
        input.holdOn = false // a fresh runner starts unlocked
        restoreBrightness()
        firstLevel = nil
        wheel.padPerStep = input.system.isProprietaryApple ? 10 : 5
        stopped = false
        rewindEnabled = false
        #if VPOD_PLAY
        playGameRunning = false
        updatePlayVeil()
        #endif
        updateBattery()
        updateBar()
        let gxOn = VpodGamingExtrasSettings.isEnabled(defaults)
        let gxGame: String
        #if VPOD_PLAY
        gxGame = VpodPlayStore.lastGameId.isEmpty ? input.system.rawValue : VpodPlayStore.lastGameId
        #else
        gxGame = input.system.rawValue
        #endif
        session.start(input.system, mode: input.mode, repriseos: !input.rawFirmware,
                      gamingExtras: gxOn, gamingGame: gxGame)
        setDisplayAwake(true)
        driveDeletedNoticeShown = false
        // The Drive folder was deleted in Files before this launch: vPod made
        // it again in init. Say so once, never on a fresh install.
        if session.driveRecreated, defaults.bool(forKey: "onboarded") {
            alert("vPod's drive folder was gone",
                  "The Drive folder in Files had been deleted. vPod made it again and starts fresh — anything that was in it is gone. Nothing outside vPod's drive was touched.")
        }
        session.driveRecreated = false
    }

    #if VPOD_PLAY
    private func updatePlayVeil() {
        let visible = playGameRunning || exposeFullFirmware
        panel.isHidden = !visible
        if !visible {
            status.text = "Starting game…"
            status.isHidden = false
        }
    }
    #endif

    // MARK: First-run storage onboarding

    /// Onboarding runs once, on the first start: where the drive lives (the
    /// app sandbox is iOS's answer) and whether a drive that already holds
    /// content keeps it or starts fresh. A fresh start is only ever this
    /// explicit choice or the Storage row in Controls.
    private func startAfterOnboarding() {
        if defaults.bool(forKey: "onboarded") { boot(); return }
        let a = UIAlertController(
            title: "Where vPod keeps its drive",
            message: "The drive lives in the app's Documents folder — open it in Files under vPod. vPod seeds what the guest needs and never touches anything else; music you add joins the guest library.",
            preferredStyle: .alert)
        a.addAction(UIAlertAction(title: "Keep Everything", style: .default) { [unowned self] _ in
            defaults.set(true, forKey: "onboarded")
            boot()
        })
        if session.driveHasContent {
            a.addAction(UIAlertAction(title: "Start Fresh…", style: .destructive) { [unowned self] _ in
                confirmStartFresh { [unowned self] in
                    defaults.set(true, forKey: "onboarded")
                    boot()
                }
            })
        }
        a.addAction(UIAlertAction(title: "Not Now", style: .cancel) { [unowned self] _ in
            defaults.set(true, forKey: "onboarded")
            boot()
        })
        present(a, animated: true)
    }

    /// The destructive second confirmation before anything is erased.
    private func confirmStartFresh(afterKeep: @escaping () -> Void) {
        let a = UIAlertController(
            title: "Start fresh from an empty drive?",
            message: "vPod's own drive files are erased: the music, videos, photos, extensions and settings it put there — everything in its Drive folder.",
            preferredStyle: .alert)
        a.addAction(UIAlertAction(title: "Erase vPod's Drive Files", style: .destructive) { [unowned self] _ in
            show("Starting fresh…")
            session.startFresh { [unowned self] err in
                if let err { alert("Start fresh", err) }
                boot()
            }
        })
        a.addAction(UIAlertAction(title: "Keep Everything", style: .cancel) { _ in afterKeep() })
        present(a, animated: true)
    }

    private var batteryEnabled: Bool { !defaults.bool(forKey: "noBatteryPassthrough") }

    /// Pass the phone's battery level and charger state to the runner's power file.
    /// The simulator and desktop report an unknown state or a negative level, so
    /// they stay at 100 % on battery with no bolt or Charged mark.
    private func updateBattery() {
        // A Drive folder deleted in Files while the guest ran: stop the guest
        // the normal way, make the folder again, and say so once. vPod erases
        // nothing; what was in the folder is already gone.
        if session.running, !session.drivePresent, !driveDeletedNoticeShown {
            driveDeletedNoticeShown = true
            try? FileManager.default.createDirectory(at: session.drive, withIntermediateDirectories: true)
            boot()
            alert("vPod's drive folder was deleted",
                  "vPod stopped cleanly, made the Drive folder again, and started fresh. Anything that was in it is gone — it was deleted outside vPod. Nothing else was touched.")
            return
        }
        let device = UIDevice.current
        let state: VpodBatteryLevelState
        switch device.batteryState {
        case .unplugged: state = .unplugged
        case .charging: state = .charging
        case .full: state = .full
        @unknown default: state = .unknown
        }
        let sample = VpodBatterySample.evaluate(enabled: batteryEnabled, level: device.batteryLevel, state: state)
        let url = VpodBatterySample.powerFileURL
        if sample.json != lastBatteryJson {
            do {
                try sample.write(to: url)
                lastBatteryJson = sample.json
            } catch {
                NSLog("vpod battery: %@", "\(error)")
            }
        }
        vpod_ios_set_host_power(url.path)
    }

    private func show(_ text: String) {
        panel.layer.contents = nil
        status.text = text
        status.isHidden = false
    }

    // MARK: Layout

    override func viewDidLayoutSubviews() {
        super.viewDidLayoutSubviews()
        surface.readRegions()
        updateSystemBar()
        let safe = surface.bounds.inset(by: surface.safeAreaInsets)
        let l = VpodLayout.compute(safe: safe, fold: surface.fold, occlusions: surface.occlusions, fill: fullSurface)
        guard l != layout else { return }
        wheel.cancel(time: now)
        wheel.floating = VpodFloatingWheelState()
        layout = l
        body.frame = surface.bounds
        overlay.frame = surface.bounds
        panel.frame = l.screen
        status.frame = l.screen.insetBy(dx: 20, dy: 20)
        hint.frame = CGRect(x: l.screen.minX, y: l.screen.maxY - 22, width: l.screen.width, height: 22)
        holdButton.frame = CGRect(x: l.toolbar.minX, y: l.toolbar.minY, width: 96, height: l.toolbar.height)
        let mw = min(200, l.toolbar.width - 104)
        menuButton.frame = CGRect(x: l.toolbar.maxX - mw, y: l.toolbar.minY, width: mw, height: l.toolbar.height)
        wheel.fixed = l.wheel
        wheel.surface = fullSurface ? l.deck : nil
        wheel.area = safe
        if let w = l.wheel {
            let r = w.radius + 12
            feedback.frame = CGRect(x: w.center.x - r, y: w.center.y - r, width: 2 * r, height: 2 * r)
        }
        feedback.isHidden = l.wheel == nil
        body.setNeedsDisplay()
        refresh()
        #if targetEnvironment(simulator)
        NSLog("vpod layout bounds=%@ safe=%@ fold=%@ screen=%@ wheel=%@", "\(surface.bounds)", "\(safe)",
              "\(String(describing: surface.fold))", "\(l.screen)", "\(String(describing: l.wheel))")
        #endif
    }

    private func updateBar() {
        var h = UIButton.Configuration.filled()
        h.cornerStyle = .capsule
        h.title = "HOLD"
        h.image = UIImage(systemName: input.holdOn ? "lock.fill" : "lock.open")
        h.preferredSymbolConfigurationForImage = .init(pointSize: 12, weight: .semibold)
        h.imagePadding = 6
        h.baseBackgroundColor = input.holdOn ? UIColor(red: 1, green: 0.42, blue: 0.06, alpha: 1) : UIColor(white: dark ? 0.28 : 0.80, alpha: 1)
        h.baseForegroundColor = input.holdOn ? .black : .label
        h.titleTextAttributesTransformer = .init { var a = $0; a.font = .systemFont(ofSize: 13, weight: .semibold); return a }
        holdButton.configuration = h
        holdButton.accessibilityValue = input.holdOn ? "On" : "Off"

        var m = h
        m.title = input.system.title
        m.image = UIImage(systemName: "chevron.down")
        m.imagePlacement = .trailing
        m.titleLineBreakMode = .byTruncatingTail
        m.baseBackgroundColor = UIColor(white: dark ? 0.28 : 0.80, alpha: 1)
        m.baseForegroundColor = .label
        menuButton.configuration = m
        menuButton.accessibilityLabel = "Controls, \(input.system.title)"
    }

    // MARK: Touch

    private func id(_ t: UITouch) -> Int {
        let k = ObjectIdentifier(t)
        if let i = ids[k] { return i }
        nextID += 1
        ids[k] = nextID
        return nextID
    }

    private func sample(_ t: UITouch) -> VpodPressure {
        VpodPressure(force: Double(t.force), maximum: Double(t.maximumPossibleForce))
    }

    private func touch(_ touches: Set<UITouch>, _ phase: UITouch.Phase, _ event: UIEvent?) {
        let t = now
        switch phase {
        case .began:
            if !session.running {
                if stopped, let p = touches.first?.location(in: surface),
                   layout?.screen.contains(p) == true || layout?.wheel?.button(p) == .select { boot() }
                return
            }
            guard !input.holdOn else { return }
            haptics.prepare()
            if !wheel.isActive, let p = touches.first?.location(in: surface) { confineFloating(to: p) }
            var pressures: [Int: VpodPressure] = [:]
            let samples = touches.map { f -> (id: Int, at: CGPoint) in
                let i = id(f)
                pressures[i] = sample(f)
                return (i, f.location(in: surface))
            }
            wheel.began(samples, pressures: pressures, time: t)
        case .moved:
            // Force Touch / Apple Pencil force changes arrive on moved touches,
            // and a stationary finger can change pressure too. Samples go in
            // together so a multi-finger press emits its edges in button order.
            var seen = Set<ObjectIdentifier>()
            var samples: [(id: Int, force: Double, maximum: Double)] = []
            for f in touches {
                seen.insert(ObjectIdentifier(f))
                let s = sample(f)
                samples.append((id(f), s.force, s.maximum))
            }
            for f in event?.allTouches ?? [] where !seen.contains(ObjectIdentifier(f)) {
                guard let i = ids[ObjectIdentifier(f)] else { continue }
                let s = sample(f)
                samples.append((i, s.force, s.maximum))
            }
            wheel.pressures(samples, time: t)
            let movedTouches = touches.sorted { id($0) < id($1) }
            for f in movedTouches { wheel.moved(id(f), to: f.location(in: surface), time: t) }
        case .ended:
            let endedTouches = touches.sorted { (ids[ObjectIdentifier($0)] ?? Int.max) < (ids[ObjectIdentifier($1)] ?? Int.max) }
            for f in endedTouches { wheel.ended(id(f), time: t); ids[ObjectIdentifier(f)] = nil }
        default:
            wheel.cancel(time: t)
            ids = [:]
        }
        refresh()
        if link == nil {
            link = CADisplayLink(target: self, selector: #selector(step))
            link?.add(to: .main, forMode: .common)
        }
    }

    /// Keep a floating wheel on the side of the fold where the gesture began.
    private func confineFloating(to p: CGPoint) {
        var a = surface.bounds.inset(by: surface.safeAreaInsets)
        if let f = surface.fold, a.intersects(f) {
            if f.height > f.width {
                a = p.x < f.midX ? CGRect(x: a.minX, y: a.minY, width: f.minX - a.minX, height: a.height)
                                 : CGRect(x: f.maxX, y: a.minY, width: a.maxX - f.maxX, height: a.height)
            } else {
                a = p.y < f.midY ? CGRect(x: a.minX, y: a.minY, width: a.width, height: f.minY - a.minY)
                                 : CGRect(x: a.minX, y: f.maxY, width: a.width, height: a.maxY - f.maxY)
            }
        }
        if a != wheel.area { wheel.floating = VpodFloatingWheelState() }
        wheel.area = a
    }

    @objc private func step() {
        let before = wheel.heldButtons
        wheel.tick(time: now)
        wheel.stampFreeScrollCue(now: now)
        if wheel.floating.isVisible {
            if !wheel.isActive { wheel.floating.tick(now: now) }
            overlay.wheelState = wheel.floating
        }
        if before != wheel.heldButtons { refresh() }
        if !wheel.isActive && !wheel.floating.isVisible && !wheel.hasPendingEdges { link?.invalidate(); link = nil }
    }

    private func refresh() {
        feedback.setNeedsDisplay()
        if overlay.wheelState != wheel.floating { overlay.wheelState = wheel.floating }
        let pressed = !wheel.onFixedWheel && wheel.heldButtons.contains(.select)
        if overlay.centerPressed != pressed { overlay.centerPressed = pressed }
    }

    private func toggleHold() {
        guard session.running else { return }
        wheel.cancel(time: now) // the runner drops releases once locked
        input.holdOn.toggle()
        session.send([UInt8(ascii: input.holdOn ? "L" : "U")])
        haptics.play(.click)
        updateBar()
        refresh()
    }

    func suspend() {
        wheel.cancel(time: now)
        ids = [:]
        refresh()
        haptics.suspend()
        restoreBrightness()
        firstLevel = nil
        setDisplayAwake(false)
    }

    /// Keep the phone screen on while a guest runs: the iPod's idle state is
    /// the guest's own frame drawn after its backlight goes off, and iOS auto-lock
    /// would turn the phone screen off before that idle screen appears. The
    /// phone's own lock button and the system lock screen still work.
    private func setDisplayAwake(_ awake: Bool) {
        #if canImport(UIKit) && os(iOS)
        if UIApplication.shared.isIdleTimerDisabled != awake {
            UIApplication.shared.isIdleTimerDisabled = awake
        }
        #endif
    }

    private func restoreBrightness() {
        if let b = savedBrightness { view.window?.windowScene?.screen.brightness = b }
        savedBrightness = nil
    }

    func resume() {
        becomeFirstResponder()
        if session.running { setDisplayAwake(true) }
    }

    // MARK: Guest events

    private func handle(_ kind: UInt16, _ value: UInt32) {
        switch kind {
        case 1: haptics.guestClick(value)
        case 2:
            input.apply(event: .volume(packedCb: value))
            media.applyBacklightAndVolume(from: input)
        case 9:
            let np = NSTemporaryDirectory() + "vpod/nowplaying"
            media.updateNowPlaying(fromTrackFile: np, driveURL: session.drive)
        case 10:
            media.setPlaying(value != 0)
        case 7:
            #if VPOD_PLAY
            let wasRunning = playGameRunning
            playGameRunning = value != 0
            updatePlayVeil()
            if wasRunning && !playGameRunning && !exposeFullFirmware {
                openPlay()
            }
            #endif
        case 8:
            // Guest clicker state (FRAMEOUT_EVENT_CLICKER): while Off, no
            // haptics and no ring scrolling; button presses still work.
            let on = value != 0
            wheel.clickerOn = on
            haptics.clickerOn = on
        case 3:
            input.apply(event: .backlight(level: value))
            hint.isHidden = !input.backlight.showsLowBacklightHint
            applyBacklight(input.backlight.guestLevel)
        default: break
        }
    }

    /// Move the phone's brightness with changes the user makes in the guest.
    /// RepriseOS boots at level 3 of 32, so the level is applied relative to
    /// where it started. Changes without recent input (boot, idle dimming)
    /// are ignored.
    private func applyBacklight(_ level: Int) {
        guard input.isPhone, level > 0, let screen = view.window?.windowScene?.screen else { return }
        guard let first = firstLevel, now - lastInput < 3 else {
            if savedBrightness == nil { firstLevel = level }
            return
        }
        guard level != first || savedBrightness != nil else { return }
        let base = savedBrightness ?? screen.brightness
        savedBrightness = base
        // The span on each side of the start level covers the remaining range.
        let span = level > first ? (1 - base) * CGFloat(level - first) / CGFloat(max(1, 32 - first))
                                 : -base * CGFloat(first - level) / CGFloat(max(1, first))
        screen.brightness = max(0.05, min(1, base + span))
    }

    // MARK: Keyboard

    private func keyName(_ p: UIPress) -> String? {
        guard let k = p.key else { return nil }
        switch k.keyCode {
        case .keyboardUpArrow: return "arrowup"
        case .keyboardDownArrow: return "arrowdown"
        case .keyboardLeftArrow: return "arrowleft"
        case .keyboardRightArrow: return "arrowright"
        case .keyboardReturnOrEnter, .keypadEnter: return "enter"
        case .keyboardDeleteOrBackspace, .keyboardEscape: return "escape"
        default: return k.charactersIgnoringModifiers
        }
    }

    private func keys(_ presses: Set<UIPress>, down: Bool) -> Bool {
        var used = false
        for p in presses {
            guard let name = keyName(p), p.key?.modifierFlags.contains(.command) != true else { continue }
            if name.lowercased() == "h" { if down { toggleHold() }; used = true; continue }
            if let b = input.hardwareKey(name, down: down) { lastInput = now; session.send(b); used = true }
        }
        return used
    }
    override func pressesBegan(_ p: Set<UIPress>, with e: UIPressesEvent?) { if !keys(p, down: true) { super.pressesBegan(p, with: e) } }
    override func pressesEnded(_ p: Set<UIPress>, with e: UIPressesEvent?) { if !keys(p, down: false) { super.pressesEnded(p, with: e) } }
    override func pressesCancelled(_ p: Set<UIPress>, with e: UIPressesEvent?) { if !keys(p, down: false) { super.pressesCancelled(p, with: e) } }

    // MARK: Controls menu

    private func item(_ title: String, _ icon: String? = nil, on: Bool = false, _ run: @escaping () -> Void) -> UIAction {
        UIAction(title: title, image: icon.flatMap { UIImage(systemName: $0) }, state: on ? .on : .off) { _ in run() }
    }

    private func menuItems() -> [UIMenuElement] {
        let systems = input.availableSystems.filter { session.firmware($0.rawValue) != nil }.map { s in
            item(s.title, on: s == input.system) { [unowned self] in
                input.system = s; defaults.set(s.rawValue, forKey: "system"); boot()
            }
        }
        var systemMenu: [UIMenuElement] = systems
        // The RepriseOS toggle: what iPod Classic boots. Not offered in the
        // App Store flavour (availableSystems already hides iPod Classic there).
        if input.repriseosToggleAvailable, session.firmware("osos.bin") != nil {
            systemMenu.append(item("RepriseOS", on: !input.rawFirmware) { [unowned self] in
                input.rawFirmware.toggle()
                defaults.set(input.rawFirmware, forKey: "rawFirmware")
                boot()
            })
        }
        let feels: [(VpodWheelFeel, String)] = [(.stepped, "Stepped"), (.absolute, "Absolute (1:1)"), (.relative, "Relative")]
        let wheelMenu = UIMenu(title: "Click Wheel", image: UIImage(systemName: "circle.circle"), children: [
            UIMenu(options: .displayInline, children: feels.map { f, name in
                item(name, on: wheel.feel == f) { [unowned self] in wheel.feel = f; defaults.set(f.rawValue, forKey: "feel") }
            }),
            item("Use Whole Area", on: fullSurface) { [unowned self] in fullSurface.toggle(); view.setNeedsLayout() },
            item("Haptics", on: haptics.enabled) { [unowned self] in
                haptics.enabled.toggle(); defaults.set(!haptics.enabled, forKey: "noHaptics")
            },
        ])
        let modes = UIMenu(title: "Emulation", image: UIImage(systemName: "cpu"), children: VpodEmulationMode.allCases.map { m in
            item(m == .accurate ? "Accurate" : "Performance", on: input.mode == m) { [unowned self] in
                input.mode = m; defaults.set(m.rawValue, forKey: "mode"); boot()
            }
        })
        var getMore: [UIMenuElement] = []
        if input.system == .repriseOS && !input.rawFirmware && session.firmware("reprise.bin") != nil {
            getMore.append(item("Get More…", "plus.circle") { [unowned self] in openGetMore() })
        }
        if !isStoreBuild {
            getMore.append(item("Update RepriseOS & Extensions…", "arrow.triangle.2.circlepath") { [unowned self] in openRepriseUpdate() })
        }
        var menus: [UIMenuElement] = [
            UIMenu(title: "System", image: UIImage(systemName: "ipod"), children: systemMenu),
        ]
        #if VPOD_PLAY
        // vPod Play is its own app/variety: the regular vPod app has no
        // vPod Play menu item (games live under Get More).
        menus.append(UIMenu(title: "vPod Play", image: UIImage(systemName: "gamecontroller"), children: [
            item("Game Shelf…", "square.grid.2x2") { [unowned self] in openPlay() },
            item("Expose Full Firmware", on: exposeFullFirmware) { [unowned self] in
                exposeFullFirmware.toggle()
                updatePlayVeil()
            },
        ]))
        #endif
        let gxOn = VpodGamingExtrasSettings.isEnabled(defaults)
        var gxChildren: [UIMenuElement] = [
            item("Enable Gaming Extras", on: gxOn) { [unowned self] in
                VpodGamingExtrasSettings.setEnabled(!gxOn, defaults)
                boot()
            },
        ]
        if gxOn {
            let st = session.gamingState()
            gxChildren.append(contentsOf: [
                item(st.paused ? "Resume" : "Pause", st.paused ? "play.fill" : "pause.fill") { [unowned self] in
                    session.sendGamingCommand(st.paused ? "resume" : "pause")
                },
                item("Rewind", "backward.circle", on: rewindEnabled) { [unowned self] in
                    rewindEnabled.toggle()
                    session.sendGamingCommand("rewind", rewindEnabled ? "on" : "off")
                },
                item("Step Back", "backward.frame") { [unowned self] in
                    session.sendGamingCommand("rewind", "back")
                },
                item("Step Forward", "forward.frame") { [unowned self] in
                    session.sendGamingCommand("rewind", "fwd")
                },
                item("Quick Save", "square.and.arrow.down") { [unowned self] in
                    session.sendGamingCommand("save", "quick")
                },
                item("Quick Load", "square.and.arrow.up") { [unowned self] in
                    session.sendGamingCommand("load", "quick")
                },
                UIMenu(title: "Save Slot", children: (1...3).map { n in
                    item("Slot \(n)") { [unowned self] in session.sendGamingCommand("save", "slot\(n)") }
                }),
                UIMenu(title: "Load Slot", children: (1...3).map { n in
                    item("Slot \(n)") { [unowned self] in session.sendGamingCommand("load", "slot\(n)") }
                }),
            ])
        }
        menus.append(UIMenu(title: "Gaming Extras", image: UIImage(systemName: "clock.arrow.circlepath"), children: gxChildren))
        #if VPOD_PLAY
        let restartItem = item("Change game", "square.grid.2x2") { [unowned self] in openPlay() }
        #else
        let restartItem = item("Restart", "arrow.clockwise") { [unowned self] in boot() }
        #endif
        menus.append(contentsOf: [
            UIMenu(title: "Get More", image: UIImage(systemName: "square.grid.2x2"), children: getMore),
            UIMenu(title: "Calendars", image: UIImage(systemName: "calendar"), children: [
                item("Sync Calendar", "calendar") { [unowned self] in openCalendarSync() },
                item("Import .ics File", "doc") { [unowned self] in openCalendarImport() },
            ]),
            UIMenu(title: "Import Music", image: UIImage(systemName: "music.note"), children: [
                item("From Files", "folder") { [unowned self] in pick([.audio, .mpeg4Movie, .folder], firmware: false) },
                item("From Music Library", "music.note.list") { [unowned self] in pickLibrary() },
            ]),
            wheelMenu,
            item("Mute", "speaker.slash", on: session.muted) { [unowned self] in
                session.muted.toggle(); defaults.set(session.muted, forKey: "muted")
            },
            item("Battery Passthrough", "battery.100", on: batteryEnabled) { [unowned self] in
                defaults.set(!batteryEnabled, forKey: "noBatteryPassthrough")
                updateBattery()
            },
            modes,
            restartItem,
            UIMenu(title: "Storage", image: UIImage(systemName: "internaldrive"), children: [
                item("Drive: Documents/Drive (Files)") { [unowned self] in
                    alert("vPod's drive", "The drive lives in the app's Documents folder — open it in Files under vPod. vPod never touches anything outside it.")
                },
                item("Start Fresh…", "trash") { [unowned self] in
                    confirmStartFresh(afterKeep: {})
                },
            ]),
            UIMenu(title: "Developer", image: UIImage(systemName: "hammer"), children: [
                item("Install Firmware Files") { [unowned self] in pick([.data], firmware: true) },
            ]),
        ])
        return menus
    }

    private var getMore: VpodGetMoreController?
    private var calendars: VpodCalendarController?
    private var play: VpodPlayController?
    private var isStoreBuild: Bool { input.flavour == .storeCompliant }

    /// Get More: the catalog groups (Click-wheel Games, Games, Apps,
    /// Extensions), Games > Install from File…, and installs under the
    /// restart-notice contract.
    private func openGetMore() {
        let more = VpodGetMoreController(session: session, drive: session.drive) { [unowned self] in
            self.boot()
        }
        getMore = more
        more.present(from: self)
    }

    /// vPod Play: the games-only shelf. Launching a game stages the one-shot
    /// play-launcher request, stops the guest and boots RepriseOS into it.
    private func openPlay() {
        let p = VpodPlayController(session: session) { [unowned self] in
            input.system = .repriseOS
            input.rawFirmware = false
            defaults.set(VpodGuestSystem.repriseOS.rawValue, forKey: "system")
            defaults.set(false, forKey: "rawFirmware")
            boot()
        }
        play = p
        present(UINavigationController(rootViewController: p), animated: true)
    }

    /// Self-update: latest RepriseOS release bundle and extensions, plus
    /// installed extensions that are newer in the vPod/RepriseOS catalogs.
    private func openRepriseUpdate() {
        if isStoreBuild {
            alert("Online updates are off", "This build uses Developer > Install Firmware Files for local firmware.")
            return
        }
        let a = UIAlertController(title: "Update RepriseOS & Extensions?",
                                  message: "vPod downloads the latest RepriseOS release bundle, checks its checksums, updates installed extensions, and restarts. Your music and settings are kept.",
                                  preferredStyle: .alert)
        a.addAction(UIAlertAction(title: "Update & Restart", style: .default) { [unowned self] _ in
            session.stopForInstall { [weak self] ok in
                DispatchQueue.main.async {
                    guard let self else { return }
                    guard ok else {
                        self.alert("Could not update RepriseOS", "The guest is still stopping. Try again in a moment.")
                        return
                    }
                    let drive = self.session.drive
                    let fw = self.session.userFirmware
                    let osos = self.session.firmware("osos.bin")
                    let progressAlert = UIAlertController(title: "Updating RepriseOS", message: "Starting download…", preferredStyle: .alert)
                    self.present(progressAlert, animated: true)
                    DispatchQueue.global(qos: .userInitiated).async {
                        var message: String?
                        var failure: String?
                        do {
                            message = try VpodRepriseUpdater.update(drive: drive, firmwareDir: fw, osos: osos) { snap in
                                DispatchQueue.main.async {
                                    let detail = snap.detailText
                                    progressAlert.message = detail.isEmpty ? "\(snap.percent)%" : "\(snap.percent)% · \(detail)"
                                }
                            }
                        } catch { failure = error.localizedDescription }
                        DispatchQueue.main.async {
                            progressAlert.dismiss(animated: false) {
                                self.boot()
                                if let failure {
                                    self.alert("Could not update RepriseOS", failure)
                                } else {
                                    self.alert("RepriseOS updated", message ?? "vPod restarted.")
                                }
                            }
                        }
                    }
                }
            }
        })
        a.addAction(UIAlertAction(title: "Not Now", style: .cancel))
        present(a, animated: true)
    }

    /// Sync the phone's Calendar (EventKit) into Calendars on the drive.
    private func openCalendarSync() {
        let c = VpodCalendarController(session: session, drive: session.drive) { [unowned self] in
            self.boot()
        }
        calendars = c
        c.presentSync(from: self)
    }

    /// Import a local .ics file into Calendars on the drive.
    private func openCalendarImport() {
        let c = VpodCalendarController(session: session, drive: session.drive) { [unowned self] in
            self.boot()
        }
        calendars = c
        c.presentImport(from: self)
    }

    private func alert(_ title: String, _ text: String) {
        let a = UIAlertController(title: title, message: text, preferredStyle: .alert)
        a.addAction(UIAlertAction(title: "OK", style: .default))
        present(a, animated: true)
    }

    // MARK: Import

    private func pick(_ types: [UTType], firmware: Bool) {
        pickingFirmware = firmware
        let p = UIDocumentPickerViewController(forOpeningContentTypes: types, asCopy: false)
        p.allowsMultipleSelection = true
        p.delegate = self
        present(p, animated: true)
    }

    func documentPicker(_ c: UIDocumentPickerViewController, didPickDocumentsAt urls: [URL]) {
        if pickingFirmware { installFirmware(urls); return }
        wheel.cancel(time: now)
        DispatchQueue.global(qos: .userInitiated).async { [self] in
            let n = session.stage(urls)
            DispatchQueue.main.async {
                if n > 0 {
                    show(VpodNotice.importRestart)
                    boot()
                } else { alert("Nothing to import", "Choose MP3, M4A or WAV files.") }
            }
        }
    }

    /// Accept only the file names the host knows how to boot.
    private func installFirmware(_ urls: [URL]) {
        let known = Set(VpodGuestSystem.allCases.map(\.rawValue))
        var added: [String] = []
        for u in urls where known.contains(u.lastPathComponent) || u.lastPathComponent == "Firmware-38.9.0.5" {
            let scoped = u.startAccessingSecurityScopedResource()
            defer { if scoped { u.stopAccessingSecurityScopedResource() } }
            let dst = session.userFirmware.appendingPathComponent(u.lastPathComponent)
            guard let data = try? Data(contentsOf: u, options: .mappedIfSafe), (try? data.write(to: dst, options: .atomic)) != nil else { continue }
            added.append(u.lastPathComponent)
        }
        guard !added.isEmpty else {
            alert("No firmware found", "Choose reprise.bin, osos.bin, rockbox.bin, podbox.bin, rockpod.bin or Firmware-38.9.0.5.")
            return
        }
        if input.handleDeveloperZip(entries: added) == .decryptedClassic205Firmware { defaults.set(true, forKey: "devUnlocked") }
        if let s = added.compactMap(VpodGuestSystem.init(rawValue:)).first {
            // The stock firmware installs as the RepriseOS toggle off, not as
            // its own row.
            if s == .osos {
                input.system = .repriseOS
                input.rawFirmware = true
            } else {
                input.system = s
            }
            defaults.set(input.system.rawValue, forKey: "system")
        }
        show(VpodNotice.firmwareRestart(name: added.first ?? "the firmware"))
        boot()
    }

    private func pickLibrary() {
        MPMediaLibrary.requestAuthorization { st in
            DispatchQueue.main.async {
                guard st == .authorized else { self.alert("No access to Music", "Allow media access for vPod in Settings."); return }
                let p = MPMediaPickerController(mediaTypes: .music)
                p.allowsPickingMultipleItems = true
                p.showsCloudItems = false
                p.delegate = self
                self.present(p, animated: true)
            }
        }
    }

    func mediaPickerDidCancel(_ p: MPMediaPickerController) { p.dismiss(animated: true) }

    /// Export local, unprotected tracks. Protected and cloud-only items are skipped.
    func mediaPicker(_ p: MPMediaPickerController, didPickMediaItems items: MPMediaItemCollection) {
        p.dismiss(animated: true)
        let usable = items.items.filter { $0.assetURL != nil && !$0.hasProtectedAsset && !$0.isCloudItem }
        guard !usable.isEmpty else { alert("Nothing to import", "Only downloaded songs without copy protection can be imported."); return }
        show(VpodNotice.importing(count: usable.count))
        Task { @MainActor in
            for it in usable {
                guard let src = it.assetURL,
                      let ex = AVAssetExportSession(asset: AVURLAsset(url: src), presetName: AVAssetExportPresetAppleM4A) else { continue }
                let name = "\(it.artist ?? "Unknown") - \(it.title ?? "\(it.persistentID)")".replacingOccurrences(of: "/", with: "-")
                let dst = session.pending.appendingPathComponent(name + ".m4a")
                try? FileManager.default.removeItem(at: dst)
                ex.outputURL = dst
                ex.outputFileType = .m4a
                await ex.export()
            }
            show(VpodNotice.importRestart)
            boot()
        }
    }
}
#endif
