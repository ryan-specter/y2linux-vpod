// SimulatorView.swift: Borderless iPod Classic simulator window built from
// raw OS materials only — the window material is the iPod fascia, the drawn
// silhouette and floating toolbar capsule sit on it, and the wheel ring uses
// the Settings/Finder sidebar material (semi-translucent, mostly opaque). No
// self-tinted window surfaces or painted chassis. Hosts the pixel-exact
// 320x240 display and the tactile Click Wheel input surface
// (circular drag, trackpad scroll, and keyboard input).

import Cocoa
import CoreGraphics
import IOKit
import QuartzCore

let simPadX: CGFloat = 24
let simPadBottom: CGFloat = 26
let simPadTop: CGFloat = 14
let topBarH: CGFloat = 38
let barChassisGap: CGFloat = 12
let chassisW: CGFloat = 388
let chassisH: CGFloat = 626
let chassisCorner: CGFloat = 46
let windowW: CGFloat = chassisW + simPadX * 2
let windowH: CGFloat = simPadTop + topBarH + barChassisGap + chassisH + simPadBottom

/// Pointer capture mode for wheel input. `.trackpad` maps indirect trackpad
/// touches onto the wheel; `.mouse` (opt-in Mouse Lock) maps relative mouse
/// motion onto a virtual finger.
enum WheelCapture {
    case trackpad, mouse
}

/// What a click inside the hardware view should capture.
enum ClickCapture: Equatable {
    case none, trackpad, mouse
}

/// Which capture a click starts: a trackpad click captures when Trackpad Wheel
/// Mode is enabled; a mouse click only when the opt-in Mouse Lock is enabled.
func wheelCaptureDecision(fromTrackpad: Bool, trackpadEnabled: Bool, mouseLockEnabled: Bool) -> ClickCapture {
    if fromTrackpad { return trackpadEnabled ? .trackpad : .none }
    return mouseLockEnabled ? .mouse : .none
}

/// Host input hardware that decides the default wheel-capture behaviour.
struct HostInputCapabilities: Equatable {
    let model: String
    let trackpadCount: Int
    let forceTouch: Bool
    /// Regular HID mice (USB, Bluetooth, Magic Mouse), excluding the built-in
    /// trackpad's mouse-usage interface.
    let mouseCount: Int

    init(model: String, trackpadCount: Int, forceTouch: Bool, mouseCount: Int = 0) {
        self.model = model
        self.trackpadCount = trackpadCount
        self.forceTouch = forceTouch
        self.mouseCount = mouseCount
    }

    var hasTrackpad: Bool { trackpadCount > 0 }
    var hasMouse: Bool { mouseCount > 0 }
    /// MacBook Neo (A18 Pro 13-inch, 2026): model identifier Mac17,5.
    var isMacBookNeo: Bool { model == "Mac17,5" }
    /// Click-to-capture Trackpad Wheel Mode defaults on for every Mac with a
    /// supported multitouch trackpad, except MacBook Neo where it stays opt-in.
    var trackpadCaptureDefault: Bool { hasTrackpad && !isMacBookNeo }
    /// Trackpad capture hides and locks the pointer only on a trackpad-only
    /// Mac. With a mouse connected the cursor stays free for the desktop and
    /// only the trackpad drives the wheel.
    var hidesCursorForTrackpadCapture: Bool { !hasMouse }

    /// Human-readable hardware line for the Settings popover.
    var summary: String {
        let mouse = hasMouse ? " · mouse connected" : ""
        if !hasTrackpad { return "No multitouch trackpad detected\(mouse)" }
        let kind = forceTouch ? "Force Touch trackpad" : "multitouch trackpad"
        let base = isMacBookNeo ? "MacBook Neo · \(kind), click capture off by default" : "\(model) · \(kind)"
        return base + mouse
    }

    /// IOKit reports the built-in and external multitouch trackpads as
    /// AppleMultitouchTrackpadHIDEventDriver / AppleMultitouchDevice services;
    /// ApplePreferencesDefaultPreferences["ActuateDetents"] marks Force Touch.
    /// Regular mice are HID Generic Desktop mouse interfaces (usage page 1,
    /// usage 2) that are not the internal SPI trackpad/keyboard.
    static func current() -> HostInputCapabilities {
        var size = 0
        sysctlbyname("hw.model", nil, &size, nil, 0)
        var buf = [CChar](repeating: 0, count: max(size, 1))
        sysctlbyname("hw.model", &buf, &size, nil, 0)
        let model = String(cString: buf)
        var count = 0
        var forceTouch = false
        for cls in ["AppleMultitouchTrackpadHIDEventDriver", "AppleMultitouchDevice"] {
            var iter: io_iterator_t = 0
            guard IOServiceGetMatchingServices(kIOMainPortDefault, IOServiceMatching(cls), &iter) == KERN_SUCCESS else { continue }
            var service = IOIteratorNext(iter)
            while service != 0 {
                count += 1
                if !forceTouch,
                   let props = IORegistryEntryCreateCFProperty(service, "ApplePreferencesDefaultPreferences" as CFString, kCFAllocatorDefault, 0)?.takeRetainedValue() as? [String: Any],
                   let detents = props["ActuateDetents"] as? Int, detents != 0 {
                    forceTouch = true
                }
                IOObjectRelease(service)
                service = IOIteratorNext(iter)
            }
            IOObjectRelease(iter)
        }
        var mice = 0
        if let matching = IOServiceMatching("IOHIDDevice") {
            var iter: io_iterator_t = 0
            if IOServiceGetMatchingServices(kIOMainPortDefault, matching, &iter) == KERN_SUCCESS {
                var service = IOIteratorNext(iter)
                while service != 0 {
                    func prop(_ key: String) -> Any? {
                        IORegistryEntryCreateCFProperty(service, key as CFString, kCFAllocatorDefault, 0)?.takeRetainedValue()
                    }
                    let usagePage = prop("PrimaryUsagePage") as? Int
                    let usage = prop("PrimaryUsage") as? Int
                    let transport = (prop("Transport") as? String) ?? ""
                    let product = ((prop("Product") as? String) ?? "").lowercased()
                    if usagePage == 1 && usage == 2,
                       transport != "SPI", !product.contains("trackpad"), !product.contains("internal keyboard") {
                        mice += 1
                    }
                    IOObjectRelease(service)
                    service = IOIteratorNext(iter)
                }
                IOObjectRelease(iter)
            }
        }
        return HostInputCapabilities(model: model, trackpadCount: count, forceTouch: forceTouch, mouseCount: mice)
    }
}

/// Cursor operations performed while a wheel capture is active. The hook lets
/// tests observe them without moving or hiding the real pointer.
enum PointerAction: Equatable {
    case warp(CGPoint)
    case associate(Bool)
    case hide
    case unhide
}

/// Persisted wheel-capture settings: Trackpad Wheel Mode is opt-out on Macs
/// with a supported trackpad (default off on MacBook Neo); Mouse Lock is opt-in.
enum WheelCaptureSettings {
    static let trackpadKey = "vpod.trackpadWheelMode"
    static let mouseLockKey = "vpod.mouseLock"
    static let reserveTrackpadKey = "vpod.reserveTrackpad"

    static func trackpadEnabled(_ defaults: UserDefaults = .standard, capabilities: HostInputCapabilities) -> Bool {
        if defaults.object(forKey: trackpadKey) != nil { return defaults.bool(forKey: trackpadKey) }
        return capabilities.trackpadCaptureDefault
    }

    static func mouseLockEnabled(_ defaults: UserDefaults = .standard) -> Bool {
        defaults.bool(forKey: mouseLockKey)
    }

    /// Reserve the trackpad for vPod while other apps stay focused. Standard
    /// wherever Accessibility is already granted (the tap needs it); otherwise
    /// opt-in with the Accessibility prompt.
    static func reserveTrackpadEnabled(_ defaults: UserDefaults = .standard, trusted: Bool = TrackpadReservation.isTrusted) -> Bool {
        if defaults.object(forKey: reserveTrackpadKey) != nil { return defaults.bool(forKey: reserveTrackpadKey) }
        return trusted
    }

    static func setTrackpadEnabled(_ on: Bool, defaults: UserDefaults = .standard) {
        defaults.set(on, forKey: trackpadKey)
    }

    static func setMouseLockEnabled(_ on: Bool, defaults: UserDefaults = .standard) {
        defaults.set(on, forKey: mouseLockKey)
    }

    static func setReserveTrackpadEnabled(_ on: Bool, defaults: UserDefaults = .standard) {
        defaults.set(on, forKey: reserveTrackpadKey)
    }
}

/// Custom borderless NSWindow that accepts key events and drags smoothly.
final class SimulatorWindow: NSWindow {
    override var canBecomeKey: Bool { true }
    override var canBecomeMain: Bool { true }
}

/// Interactive traffic-light window button (Close / Minimize) with hover glyph.
final class TrafficLightButton: NSButton {
    enum Kind { case close, minimize }
    private let kind: Kind
    private var hovered = false
    private var pressed = false
    private var trackingArea: NSTrackingArea?

    init(kind: Kind, target: AnyObject?, action: Selector) {
        self.kind = kind
        super.init(frame: NSRect(x: 0, y: 0, width: 16, height: 16))
        self.target = target
        self.action = action
        self.isBordered = false
        self.title = ""
        self.toolTip = (kind == .close) ? "Close vPod" : "Minimize vPod"
    }

    required init?(coder: NSCoder) { fatalError() }

    override func updateTrackingAreas() {
        super.updateTrackingAreas()
        if let ta = trackingArea { removeTrackingArea(ta) }
        let ta = NSTrackingArea(rect: bounds, options: [.mouseEnteredAndExited, .activeAlways], owner: self)
        addTrackingArea(ta)
        trackingArea = ta
    }

    override func mouseEntered(with event: NSEvent) { hovered = true; needsDisplay = true }
    override func mouseExited(with event: NSEvent) { hovered = false; pressed = false; needsDisplay = true }
    override func mouseDown(with event: NSEvent) {
        pressed = true
        needsDisplay = true
        super.mouseDown(with: event)
        pressed = false
        needsDisplay = true
    }

    override func draw(_ dirtyRect: NSRect) {
        guard let ctx = NSGraphicsContext.current?.cgContext else { return }
        let dot = bounds.insetBy(dx: 2, dy: 2)
        let baseColor: NSColor = (kind == .close)
            ? NSColor(calibratedRed: 1.0, green: 0.37, blue: 0.34, alpha: pressed ? 0.8 : 0.95)
            : NSColor(calibratedRed: 1.0, green: 0.74, blue: 0.18, alpha: pressed ? 0.8 : 0.95)
        ctx.setFillColor(baseColor.cgColor)
        ctx.fillEllipse(in: dot)
        ctx.setStrokeColor(NSColor(white: 0, alpha: 0.22).cgColor)
        ctx.setLineWidth(0.75)
        ctx.strokeEllipse(in: dot.insetBy(dx: 0.35, dy: 0.35))

        if hovered {
            ctx.setStrokeColor(NSColor(white: 0.12, alpha: 0.78).cgColor)
            ctx.setLineWidth(1.3)
            ctx.setLineCap(.round)
            let c = CGPoint(x: bounds.midX, y: bounds.midY)
            if kind == .close {
                ctx.move(to: CGPoint(x: c.x - 2.6, y: c.y - 2.6))
                ctx.addLine(to: CGPoint(x: c.x + 2.6, y: c.y + 2.6))
                ctx.move(to: CGPoint(x: c.x + 2.6, y: c.y - 2.6))
                ctx.addLine(to: CGPoint(x: c.x - 2.6, y: c.y + 2.6))
                ctx.strokePath()
            } else {
                ctx.move(to: CGPoint(x: c.x - 3.0, y: c.y))
                ctx.addLine(to: CGPoint(x: c.x + 3.0, y: c.y))
                ctx.strokePath()
            }
        }
    }
}

/// Compact toolbar Hold switch. It keeps the orange pill look and resolves
/// its label color from the active appearance so it stays legible on both
/// light and dark glass toolbars.
final class HoldSwitchControl: NSControl {
    var isOn: Bool = false {
        didSet {
            guard isOn != oldValue else { return }
            needsDisplay = true
            setAccessibilityValue(isOn ? "On" : "Off")
        }
    }
    var onToggle: (() -> Void)?
    var labelColorOverride: NSColor?
    private var hovered = false
    private var trackingArea: NSTrackingArea?

    override init(frame frameRect: NSRect) {
        super.init(frame: frameRect)
        setAccessibilityElement(true)
        setAccessibilityRole(.button)
        setAccessibilityLabel("Hold switch")
        setAccessibilityHelp("Lock the click wheel and buttons")
        setAccessibilityValue("Off")
        toolTip = "Hold — lock the click wheel and buttons (⌥H)"
    }

    required init?(coder: NSCoder) { fatalError() }

    override var acceptsFirstResponder: Bool { true }
    override func acceptsFirstMouse(for event: NSEvent?) -> Bool { true }

    override func updateTrackingAreas() {
        super.updateTrackingAreas()
        if let ta = trackingArea { removeTrackingArea(ta) }
        let ta = NSTrackingArea(rect: bounds, options: [.mouseEnteredAndExited, .activeAlways], owner: self)
        addTrackingArea(ta)
        trackingArea = ta
    }

    override func mouseEntered(with event: NSEvent) { hovered = true; needsDisplay = true }
    override func mouseExited(with event: NSEvent) { hovered = false; needsDisplay = true }
    override func mouseDown(with event: NSEvent) {
        onToggle?()
        NSHapticFeedbackManager.defaultPerformer.perform(.generic, performanceTime: .now)
    }

    override func viewDidChangeEffectiveAppearance() {
        super.viewDidChangeEffectiveAppearance()
        needsDisplay = true
    }

    override func draw(_ dirtyRect: NSRect) {
        guard let ctx = NSGraphicsContext.current?.cgContext else { return }
        let labelAttrs: [NSAttributedString.Key: Any] = [
            .font: NSFont.systemFont(ofSize: 9.5, weight: .semibold),
            .foregroundColor: labelColorOverride ?? NSColor.labelColor.withAlphaComponent(0.92),
            .kern: 0.55,
        ]
        let label = NSAttributedString(string: "HOLD", attributes: labelAttrs)
        let ls = label.size()
        label.draw(at: NSPoint(x: 1, y: (bounds.height - ls.height) / 2 + 0.5))

        let trackRect = NSRect(x: bounds.width - 36, y: (bounds.height - 18) / 2, width: 35, height: 18)
        let trackPath = CGPath(roundedRect: trackRect, cornerWidth: 9, cornerHeight: 9, transform: nil)
        ctx.saveGState()
        ctx.setShadow(offset: CGSize(width: 0, height: -1), blur: 2.5,
                      color: NSColor(white: 0, alpha: 0.20).cgColor)
        ctx.addPath(trackPath)
        if isOn {
            ctx.setFillColor(NSColor(calibratedRed: 1.0, green: 0.42, blue: 0.06, alpha: 0.97).cgColor)
        } else {
            ctx.setFillColor(NSColor(white: 0.42, alpha: 0.42).cgColor)
        }
        ctx.fillPath()
        ctx.restoreGState()

        // Subtle inner rim keeps the pill crisp on translucent glass.
        ctx.addPath(trackPath)
        ctx.setStrokeColor(NSColor(white: 1.0, alpha: hovered ? 0.55 : 0.28).cgColor)
        ctx.setLineWidth(hovered ? 1.15 : 0.75)
        ctx.strokePath()

        let knobD: CGFloat = 15
        let knobX = isOn ? trackRect.maxX - knobD - 1.5 : trackRect.minX + 1.5
        let knobRect = NSRect(x: knobX, y: (bounds.height - knobD) / 2, width: knobD, height: knobD)
        ctx.saveGState()
        ctx.setShadow(offset: CGSize(width: 0, height: -0.75), blur: 1.5,
                      color: NSColor(white: 0, alpha: 0.30).cgColor)
        ctx.setFillColor(NSColor(calibratedWhite: 0.985, alpha: 0.98).cgColor)
        ctx.fillEllipse(in: knobRect)
        ctx.restoreGState()
    }
}

/// Firmware-name pill in the toolbar. It doubles as the window's drag handle:
/// a press that moves at least 3 pt hands the drag to the Window Server, while
/// a plain click still opens the firmware menu exactly like a button.
final class FirmwareHandleButton: NSButton {
    static let dragThreshold: CGFloat = 3
    static let idleFill = NSColor(white: 1.0, alpha: 0.09)
    static let hoverFill = NSColor(white: 1.0, alpha: 0.14)
    static let pressedFill = NSColor(white: 1.0, alpha: 0.22)
    static let handleCursor: NSCursor = .openHand

    /// Native window drag hand-off; tests replace it to observe the call.
    var beginWindowDrag: ((NSEvent) -> Void)?

    private var downPoint: NSPoint?
    private var downEvent: NSEvent?
    private var pressed = false
    private var hovered = false
    private var dragging = false
    private var trackingArea: NSTrackingArea?

    override var acceptsFirstResponder: Bool { true }
    override func acceptsFirstMouse(for event: NSEvent?) -> Bool { true }

    override func updateTrackingAreas() {
        super.updateTrackingAreas()
        if let ta = trackingArea { removeTrackingArea(ta) }
        let ta = NSTrackingArea(rect: bounds, options: [.mouseEnteredAndExited, .activeAlways], owner: self)
        addTrackingArea(ta)
        trackingArea = ta
    }

    override func resetCursorRects() {
        addCursorRect(bounds, cursor: Self.handleCursor)
    }

    override func mouseEntered(with event: NSEvent) { hovered = true; updateFill() }
    override func mouseExited(with event: NSEvent) { hovered = false; updateFill() }

    private func updateFill() {
        let fill = pressed ? Self.pressedFill : (hovered ? Self.hoverFill : Self.idleFill)
        layer?.backgroundColor = fill.cgColor
    }

    override func mouseDown(with event: NSEvent) {
        downPoint = event.locationInWindow
        downEvent = event
        pressed = true
        dragging = false
        updateFill()
    }

    override func mouseDragged(with event: NSEvent) {
        guard pressed, !dragging, let start = downPoint, let down = downEvent else { return }
        let now = event.locationInWindow
        guard abs(now.x - start.x) + abs(now.y - start.y) >= Self.dragThreshold else { return }
        // The drag hands off to the Window Server right away and a mouseUp may
        // never arrive, so clear the press state before handing over.
        dragging = true
        pressed = false
        downPoint = nil
        downEvent = nil
        updateFill()
        if let beginWindowDrag {
            beginWindowDrag(down)
        } else {
            window?.performDrag(with: down)
        }
    }

    override func mouseUp(with event: NSEvent) {
        let wasPressed = pressed
        let wasDragging = dragging
        dragging = false
        pressed = false
        downPoint = nil
        downEvent = nil
        hovered = bounds.contains(convert(event.locationInWindow, from: nil))
        updateFill()
        guard wasPressed, !wasDragging, hovered, let action else { return }
        NSApp.sendAction(action, to: target, from: self)
    }
}

/// Floating Liquid Glass Simulator bar: a native-material capsule above the
/// iPod, with no tint layers of its own.
final class SimulatorTopBar: NSView {
    private let effectView = NSVisualEffectView()
    let closeBtn: TrafficLightButton
    let minBtn: TrafficLightButton
    let holdControl = HoldSwitchControl(frame: NSRect(x: 55, y: 6, width: 70, height: 26))
    let systemBtn = FirmwareHandleButton()
    let getMoreBtn = NSButton()
    let audioBtn = NSButton()
    let driveBtn = NSButton()
    let settingsBtn = NSButton()

    private var dragOrigin: NSPoint?

    init(frame: NSRect, target: AnyObject,
         closeAction: Selector, minAction: Selector,
         systemAction: Selector, getMoreAction: Selector, audioAction: Selector,
         driveAction: Selector, settingsAction: Selector) {
        closeBtn = TrafficLightButton(kind: .close, target: target, action: closeAction)
        minBtn = TrafficLightButton(kind: .minimize, target: target, action: minAction)
        super.init(frame: frame)
        wantsLayer = true
        layer?.cornerRadius = topBarH / 2
        layer?.masksToBounds = false

        // The capsule is the raw .hudWindow material; no custom border or tint.
        effectView.frame = bounds
        effectView.autoresizingMask = [.width, .height]
        effectView.material = .hudWindow
        effectView.blendingMode = .behindWindow
        effectView.state = .active
        effectView.wantsLayer = true
        effectView.layer?.cornerRadius = topBarH / 2
        effectView.layer?.masksToBounds = true
        addSubview(effectView)

        // Elevation shadow for the floating capsule.
        let shadow = NSShadow()
        shadow.shadowOffset = NSSize(width: 0, height: -6)
        shadow.shadowBlurRadius = 16
        shadow.shadowColor = NSColor(white: 0, alpha: 0.28)
        self.shadow = shadow

        closeBtn.frame = NSRect(x: 13, y: (topBarH - 16) / 2, width: 16, height: 16)
        minBtn.frame = NSRect(x: 34, y: (topBarH - 16) / 2, width: 16, height: 16)
        effectView.addSubview(closeBtn)
        effectView.addSubview(minBtn)
        holdControl.frame = NSRect(x: 55, y: (topBarH - 26) / 2, width: 70, height: 26)
        effectView.addSubview(holdControl)

        // Center clickable firmware selector pill.
        systemBtn.target = target
        systemBtn.action = systemAction
        systemBtn.isBordered = false
        systemBtn.wantsLayer = true
        systemBtn.layer?.cornerRadius = 11
        systemBtn.layer?.backgroundColor = FirmwareHandleButton.idleFill.cgColor
        systemBtn.font = NSFont.systemFont(ofSize: 11.5, weight: .semibold)
        systemBtn.contentTintColor = NSColor.labelColor
        systemBtn.imagePosition = .imageTrailing
        systemBtn.image = NSImage(systemSymbolName: "chevron.down", accessibilityDescription: nil)?
            .withSymbolConfiguration(NSImage.SymbolConfiguration(pointSize: 9, weight: .semibold))
        systemBtn.frame = NSRect(x: 128, y: 7, width: 133, height: 24)
        systemBtn.toolTip = "Switch Guest Firmware & Updates — drag to move vPod"
        effectView.addSubview(systemBtn)

        configureIconButton(getMoreBtn, symbol: "plus", x: bounds.width - 123,
                            target: target, action: getMoreAction, tip: "Get More… (⌘G)")
        configureIconButton(audioBtn, symbol: "speaker.wave.2", x: bounds.width - 94,
                            target: target, action: audioAction, tip: "Audio & Quiet Volume")
        configureIconButton(driveBtn, symbol: "externaldrive", x: bounds.width - 65,
                            target: target, action: driveAction, tip: "Virtual Drive & Folder Sync")
        configureIconButton(settingsBtn, symbol: "slider.horizontal.3", x: bounds.width - 36,
                            target: target, action: settingsAction, tip: "Settings & Developer Menu")
    }

    required init?(coder: NSCoder) { fatalError() }

    private func configureIconButton(_ btn: NSButton, symbol: String, x: CGFloat,
                                     target: AnyObject, action: Selector, tip: String) {
        btn.target = target
        btn.action = action
        btn.isBordered = false
        btn.image = NSImage(systemSymbolName: symbol, accessibilityDescription: tip)?
            .withSymbolConfiguration(NSImage.SymbolConfiguration(pointSize: 13, weight: .medium))
        btn.contentTintColor = NSColor.labelColor.withAlphaComponent(0.88)
        btn.frame = NSRect(x: x, y: (topBarH - 26) / 2, width: 26, height: 26)
        btn.toolTip = tip
        effectView.addSubview(btn)
    }

    override func viewDidChangeEffectiveAppearance() {
        super.viewDidChangeEffectiveAppearance()
        holdControl.needsDisplay = true
        systemBtn.contentTintColor = NSColor.labelColor
        getMoreBtn.contentTintColor = NSColor.labelColor.withAlphaComponent(getMoreBtn.isEnabled ? 0.88 : 0.4)
        audioBtn.contentTintColor = NSColor.labelColor.withAlphaComponent(0.88)
        driveBtn.contentTintColor = NSColor.labelColor.withAlphaComponent(0.88)
        settingsBtn.contentTintColor = NSColor.labelColor.withAlphaComponent(0.88)
    }

    func update(system: GuestSystem, mode: EmulationMode, muted: Bool, playing: Bool, mounted: Bool,
                holdOn: Bool, getMoreAvailable: Bool, capture: WheelCapture?, captureReserved: Bool = false) {
        holdControl.isOn = holdOn
        if let capture {
            // Captured for wheel input: the pill becomes the release hint. A
            // reserved trackpad is released with Esc because other apps keep
            // the keyboard.
            systemBtn.title = captureReserved ? "Press Esc to release" : "Press any key to release"
            systemBtn.font = NSFont.systemFont(ofSize: 11, weight: .semibold)
            systemBtn.image = nil
            if captureReserved {
                systemBtn.toolTip = "Trackpad reserved for vPod while other apps stay focused — press Esc to release"
            } else {
                systemBtn.toolTip = capture == .trackpad
                    ? "Press any key to release the trackpad capture"
                    : "Press any key to release the mouse capture"
            }
        } else {
            let modeSuffix = (mode == .accurate) ? " · Acc" : ""
            let brandPrefix = isStoreBuild ? "vPod · " : ""
            systemBtn.title = "\(brandPrefix)\(system.shortName)\(modeSuffix)"
            systemBtn.font = NSFont.systemFont(ofSize: 11.5, weight: .semibold)
            systemBtn.image = NSImage(systemSymbolName: "chevron.down", accessibilityDescription: nil)?
                .withSymbolConfiguration(NSImage.SymbolConfiguration(pointSize: 9, weight: .semibold))
            systemBtn.toolTip = "Switch Guest Firmware & Updates — drag to move vPod"
        }

        getMoreBtn.isHidden = !getMoreAvailable
        getMoreBtn.isEnabled = !mounted
        getMoreBtn.toolTip = mounted ? "Get More… (unmount the Finder drive first)" : "Get More… (⌘G)"
        getMoreBtn.contentTintColor = NSColor.labelColor.withAlphaComponent(mounted ? 0.4 : 0.88)

        let audioSym = muted ? "speaker.slash" : (playing ? "speaker.wave.3.fill" : "speaker.wave.2")
        audioBtn.image = NSImage(systemSymbolName: audioSym, accessibilityDescription: "Audio")?
            .withSymbolConfiguration(NSImage.SymbolConfiguration(pointSize: 13, weight: .medium))
        audioBtn.contentTintColor = playing && !muted
            ? NSColor.controlAccentColor
            : NSColor.labelColor.withAlphaComponent(muted ? 0.45 : 0.88)

        let driveSym = mounted ? "externaldrive.fill.badge.checkmark" : "externaldrive"
        driveBtn.image = NSImage(systemSymbolName: driveSym, accessibilityDescription: "Drive")?
            .withSymbolConfiguration(NSImage.SymbolConfiguration(pointSize: 13, weight: .medium))
        driveBtn.contentTintColor = mounted
            ? NSColor.controlAccentColor
            : NSColor.labelColor.withAlphaComponent(0.88)
    }

    func setHold(_ on: Bool) {
        holdControl.isOn = on
    }

    override func mouseDown(with event: NSEvent) {
        dragOrigin = event.locationInWindow
    }

    override func mouseDragged(with event: NSEvent) {
        guard let origin = dragOrigin, let win = window else { return }
        let cur = event.locationInWindow
        var f = win.frame
        f.origin.x += cur.x - origin.x
        f.origin.y += cur.y - origin.y
        win.setFrameOrigin(f.origin)
    }

    override func mouseUp(with event: NSEvent) {
        dragOrigin = nil
    }
}

/// Interactive body of the iPod Classic Simulator (screen + Click Wheel input
/// surface), shaped as the drawn silhouette on the raw window material, with
/// the sidebar material annulus under the wheel ring and no painted chassis
/// fill.
final class IPodHardwareView: NSView {
    let bridge: RunnerBridge
    private let panelView = NSView()
    private var panelLayerVisible = false
    var panelViewRef: NSView { panelView }
    private var surfaceOverlay: HardwareSurfaceOverlay?
    /// Backlight dimming is a phone-only option (for example under Guided Access
    /// or Android pinned-app mode). Desktop simulators always show the LCD at
    /// full brightness, as the user's monitor is not an iPod backlight.
    private let simulateBacklight = ProcessInfo.processInfo.environment["VPOD_SIMULATE_BACKLIGHT"] == "1"

    var panelImage: CGImage? {
        didSet { updatePanelLayer() }
    }
    var statusText: String = "Booting iPod Classic…"
    var backlightLevel: Int = 32

    /// Wheel rim and glyph colors follow the window's appearance so they stay
    /// legible on the native window material in Light and Dark Mode.
    private var isDarkAppearance: Bool {
        effectiveAppearance.bestMatch(from: [.aqua, .darkAqua]) == .darkAqua
    }

    private let screenRect: NSRect
    private let wheelCenter: NSPoint
    private let wheelRadius: CGFloat = 112
    private let centerRadius: CGFloat = 40

    private var dragLastAngle: CGFloat?
    private var dragAccum: CGFloat = 0
    private var dragMoved = false
    private var dragStartSector = 0
    private var dragVirtualPos = 0
    private(set) var highlightedSector = 0
    private(set) var centerPressed = false
    private var dragTouchAngle: CGFloat?
    private var scrollAccum: CGFloat = 0
    private var windowDragOrigin: NSPoint?

    /// Settable only so the combo test can enter the mode without capturing the cursor.
    var trackpadWheelMode = false
    /// True while an opt-in Mouse Lock has captured a regular mouse. Settable
    /// only so the combo test can enter the mode without capturing the cursor.
    var mouseLockMode = false
    /// Virtual wheel finger in view coordinates while Mouse Lock is active.
    private var mouseLockPoint = NSPoint.zero
    /// Persisted click-to-capture behaviour, wired by AppDelegate.
    var trackpadCaptureEnabled = true
    var mouseLockEnabled = false
    /// A regular mouse is connected or has been seen: trackpad capture keeps
    /// the cursor visible and free for the desktop, and only the trackpad
    /// drives the wheel. Sticky: once a mouse is seen it stays true, so a
    /// mouse that was asleep at launch can never flip capture back to the
    /// hidden-cursor path.
    var hostHasMouse = false
    /// Opt-in "Reserve the trackpad for vPod": while trackpad capture is on
    /// and Accessibility is granted, an event tap keeps the trackpad routed to
    /// vPod while other apps stay focused and the mouse keeps the cursor.
    var reserveTrackpadEnabled = false
    /// True while the reservation event tap is installed and owning the
    /// trackpad (capture survives focus loss and never captures the cursor).
    private(set) var reservedCaptureActive = false
    private var reservation: TrackpadReservation?
    /// Shared-capture cursor guard: swallows only trackpad-originated pointer
    /// motion so an external mouse keeps the cursor and other apps usable.
    private var cursorShield: TrackpadCursorShield?
    /// Local fallback used without Accessibility, when the tap cannot start.
    private var sharedCursorMonitor: Any?
    /// Cursor position the guard keeps the pointer at while trackpad moves.
    private var sharedCursorAnchor: CGPoint?
    /// Test seam: supplies the reservation tap. When nil (production) a real
    /// tap is created only if Accessibility is already trusted.
    var makeReservation: (() -> TrackpadReservation?)?
    /// Test seam: re-probe for a mouse when a capture starts.
    var probeMouse: () -> Bool = { HostInputCapabilities.current().hasMouse }
    /// True while capture has warped, disassociated and hidden the pointer
    /// (trackpad-only Macs and Mouse Lock).
    private(set) var cursorCapturedExclusive = false
    /// True while fingers on the trackpad have temporarily disassociated the
    /// pointer so they turn the wheel instead of dragging the cursor.
    private(set) var pointerFrozenByTrackpad = false
    /// Seconds after the last trackpad finger activity before the pointer is
    /// handed back to the mouse, so resting fingers never hold the cursor.
    var pointerFreezeIdleTimeout: TimeInterval = 0.35
    private var lastTrackpadTouchTime: TimeInterval = 0
    /// Seconds without trackpad input or mouse input into vPod before a capture
    /// releases itself. Settable so tests can shorten it.
    var captureIdleTimeout: TimeInterval = 15
    private var captureIdleTimer: Timer?
    private var pointerFreezeTimer: Timer?
    private var lastCaptureActivity: Date?
    private var sharedGestureMonitor: Any?
    /// Test seam: decides whether the window may start a capture. Defaults to
    /// the key-window check.
    var captureWindowIsActive: ((NSWindow) -> Bool)?
    /// Test seam: records cursor actions instead of performing them.
    var pointerActionHook: ((PointerAction) -> Bool)?
    /// Non-resting indirect fingers currently on the trackpad.
    private var trackpadFingerCount = 0
    /// Direct-touch recognizer (touchscreen MacBook Pro / Sidecar, macOS 27+).
    private var directTouchRecognizer: VpodDirectTouchWheelRecognizer?
    /// Time of the last direct-touch callback, to swallow AppKit's emulated
    /// mouse copies of that touch.
    private var directTouchLastEvent: TimeInterval = 0
    /// Captured single press for the Mouse Lock virtual finger.
    private var wheelPressActive = false
    private var wheelPressCenter = false
    private var wheelPressSector = 0
    private var wheelPressStart: TimeInterval = 0
    private var wheelPressPendingUpGen = 0
    private var wheelPressPendingUps: [String: Int] = [:]
    private static let wheelHoldKeys = ["C", "M", "F", "P", "B"]
    private var trackpadKeyMonitor: Any?
    private var trackpadOriginalCursor: CGPoint?
    private var trackpadTouchID: AnyHashable?      // primary finger, for lift taps
    private var trackpadTouchStart: TimeInterval = 0
    private var trackpadTouchMoved = false
    private var trackpadLastAngle: CGFloat?
    private var trackpadAccum: CGFloat = 0
    private var trackpadVirtualPos = 0
    private var trackpadOverlayAlpha: CGFloat = 0
    private var trackpadFadeGen: Int = 0
    private var trackpadRingActive = false
    private var trackpadFingerOnCenter = false
    private var trackpadFingerSector = 0
    /// Trackpad Wheel Mode fingers: the ring finger (the first finger down on
    /// the ring; latched to the ring until it lifts, even across the Select
    /// zone) and button fingers (any other finger; presses the button under
    /// it while a click is held).
    private enum TrackpadRole: Equatable { case ring, button }
    private var trackpadRoles: [AnyHashable: TrackpadRole] = [:]
    private var trackpadOrder: [AnyHashable] = []
    private var trackpadRingFinger: AnyHashable?
    private var trackpadRingSector = 0
    private var trackpadFingerHits: [AnyHashable: TrackpadWheelHit] = [:]
    /// True while a trackpad click (mouse down) is held.
    private var trackpadClickActive = false
    /// True while the held click is macOS's two-finger right click (combo):
    /// its buttons stay held through finger drift until the right click ends.
    private var trackpadComboActive = false
    /// Wheel buttons whose down key the trackpad sent and not yet released.
    private var trackpadPressed: [Int: TimeInterval] = [:]
    /// Buttons the current click owns (released on click-up or last finger lift).
    private var trackpadClickButtons: Set<Int> = []
    private var trackpadUpGen = 0
    private var trackpadPendingUps: [String: Int] = [:]
    /// Runner hold keys indexed by wheel button (0 = Select, 1...4 = sectors); lowercase releases.
    private static let trackpadComboKeys = ["C", "M", "F", "P", "B"]
    /// Select hit zone: a tall rectangle with the 40 pt circle drawn over it.
    /// Area 4 * 31 * 42.5 = 5270 vs the circle's 5026 (+4.8%): slightly taller
    /// so a finger aiming for Select that lands low presses Select instead of
    /// Play/Pause, and narrower so sideways drift does not add accidental
    /// Select presses. Shared with the touch hosts via the pressure contract.
    static let selectHalfWidth: CGFloat = 31
    static let selectHalfHeight: CGFloat = 42.5
    private var dragTouchRadius: CGFloat?

    var onPowerOnRequested: (() -> Void)?
    var onUnmountRequested: (() -> Void)?
    var onTrackpadWheelModeChanged: ((Bool) -> Void)?
    var onQuickMenuRequested: ((NSEvent) -> Void)?

    init(frame: NSRect, bridge: RunnerBridge) {
        self.bridge = bridge
        // Screen centered horizontally with authentic iPod Classic upper-half proportion.
        screenRect = NSRect(x: (frame.width - 320) / 2, y: frame.height - 278, width: 320, height: 240)
        wheelCenter = NSPoint(x: frame.width / 2, y: 170)
        super.init(frame: frame)

        wantsLayer = true
        layer?.masksToBounds = false

        // The chassis silhouette is a raw OS material — Liquid Glass on
        // macOS 26+, under-window vibrancy on macOS 13-15 — clipped to the
        // rounded iPod shape. No painted fill or tint of our own.
        let chassis: NSView
        if #available(macOS 26.0, *) {
            let glass = NSGlassEffectView(frame: NSRect(x: 0, y: 0, width: frame.width, height: frame.height))
            glass.autoresizingMask = [.width, .height]
            glass.cornerRadius = chassisCorner
            glass.style = .clear
            let inside = NSView(frame: NSRect(x: 0, y: 0, width: frame.width, height: frame.height))
            inside.wantsLayer = true
            inside.layer?.backgroundColor = NSColor.clear.cgColor
            glass.contentView = inside
            chassis = glass
        } else {
            let vibrancy = NSVisualEffectView(frame: NSRect(x: 0, y: 0, width: frame.width, height: frame.height))
            vibrancy.autoresizingMask = [.width, .height]
            vibrancy.material = .underWindowBackground
            vibrancy.blendingMode = .behindWindow
            vibrancy.state = .active
            vibrancy.wantsLayer = true
            vibrancy.layer?.cornerRadius = chassisCorner
            vibrancy.layer?.cornerCurve = .continuous
            vibrancy.layer?.masksToBounds = true
            chassis = vibrancy
        }
        addSubview(chassis)

        // The wheel ring is the Settings/Finder sidebar material — semi-
        // translucent, mostly opaque, tinted by the wallpaper — masked to
        // the annulus so the center Select button stays fully transparent
        // and shows the chassis material.
        let ringRect = wheelRect
        let ring = NSVisualEffectView(frame: ringRect)
        ring.material = .sidebar
        ring.blendingMode = .behindWindow
        ring.state = .active
        ring.wantsLayer = true
        ring.wantsLayer = true
        let annulus = CAShapeLayer()
        annulus.fillRule = .evenOdd
        let ringPath = CGMutablePath()
        ringPath.addEllipse(in: NSRect(x: 0, y: 0, width: ringRect.width, height: ringRect.height))
        let rc = wheelRadius
        ringPath.addEllipse(in: NSRect(x: rc - centerRadius, y: rc - centerRadius,
                                       width: centerRadius * 2, height: centerRadius * 2))
        annulus.path = ringPath
        ring.layer?.mask = annulus
        addSubview(ring)

        // Elevation shadow for the floating silhouette.
        let chassisShadow = NSShadow()
        chassisShadow.shadowOffset = NSSize(width: 0, height: -8)
        chassisShadow.shadowBlurRadius = 24
        chassisShadow.shadowColor = NSColor(white: 0, alpha: 0.30)
        self.shadow = chassisShadow

        // The click wheel and center Select button have no backing fill of
        // their own beyond the ring material: the chassis material shows
        // through everywhere else, and the overlay draws only rims, glyphs
        // and press tints.
        let overlay = HardwareSurfaceOverlay(owner: self)
        overlay.frame = bounds
        overlay.autoresizingMask = [.width, .height]
        addSubview(overlay)
        surfaceOverlay = overlay

        // The LCD picture lives in its own layer ABOVE the bezel overlay so
        // bezel/glass redraws can never occlude live 320x240 guest frames.
        panelView.frame = screenRect
        panelView.wantsLayer = true
        panelView.layer?.backgroundColor = NSColor.black.cgColor
        panelView.layer?.cornerRadius = 4
        panelView.layer?.cornerCurve = .continuous
        panelView.layer?.masksToBounds = true
        panelView.layer?.contentsGravity = .resize
        panelView.layer?.magnificationFilter = .nearest
        panelView.layer?.minificationFilter = .nearest
        panelView.isHidden = true
        addSubview(panelView)

        // Trackpad Wheel Mode takes indirect touches exclusively: the pointer
        // is disassociated and hidden while a finger drives the wheel ring.
        acceptsTouchEvents = true
        allowedTouchTypes = [.indirect]
        wantsRestingTouches = true

        // Direct touches (touchscreen MacBook Pro, Sidecar on macOS 27) reach
        // apps only through gesture recognizers; the recognizer drives the
        // same wheel contract as the iOS and Android touch hosts.
        if #available(macOS 27.0, *) {
            let recognizer = VpodDirectTouchWheelRecognizer(target: nil, action: nil)
            recognizer.wheel.fixed = VpodDirectWheelGeometry(
                center: CGPoint(x: wheelCenter.x, y: frame.height - wheelCenter.y),
                radius: wheelRadius)
            recognizer.wheel.send = { [weak self] bytes in
                guard let self, !self.bridge.isHoldOn else { return }
                self.bridge.sendRaw(String(decoding: bytes, as: UTF8.self))
            }
            recognizer.onUpdate = { [weak self, weak recognizer] in
                guard let self, let recognizer else { return }
                self.directTouchLastEvent = CACurrentMediaTime()
                if recognizer.wheel.isActive {
                    if self.bridge.isDriveMounted { self.onUnmountRequested?() }
                    else if self.bridge.isPoweredOff { self.onPowerOnRequested?() }
                }
                self.syncDirectTouchOverlay(recognizer.wheel)
            }
            directTouchRecognizer = recognizer
            addGestureRecognizer(recognizer)
        }
    }

    required init?(coder: NSCoder) { fatalError() }

    private var wheelRect: NSRect {
        NSRect(x: wheelCenter.x - wheelRadius, y: wheelCenter.y - wheelRadius,
               width: wheelRadius * 2, height: wheelRadius * 2)
    }

    /// Refresh the LCD layer without redrawing the static glass chrome.
    private func updatePanelLayer() {
        // The guest's last frame must never linger as a frozen picture: while
        // a planned stop is under way (Start Fresh, install, sync, firmware,
        // restart), the LCD shows the status splash instead.
        let visible = panelImage != nil && bridge.isRunning && !bridge.isPoweredOff && !bridge.isDriveMounted
        panelView.isHidden = !visible
        if visible != panelLayerVisible {
            panelLayerVisible = visible
            // The overlay caches the opaque boot placeholder. Repaint it once
            // when the LCD layer appears or disappears so it cannot cover the
            // live guest picture; steady-state frames touch only panelView.
            surfaceOverlay?.needsDisplay = true
        }
        guard visible, let image = panelImage else { return }
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        panelView.layer?.contents = image
        CATransaction.commit()
    }

    func syncPanelState() {
        if !bridge.isRunning {
            cancelTrackpadInput()
            cancelWheelPress()
        }
        updatePanelLayer()
    }

    /// The guest's Clicker setting turned off (or back on). While it is off
    /// the trackpad feeds no capacitive wheel input; button presses still
    /// work. A ring already down lifts at once, and the finger stays latched
    /// to the ring so the next move after it comes back starts scrolling again.
    func piezoClickerChanged(_ on: Bool) {
        guard !on else { return }
        if trackpadRingActive {
            bridge.wheelTouchUp()
            trackpadRingActive = false
        }
        trackpadAccum = 0
        if let ring = trackpadRingFinger, let hit = trackpadFingerHits[ring] {
            trackpadLastAngle = hit.angle
        }
        markWheelDirty()
    }

    override func viewDidChangeEffectiveAppearance() {
        super.viewDidChangeEffectiveAppearance()
        markSurfaceDirty()
    }

    @objc func toggleHoldSwitch() {
        bridge.toggleHold()
        if bridge.isHoldOn {
            cancelTrackpadInput()
            cancelWheelPress()
            directTouchRecognizer?.cancelGesture()
        }
        markSurfaceDirty()
    }

    override var acceptsFirstResponder: Bool { true }
    override func acceptsFirstMouse(for event: NSEvent?) -> Bool { true }

    private func angle(_ p: NSPoint) -> CGFloat {
        atan2(p.y - wheelCenter.y, p.x - wheelCenter.x)
    }

    private func normalize(_ a: CGFloat) -> CGFloat {
        var d = a
        while d > .pi { d -= 2 * .pi }
        while d < -.pi { d += 2 * .pi }
        return d
    }

    private func sector(_ p: NSPoint) -> Int {
        sector(forAngle: angle(p))
    }

    private func sector(forAngle a: CGFloat) -> Int {
        // 1: top (MENU), 2: right (Next), 3: bottom (Play/Pause), 4: left (Prev)
        let deg = a * 180 / .pi
        if deg >= 45 && deg < 135 { return 1 }
        if deg >= -45 && deg < 45 { return 2 }
        if deg >= -135 && deg < -45 { return 3 }
        return 4
    }

    private func raw96(forAngle a: CGFloat) -> Int {
        var cw = (90.0 - a * 180.0 / .pi).truncatingRemainder(dividingBy: 360.0)
        if cw < 0 { cw += 360.0 }
        return min(95, Int(cw / 3.75))
    }

    /// Exact bijection mapping 0..95 hardware wheel counts to 0..119 wire @xx
    /// positions so s5l8702.c `(pos * 96) / 120` recovers every single count.
    private func wirePos(forRaw96 raw: Int) -> Int {
        let r = ((raw % 96) + 96) % 96
        return ((r * 5 + 3) / 4) % 120
    }

    private func markWheelDirty() {
        surfaceOverlay?.setNeedsDisplay(wheelRect.insetBy(dx: -24, dy: -24))
    }

    private func markSurfaceDirty() {
        for sub in subviews { sub.needsDisplay = true }
    }

    override func rightMouseDown(with event: NSEvent) {
        // AppKit emulates a long direct touch as a right click; the touch
        // recognizer owns that gesture.
        if directTouchActive && event.subtype == .touch { return }
        if trackpadWheelMode && cursorCapturedExclusive && isRealMouseButton(event) {
            switchExclusiveTrackpadCaptureToSharedCursor()
        }
        // macOS reports a two-finger press as a right click. With a mouse
        // connected, a mouse right-click is ordinary mouse input (Quick Menu).
        if trackpadWheelMode && (isTrackpadClick(event) || hidesCursorForTrackpadCapture) {
            noteCaptureActivity()
            trackpadRightClickDown()
            return
        }
        if isRealMouseButton(event) { hostHasMouse = true }
        if mouseLockMode { setWheelCapture(nil); return } // right-click releases Mouse Lock
        if trackpadWheelMode { noteCaptureActivity() }
        if let handler = onQuickMenuRequested {
            handler(event)
        } else {
            super.rightMouseDown(with: event)
        }
    }

    override func rightMouseUp(with event: NSEvent) {
        if directTouchActive && event.subtype == .touch { return }
        if trackpadWheelMode && cursorCapturedExclusive && isRealMouseButton(event) {
            switchExclusiveTrackpadCaptureToSharedCursor()
        }
        if isRealMouseButton(event) { hostHasMouse = true }
        if trackpadWheelMode && (isTrackpadClick(event) || hidesCursorForTrackpadCapture) {
            if trackpadClickActive { trackpadClickUp() } else { super.rightMouseUp(with: event) }
        } else if !mouseLockMode {
            super.rightMouseUp(with: event)
        }
    }

    /// Trackpad capture hides and locks the cursor only on a trackpad-only Mac.
    var hidesCursorForTrackpadCapture: Bool { !hostHasMouse }

    /// True while a shared-cursor trackpad capture (mouse + trackpad) is active.
    var isSharedTrackpadCapture: Bool { trackpadWheelMode && !cursorCapturedExclusive }

    /// True while the shared-capture gesture monitor is installed.
    var sharedGestureMonitorInstalled: Bool { sharedGestureMonitor != nil }

    /// True when an event came from a real mouse rather than the trackpad:
    /// macOS marks touch-generated mouse events with `NSEventSubtypeTouch`.
    private func isRealMouseButton(_ event: NSEvent) -> Bool {
        event.subtype != .touch && trackpadFingerCount == 0
    }

    /// Pointer movement is only attributable to the trackpad through its touch
    /// subtype; resting fingers must not stop a real mouse from being noticed.
    /// AppKit marks touch-generated copies with the touch subtype too, so a
    /// direct touch in progress does not hide a real mouse.
    private func isRealMouseMove(_ event: NSEvent) -> Bool {
        event.subtype != .touch
    }

    /// A real mouse event arrived during an exclusive (hidden-cursor) trackpad
    /// capture: the IOKit probe missed the mouse (asleep receiver, Bluetooth
    /// mouse not connected yet, or a mouse plugged in after launch). Hand the
    /// cursor straight back — re-associate, unhide, restore its pre-capture
    /// position — and keep the trackpad captured with the cursor shared.
    private func switchExclusiveTrackpadCaptureToSharedCursor() {
        guard trackpadWheelMode, cursorCapturedExclusive else { return }
        hostHasMouse = true
        if performPointerAction(.associate(true)) { pointerFrozenByTrackpad = false }
        if let cursor = trackpadOriginalCursor { _ = performPointerAction(.warp(cursor)) }
        trackpadOriginalCursor = nil
        _ = performPointerAction(.unhide)
        cursorCapturedExclusive = false
        installSharedGestureMonitor()
        startSharedCursorGuard()
        onTrackpadWheelModeChanged?(true)
    }

    /// Install the local `.gesture` monitor that owns trackpad touches while
    /// the cursor is shared. Returns true when it is installed.
    @discardableResult
    private func installSharedGestureMonitor() -> Bool {
        if sharedGestureMonitor != nil { return true }
        sharedGestureMonitor = NSEvent.addLocalMonitorForEvents(matching: .gesture) { [weak self] event in
            guard let self else { return event }
            return self.handleSharedGestureEvent(event) ? nil : event
        }
        return sharedGestureMonitor != nil
    }

    /// Start guarding the free (shared) cursor from trackpad pointer motion.
    /// With Accessibility an active event tap swallows only touch-subtype
    /// pointer events; without it a local monitor warps the cursor back to
    /// its anchor for those moves. Normal mouse events always pass through.
    private func startSharedCursorGuard() {
        if sharedCursorAnchor == nil {
            sharedCursorAnchor = CGEvent(source: nil)?.location
        }
        if cursorShield == nil, TrackpadReservation.isTrusted {
            let shield = TrackpadCursorShield()
            if shield.start() { cursorShield = shield }
        }
        if cursorShield == nil && sharedCursorMonitor == nil {
            sharedCursorMonitor = NSEvent.addLocalMonitorForEvents(
                matching: [.mouseMoved, .leftMouseDragged, .rightMouseDragged, .otherMouseDragged]) { [weak self] event in
                guard let self else { return event }
                return self.handleSharedCursorEvent(event)
            }
        }
    }

    private func stopSharedCursorGuard() {
        cursorShield?.stop()
        cursorShield = nil
        if let monitor = sharedCursorMonitor { NSEvent.removeMonitor(monitor) }
        sharedCursorMonitor = nil
        sharedCursorAnchor = nil
    }

    /// Local fallback: swallow trackpad pointer motion and snap the cursor to
    /// its anchor; real mouse motion updates the anchor and passes through.
    private func handleSharedCursorEvent(_ event: NSEvent) -> NSEvent? {
        guard trackpadWheelMode, !cursorCapturedExclusive, !reservedCaptureActive else { return event }
        if event.subtype == .touch {
            if let anchor = sharedCursorAnchor { _ = performPointerAction(.warp(anchor)) }
            return nil
        }
        sharedCursorAnchor = CGEvent(source: nil)?.location
        return event
    }

    /// True while a direct touch is down or just ended, so AppKit's emulated
    /// mouse copies of a touchscreen / Sidecar gesture are ignored.
    var directTouchActive: Bool {
        if let recognizer = directTouchRecognizer, recognizer.wheel.isActive { return true }
        return CACurrentMediaTime() - directTouchLastEvent < 0.25
    }

    /// Mirror the direct-touch wheel state onto the on-screen highlight and cue.
    private func syncDirectTouchOverlay(_ wheel: VpodDirectTouchWheel) {
        let held = wheel.heldButtons.map(\.rawValue).sorted()
        // Quadrant cues mark presses only, never a resting finger's position.
        highlightedSector = held.first(where: { $0 != 0 }) ?? 0
        centerPressed = wheel.heldButtons.contains(.select)
        if let finger = wheel.finger {
            // The recognizer works in y-down coordinates; the view is y-up.
            let p = NSPoint(x: finger.x, y: bounds.height - finger.y)
            dragTouchAngle = atan2(p.y - wheelCenter.y, p.x - wheelCenter.x)
            dragTouchRadius = hypot(p.x - wheelCenter.x, p.y - wheelCenter.y)
        } else {
            dragTouchAngle = nil
            dragTouchRadius = nil
        }
        bumpTrackpadOverlay()
        markWheelDirty()
    }

    /// Hold the wheel button under a captured press: the down key reaches the
    /// guest at press time so holding a button works like the physical wheel;
    /// the up key follows on release, no sooner than the button's minimum
    /// press width (Select needs about 200 ms to register).
    private func beginWheelPress(center: Bool, sector: Int) {
        guard !wheelPressActive, !bridge.isHoldOn, center || sector != 0 else { return }
        wheelPressActive = true
        wheelPressCenter = center
        wheelPressSector = sector
        wheelPressStart = CACurrentMediaTime()
        let down = Self.wheelHoldKeys[center ? 0 : sector]
        wheelPressPendingUps[down.lowercased()] = nil
        bridge.sendRaw(down)
    }

    private func finishWheelPress() {
        guard wheelPressActive else { return }
        wheelPressActive = false
        let center = wheelPressCenter
        let sector = wheelPressSector
        wheelPressCenter = false
        wheelPressSector = 0
        if center && trackpadFingerOnCenter && bridge.isPoweredOff { onPowerOnRequested?() }
        guard center || sector != 0 else { return }
        let up = Self.wheelHoldKeys[center ? 0 : sector].lowercased()
        let elapsed = CACurrentMediaTime() - wheelPressStart
        let minHold: TimeInterval = center ? 0.22 : 0.085
        if elapsed >= minHold {
            bridge.sendRaw(up)
        } else {
            wheelPressPendingUpGen &+= 1
            let gen = wheelPressPendingUpGen
            wheelPressPendingUps[up] = gen
            DispatchQueue.main.asyncAfter(deadline: .now() + (minHold - elapsed)) { [weak self] in
                guard let self, self.wheelPressPendingUps[up] == gen else { return }
                self.wheelPressPendingUps[up] = nil
                self.bridge.sendRaw(up)
            }
        }
    }

    /// Release a held press at once (capture lost, guest stopped, hold switch).
    private func cancelWheelPress() {
        guard wheelPressActive else { return }
        wheelPressActive = false
        let center = wheelPressCenter
        let sector = wheelPressSector
        wheelPressCenter = false
        wheelPressSector = 0
        guard center || sector != 0 else { return }
        let up = Self.wheelHoldKeys[center ? 0 : sector].lowercased()
        wheelPressPendingUps[up] = nil
        bridge.sendRaw(up)
    }

    /// Deliver one wheel button click: Select on the center (powering the
    /// guest on when it is off), otherwise the sector button under the finger.
    private func clickWheelButton(center: Bool, sector: Int) {
        if center {
            if bridge.isPoweredOff {
                onPowerOnRequested?()
            } else {
                bridge.press("\n", releaseDelay: 0.055)
            }
        } else if sector != 0 {
            switch sector {
            case 1: bridge.press("M", releaseDelay: 0.085)
            case 2: bridge.press("F", releaseDelay: 0.085)
            case 3: bridge.press("P", releaseDelay: 0.085)
            default: bridge.press("B", releaseDelay: 0.085)
            }
        }
    }

    /// Wheel button under a mapped point: Select inside the rectangular Select
    /// zone, otherwise the sector at the point's angle.
    private func trackpadButton(at hit: TrackpadWheelHit) -> Int {
        hit.onCenter ? 0 : hit.sector
    }

    /// Send one wheel button down (no-op when it is already held or the hold
    /// switch is on). Every press and release is its own guest key edge, so
    /// the guest's own piezo clicker gives the press and release haptics.
    private func pressTrackpadButton(_ button: Int) {
        guard !bridge.isHoldOn, button >= 0, button < Self.trackpadComboKeys.count else { return }
        guard trackpadPressed[button] == nil else { return }
        let down = Self.trackpadComboKeys[button]
        trackpadPendingUps[down.lowercased()] = nil
        trackpadPressed[button] = CACurrentMediaTime()
        bridge.sendRaw(down)
    }

    /// Release one held wheel button. Select keeps its ~200 ms press width and
    /// a sector its 85 ms width, so a quick tap still registers in the guest.
    /// `notBefore` delays this release so a multi-button chord stays in sorted
    /// order (Select before its sector) while both debounces elapse.
    @discardableResult
    private func releaseTrackpadButton(_ button: Int, notBefore: TimeInterval = 0) -> TimeInterval {
        guard let start = trackpadPressed[button] else { return 0 }
        trackpadPressed[button] = nil
        let up = Self.trackpadComboKeys[button].lowercased()
        let elapsed = CACurrentMediaTime() - start
        let minHold: TimeInterval = (button == 0) ? 0.22 : 0.085
        let delay = max(minHold - elapsed, notBefore)
        if delay <= 0 {
            bridge.sendRaw(up)
            return 0
        }
        trackpadUpGen &+= 1
        let gen = trackpadUpGen
        trackpadPendingUps[up] = gen
        DispatchQueue.main.asyncAfter(deadline: .now() + delay) { [weak self] in
            guard let self, self.trackpadPendingUps[up] == gen else { return }
            self.trackpadPendingUps[up] = nil
            self.bridge.sendRaw(up)
        }
        return delay
    }

    /// Buttons the fingers press right now: every button finger's button, or
    /// the ring finger's sector when it is the only finger down. A second
    /// finger clicking Select does not also press the sector under the
    /// circling finger.
    private func trackpadTargetButtons() -> Set<Int> {
        let buttonFingers = trackpadOrder.filter { trackpadRoles[$0] == .button }
        if !buttonFingers.isEmpty {
            var buttons = Set<Int>()
            for id in buttonFingers {
                if let hit = trackpadFingerHits[id] { buttons.insert(trackpadButton(at: hit)) }
            }
            return buttons
        }
        if trackpadRingFinger != nil && trackpadRingSector != 0 { return [trackpadRingSector] }
        return []
    }

    /// While a click is held, keep the held buttons in line with the fingers:
    /// an extra finger landing adds its button, a lifting finger drops its
    /// button, and a pressed finger rolling onto another sector releases the
    /// old button and presses the new one (each edge clicks in the guest).
    private func syncTrackpadClickButtons() {
        guard trackpadClickActive, !trackpadComboActive else { return }
        let target = trackpadTargetButtons()
        for b in trackpadClickButtons.subtracting(target).sorted() { releaseTrackpadButton(b) }
        for b in target.subtracting(trackpadClickButtons).sorted() { pressTrackpadButton(b) }
        trackpadClickButtons = target
        syncTrackpadHighlight()
    }

    /// Quadrant and Select highlights mark pressed buttons only, never a
    /// finger resting or hovering over a button.
    private func syncTrackpadHighlight() {
        let pressed = Set(trackpadPressed.keys)
        highlightedSector = pressed.filter { $0 != 0 }.sorted().first ?? 0
        centerPressed = pressed.contains(0)
    }

    /// A click down in Trackpad Wheel Mode: press the button under every
    /// finger down (or the ring finger's sector when it is alone). Extra
    /// fingers landing while the click stays held add their buttons through
    /// syncTrackpadClickButtons.
    private func trackpadClickDown() {
        guard bridge.isRunning, !bridge.isHoldOn else { return }
        trackpadTouchMoved = true // a press is not also a lift tap
        if trackpadClickActive { syncTrackpadClickButtons(); return }
        trackpadClickActive = true
        trackpadComboActive = false
        trackpadClickButtons = []
        syncTrackpadClickButtons()
        bumpTrackpadOverlay()
        markSurfaceDirty()
    }

    /// A right click is macOS's two-finger press: press the button under every
    /// finger down and hold them through finger drift until the right click
    /// ends or the last finger lifts. A single-finger right click is ignored.
    @discardableResult
    private func trackpadRightClickDown() -> Bool {
        guard bridge.isRunning, !bridge.isHoldOn, trackpadFingerCount >= 2 else { return false }
        trackpadTouchMoved = true // a press is not also a lift tap
        if trackpadClickActive { trackpadClickUp() }
        trackpadClickActive = true
        trackpadComboActive = true
        trackpadClickButtons = []
        var buttons = Set<Int>()
        for id in trackpadOrder {
            if let hit = trackpadFingerHits[id] { buttons.insert(trackpadButton(at: hit)) }
        }
        for b in buttons.sorted() { pressTrackpadButton(b) }
        trackpadClickButtons = buttons
        syncTrackpadHighlight()
        bumpTrackpadOverlay()
        markSurfaceDirty()
        return true
    }

    /// A click up: release every button the click held, keeping sorted order
    /// even when two debounced releases fall due at once.
    private func trackpadClickUp() {
        guard trackpadClickActive else { return }
        trackpadClickActive = false
        trackpadComboActive = false
        var delay: TimeInterval = 0
        for b in trackpadClickButtons.sorted() {
            delay = max(delay, releaseTrackpadButton(b, notBefore: delay))
        }
        trackpadClickButtons = []
        syncTrackpadHighlight()
        markSurfaceDirty()
    }

    /// Release every held trackpad button and drop the finger model at once
    /// (capture lost, guest stopped, hold switch, cancel).
    private func cancelTrackpadInput() {
        trackpadClickActive = false
        trackpadComboActive = false
        trackpadClickButtons = []
        for b in trackpadPressed.keys.sorted() {
            trackpadPressed[b] = nil
            let up = Self.trackpadComboKeys[b].lowercased()
            trackpadPendingUps[up] = nil
            bridge.sendRaw(up)
        }
        trackpadPendingUps.removeAll()
        if trackpadRingActive {
            bridge.wheelTouchUp()
            trackpadRingActive = false
        }
        trackpadRoles.removeAll()
        trackpadOrder.removeAll()
        trackpadRingFinger = nil
        trackpadRingSector = 0
        trackpadFingerHits.removeAll()
        trackpadTouchID = nil
        trackpadLastAngle = nil
        trackpadAccum = 0
        trackpadTouchMoved = false
        trackpadFingerOnCenter = false
        trackpadFingerSector = 0
        dragTouchAngle = nil
        dragTouchRadius = nil
        highlightedSector = 0
        centerPressed = false
        markSurfaceDirty()
    }

    /// Touch phases of the indirect fingers in one AppKit or gesture event.
    private struct IndirectTouches {
        let touching: [NSTouch]
        let began: [NSTouch]
        let moved: [NSTouch]
        let ended: [NSTouch]
        let cancelled: [NSTouch]

        init(touching: [NSTouch], began: [NSTouch], moved: [NSTouch], ended: [NSTouch], cancelled: [NSTouch]) {
            self.touching = touching
            self.began = began
            self.moved = moved
            self.ended = ended
            self.cancelled = cancelled
        }

        init(all: [NSTouch]) {
            touching = all.filter { !$0.phase.isDisjoint(with: .touching) }
            began = all.filter { $0.phase.contains(.began) }
            moved = all.filter { $0.phase.contains(.moved) }
            ended = all.filter { $0.phase.contains(.ended) }
            cancelled = all.filter { $0.phase.contains(.cancelled) }
        }
    }

    override func mouseDown(with event: NSEvent) {
        if directTouchActive && event.subtype == .touch { return }
        if trackpadWheelMode && cursorCapturedExclusive && isRealMouseButton(event) {
            switchExclusiveTrackpadCaptureToSharedCursor()
        }
        if trackpadWheelMode && (isTrackpadClick(event) || hidesCursorForTrackpadCapture) {
            window?.makeFirstResponder(self)
            noteCaptureActivity()
            trackpadClickDown()
            return
        }
        if isRealMouseButton(event) { hostHasMouse = true }
        if trackpadWheelMode {
            // Mouse click with a mouse connected: ordinary mouse input; the
            // trackpad capture stays active and the mouse keeps its cursor.
            noteCaptureActivity()
        }
        if mouseLockMode {
            window?.makeFirstResponder(self)
            let hit = wheelHit(at: mouseLockPoint)
            if hit.onCenter {
                centerPressed = true
                beginWheelPress(center: true, sector: 0)
            } else if hit.sector != 0 {
                highlightedSector = hit.sector
                beginWheelPress(center: false, sector: hit.sector)
            }
            markSurfaceDirty()
            return
        }
        // QEMU-style click-to-capture: a trackpad click in the window grabs
        // the trackpad for the wheel when Trackpad Wheel Mode is on, and the
        // opt-in Mouse Lock grabs a regular mouse. The grabbing click is
        // swallowed; the next drag or click drives the guest.
        if !bridge.isPoweredOff && !bridge.isDriveMounted {
            let fromTrackpad = isTrackpadClick(event)
            switch wheelCaptureDecision(fromTrackpad: fromTrackpad,
                                        trackpadEnabled: trackpadCaptureEnabled,
                                        mouseLockEnabled: mouseLockEnabled) {
            case .trackpad, .mouse:
                window?.makeKey()
                NSApp.activate(ignoringOtherApps: true)
                if setWheelCapture(fromTrackpad ? .trackpad : .mouse) { return }
            case .none:
                break
            }
        }
        window?.makeFirstResponder(self)
        let p = convert(event.locationInWindow, from: nil)
        let d = hypot(p.x - wheelCenter.x, p.y - wheelCenter.y)
        highlightedSector = 0
        centerPressed = false
        dragTouchAngle = nil
        dragTouchRadius = nil
        windowDragOrigin = nil

        // Clicking the screen while powered off or mounted offers immediate recovery.
        if screenRect.contains(p) {
            if bridge.isPoweredOff {
                onPowerOnRequested?()
                return
            }
            if bridge.isDriveMounted {
                onUnmountRequested?()
                return
            }
        }

        if d <= wheelRadius {
            dragLastAngle = angle(p)
            dragAccum = 0
            dragMoved = false
            if isSelectZone(p) {
                centerPressed = true
            } else {
                dragStartSector = sector(p)
                highlightedSector = dragStartSector
                dragVirtualPos = raw96(forAngle: angle(p))
                bridge.wheelTouchAt(wirePos(forRaw96: dragVirtualPos)) // absolute capacitive touch down
            }
            markSurfaceDirty()
        } else {
            // Dragging the chassis outside the wheel moves the Simulator window cleanly.
            windowDragOrigin = event.locationInWindow
        }
    }

    override func mouseDragged(with event: NSEvent) {
        if directTouchActive && event.subtype == .touch { return }
        if trackpadWheelMode && cursorCapturedExclusive && isRealMouseButton(event) {
            switchExclusiveTrackpadCaptureToSharedCursor()
        }
        if trackpadWheelMode {
            // Trackpad drags are driven by touches; with a mouse connected a
            // mouse drag is ordinary mouse input while capture stays on.
            if isTrackpadClick(event) || hidesCursorForTrackpadCapture {
                if !cursorCapturedExclusive && !reservedCaptureActive,
                   event.subtype == .touch, let anchor = sharedCursorAnchor {
                    _ = performPointerAction(.warp(anchor))
                }
                return
            }
            noteCaptureActivity()
            if pointerFrozenByTrackpad { unfreezePointerAfterTrackpad() }
            if cursorShield == nil { sharedCursorAnchor = CGEvent(source: nil)?.location }
        }
        if mouseLockMode {
            noteCaptureActivity()
            moveMouseLock(by: event)
            return
        }

        if let origin = windowDragOrigin, let win = window {
            let cur = event.locationInWindow
            var f = win.frame
            f.origin.x += cur.x - origin.x
            f.origin.y += cur.y - origin.y
            win.setFrameOrigin(f.origin)
            return
        }

        guard let last = dragLastAngle else { return }
        let p = convert(event.locationInWindow, from: nil)
        if centerPressed && isSelectZone(p) { return }

        let a = angle(p)
        let delta = normalize(last - a) // clockwise drag = positive movement
        dragLastAngle = a
        dragAccum += delta * 180 / .pi
        dragTouchAngle = a

        // Fine 1-raw-count wheel mapping: 360° / 96 = 3.75° per count so volume
        // meters and fine lists glide smoothly instead of jumping 8 counts at a time.
        // Haptics come exclusively from guest piezo FRAMEOUT_EVENT_CLICK events.
        let stepDeg: CGFloat = 3.75
        var emitted = 0
        while abs(dragAccum) >= stepDeg && emitted < 24 {
            let dir: Int = dragAccum > 0 ? 1 : -1
            dragAccum -= CGFloat(dir) * stepDeg
            dragVirtualPos = ((dragVirtualPos + dir) % 96 + 96) % 96
            bridge.wheelTouchAt(wirePos(forRaw96: dragVirtualPos))
            dragMoved = true
            highlightedSector = 0
            centerPressed = false
            emitted += 1
        }
        markWheelDirty()
    }

    override func mouseUp(with event: NSEvent) {
        if directTouchActive && event.subtype == .touch { return }
        if trackpadWheelMode && cursorCapturedExclusive && isRealMouseButton(event) {
            switchExclusiveTrackpadCaptureToSharedCursor()
        }
        if trackpadWheelMode && (isTrackpadClick(event) || hidesCursorForTrackpadCapture) {
            noteCaptureActivity()
            trackpadClickUp()
            return
        }
        if isRealMouseButton(event) { hostHasMouse = true }
        if trackpadWheelMode { noteCaptureActivity() }
        if mouseLockMode {
            noteCaptureActivity()
            centerPressed = false
            highlightedSector = 0
            finishWheelPress()
            markSurfaceDirty()
            return
        }
        if windowDragOrigin != nil {
            windowDragOrigin = nil
            return
        }
        let wasCenter = centerPressed
        defer {
            if !wasCenter && dragLastAngle != nil {
                bridge.wheelTouchUp() // capacitive touch lift
            }
            dragLastAngle = nil
            dragTouchAngle = nil
            dragTouchRadius = nil
            highlightedSector = 0
            centerPressed = false
            markSurfaceDirty()
        }
        guard dragLastAngle != nil else { return }
        let p = convert(event.locationInWindow, from: nil)
        let d = hypot(p.x - wheelCenter.x, p.y - wheelCenter.y)
        if !dragMoved && d <= wheelRadius {
            clickWheelButton(center: isSelectZone(p), sector: dragStartSector)
        }
    }

    override func mouseMoved(with event: NSEvent) {
        if mouseLockMode {
            noteCaptureActivity()
            moveMouseLock(by: event)
        } else {
            if trackpadWheelMode {
                if cursorCapturedExclusive && isRealMouseMove(event) {
                    switchExclusiveTrackpadCaptureToSharedCursor()
                }
                if isRealMouseMove(event) {
                    hostHasMouse = true
                    noteCaptureActivity()
                    if pointerFrozenByTrackpad { unfreezePointerAfterTrackpad() }
                    if cursorShield == nil { sharedCursorAnchor = CGEvent(source: nil)?.location }
                } else if !cursorCapturedExclusive && !reservedCaptureActive {
                    // Trackpad pointer motion must not drag the cursor while
                    // it turns the wheel; the external mouse still moves it.
                    if let anchor = sharedCursorAnchor { _ = performPointerAction(.warp(anchor)) }
                    return
                }
            }
            super.mouseMoved(with: event)
        }
    }

    /// Place the Mouse Lock virtual finger on the top of the wheel ring
    /// (the Menu sector) and start its capacitive ring there.
    func resetMouseLockFinger() {
        mouseLockPoint = NSPoint(x: wheelCenter.x, y: wheelCenter.y + wheelRadius * 0.78)
        trackpadRingActive = false
        trackpadLastAngle = nil
        trackpadAccum = 0
        moveWheelFinger(to: wheelHit(at: mouseLockPoint))
    }

    /// Move the Mouse Lock virtual finger by the captured mouse's relative
    /// motion (NSEvent deltas are device-space: positive deltaY is downward).
    private func moveMouseLock(by event: NSEvent) {
        mouseLockPoint.x += event.deltaX
        mouseLockPoint.y -= event.deltaY
        let box = wheelRect.insetBy(dx: 4, dy: 4)
        mouseLockPoint.x = min(max(mouseLockPoint.x, box.minX), box.maxX)
        mouseLockPoint.y = min(max(mouseLockPoint.y, box.minY), box.maxY)
        moveWheelFinger(to: wheelHit(at: mouseLockPoint))
        if wheelPressActive { highlightedSector = wheelPressCenter ? 0 : wheelPressSector }
        if wheelPressActive && wheelPressCenter { centerPressed = trackpadFingerOnCenter }
        bumpTrackpadOverlay()
        markWheelDirty()
    }

    /// True when a click came from a trackpad finger rather than a mouse:
    /// non-resting indirect touches are the primary signal, and macOS's
    /// NSEventSubtypeTouch marks touch-generated mouse events as a fallback.
    /// AppKit also gives direct-touch (touchscreen / Sidecar) emulated clicks
    /// that subtype, so those are excluded while a direct touch is active.
    func isTrackpadClick(_ event: NSEvent) -> Bool {
        trackpadFingerCount > 0 || (event.subtype == .touch && !directTouchActive)
    }

    /// Capture the pointer for wheel input while the window is active; any
    /// key releases it. `.trackpad` maps indirect touches onto the wheel;
    /// `.mouse` (opt-in Mouse Lock) maps relative mouse motion onto a virtual
    /// finger. Passing nil releases whichever capture is active.
    @discardableResult
    func setWheelCapture(_ mode: WheelCapture?) -> Bool {
        let current: WheelCapture? = trackpadWheelMode ? .trackpad : (mouseLockMode ? .mouse : nil)
        guard mode != current else { return true }
        if let mode {
            if current != nil, !releaseWheelCapture() { return false }
            guard let window, captureWindowIsActive?(window) ?? window.isKeyWindow else {
                NSLog("vPod: capture refused — window not key (app active=\(NSApp.isActive))")
                return false
            }
            // A mouse seen now or at any earlier time keeps the cursor free;
            // the probe can miss a mouse whose receiver or Bluetooth link is
            // asleep. The reserved tap also never captures the cursor.
            if probeMouse() { hostHasMouse = true }
            let reservationCandidate: TrackpadReservation? = mode == .trackpad && reserveTrackpadEnabled
                ? (makeReservation?() ?? (TrackpadReservation.isTrusted ? TrackpadReservation() : nil))
                : nil
            let reserved = reservationCandidate != nil
            // Trackpad-only Macs capture the cursor (QEMU-style). With a mouse
            // connected (or a reserved trackpad) the cursor stays visible and
            // free for the desktop. Mouse Lock always captures.
            let exclusive = mode == .mouse || (!reserved && hidesCursorForTrackpadCapture)
            if exclusive {
                guard let cursor = CGEvent(source: nil)?.location,
                      let primaryScreen = NSScreen.screens.first else {
                    NSLog("vPod: capture refused — no cursor or screen")
                    return false
                }
                let point = window.convertPoint(toScreen: convert(wheelCenter, to: nil))
                let target = CGPoint(x: point.x, y: primaryScreen.frame.maxY - point.y)
                guard performPointerAction(.warp(target)) else {
                    NSLog("vPod: capture refused — cursor warp failed")
                    return false
                }
                guard performPointerAction(.associate(false)) else {
                    _ = performPointerAction(.warp(cursor))
                    NSLog("vPod: capture refused — cursor associate failed")
                    return false
                }
                trackpadOriginalCursor = cursor
                cursorCapturedExclusive = true
            }
            switch mode {
            case .trackpad:
                trackpadWheelMode = true
            case .mouse:
                mouseLockMode = true
                resetMouseLockFinger()
            }
            if let candidate = reservationCandidate {
                guard startReservedCapture(candidate) else {
                    trackpadWheelMode = false
                    if cursorCapturedExclusive {
                        _ = performPointerAction(.associate(true))
                        if let cursor = trackpadOriginalCursor { _ = performPointerAction(.warp(cursor)) }
                        trackpadOriginalCursor = nil
                        _ = performPointerAction(.unhide)
                        cursorCapturedExclusive = false
                    }
                    NSLog("vPod: reserved trackpad capture refused — event tap unavailable")
                    return false
                }
            }
            window.makeFirstResponder(self)
            if exclusive { _ = performPointerAction(.hide) }
            if !reserved {
                trackpadKeyMonitor = NSEvent.addLocalMonitorForEvents(matching: .keyDown) { [weak self] event in
                    guard let self, self.captureMode != nil else { return event }
                    if !self.setWheelCapture(nil) { NSSound.beep() }
                    return nil
                }
                if trackpadKeyMonitor == nil {
                    setWheelCapture(nil)
                    return false
                }
            }
            if mode == .trackpad && !exclusive && !reserved {
                // macOS attaches trackpad touches to the view under the pointer;
                // this local monitor catches gesture events delivered to vPod
                // even when the pointer has left the vPod window, and owns the
                // wheel while the cursor is shared.
                installSharedGestureMonitor()
                startSharedCursorGuard()
                if trackpadFingerCount > 0 { freezePointerForTrackpad() }
            }
            startCaptureIdleTimer()
            bumpTrackpadOverlay()
            onTrackpadWheelModeChanged?(true)
            markSurfaceDirty()
            return true
        }
        return releaseWheelCapture()
    }

    /// Active pointer capture, if any.
    var captureMode: WheelCapture? {
        trackpadWheelMode ? .trackpad : (mouseLockMode ? .mouse : nil)
    }

    /// Release capture when vPod stops being the active window: macOS delivers
    /// trackpad touches to the active app, and a hidden cursor must never be
    /// left stranded behind another app.
    func handleFocusLoss() {
        guard captureMode != nil, !reservedCaptureActive else { return }
        _ = setWheelCapture(nil)
    }

    /// Remember input into vPod so the idle timer only releases a capture that
    /// has had no trackpad and no mouse input for a while.
    func noteCaptureActivity(now: Date = Date()) {
        guard captureMode != nil else { return }
        lastCaptureActivity = now
    }

    /// Release the capture once the idle window passes with no trackpad input
    /// and no mouse input into vPod. Tests drive this with an explicit clock.
    func checkCaptureIdle(now: Date = Date()) {
        guard captureMode != nil, let last = lastCaptureActivity else { return }
        if now.timeIntervalSince(last) >= captureIdleTimeout { _ = setWheelCapture(nil) }
    }

    private func startCaptureIdleTimer() {
        lastCaptureActivity = Date()
        captureIdleTimer?.invalidate()
        let timer = Timer(timeInterval: 0.5, repeats: true) { [weak self] _ in self?.checkCaptureIdle() }
        timer.tolerance = 0.1
        RunLoop.main.add(timer, forMode: .common)
        captureIdleTimer = timer
        pointerFreezeTimer?.invalidate()
        let freezeTimer = Timer(timeInterval: 0.1, repeats: true) { [weak self] _ in self?.checkPointerFreezeIdle() }
        freezeTimer.tolerance = 0.05
        RunLoop.main.add(freezeTimer, forMode: .common)
        pointerFreezeTimer = freezeTimer
    }

    private func stopCaptureIdleTimer() {
        captureIdleTimer?.invalidate()
        captureIdleTimer = nil
        pointerFreezeTimer?.invalidate()
        pointerFreezeTimer = nil
        lastCaptureActivity = nil
    }

    /// Freeze the pointer while trackpad fingers are moving in shared capture:
    /// the fingers turn the wheel instead of dragging the cursor. Each touch
    /// refreshes the freeze and it lifts after `pointerFreezeIdleTimeout` so
    /// resting fingers never hold the cursor away from the mouse. The cursor
    /// is never hidden here.
    private func freezePointerForTrackpad() {
        guard trackpadWheelMode, !cursorCapturedExclusive, !reservedCaptureActive else { return }
        lastTrackpadTouchTime = CACurrentMediaTime()
        if cursorShield == nil && sharedCursorMonitor == nil {
            startSharedCursorGuard()
        }
        // Never disassociate the cursor globally here: that would freeze an
        // external Bluetooth/USB mouse too. The cursor guard pins the pointer
        // against trackpad motion only; the mouse keeps its cursor.
        pointerFrozenByTrackpad = true
    }

    private func unfreezePointerAfterTrackpad() {
        guard pointerFrozenByTrackpad else { return }
        _ = performPointerAction(.associate(true))
        pointerFrozenByTrackpad = false
    }

    /// Hand the pointer back to the mouse once trackpad fingers have been
    /// still for `pointerFreezeIdleTimeout`. Tests drive this with an explicit
    /// clock.
    func checkPointerFreezeIdle(now: TimeInterval = CACurrentMediaTime()) {
        guard pointerFrozenByTrackpad, !cursorCapturedExclusive else { return }
        if now - lastTrackpadTouchTime >= pointerFreezeIdleTimeout {
            unfreezePointerAfterTrackpad()
        }
    }

    private func performPointerAction(_ action: PointerAction) -> Bool {
        if let hook = pointerActionHook { return hook(action) }
        switch action {
        case .warp(let point):
            return CGWarpMouseCursorPosition(point) == .success
        case .associate(let connected):
            return CGAssociateMouseAndMouseCursorPosition(boolean_t(connected ? 1 : 0)) == .success
        case .hide:
            NSCursor.hide()
            return true
        case .unhide:
            NSCursor.unhide()
            return true
        }
    }

    @discardableResult
    private func releaseWheelCapture() -> Bool {
        cancelTrackpadInput()
        cancelWheelPress()
        directTouchRecognizer?.cancelGesture()
        reservation?.stop()
        reservation = nil
        reservedCaptureActive = false
        stopSharedCursorGuard()
        if cursorCapturedExclusive || pointerFrozenByTrackpad {
            guard performPointerAction(.associate(true)) else {
                NSLog("vPod: unable to release wheel capture; press a key to retry")
                return false
            }
            pointerFrozenByTrackpad = false
        }
        if let monitor = trackpadKeyMonitor { NSEvent.removeMonitor(monitor) }
        trackpadKeyMonitor = nil
        if let monitor = sharedGestureMonitor { NSEvent.removeMonitor(monitor) }
        sharedGestureMonitor = nil
        stopCaptureIdleTimer()
        mouseLockMode = false
        dragTouchAngle = nil
        dragTouchRadius = nil
        highlightedSector = 0
        centerPressed = false
        trackpadOverlayAlpha = 0
        trackpadFadeGen &+= 1
        trackpadWheelMode = false
        if cursorCapturedExclusive {
            if let cursor = trackpadOriginalCursor { _ = performPointerAction(.warp(cursor)) }
            trackpadOriginalCursor = nil
            _ = performPointerAction(.unhide)
            cursorCapturedExclusive = false
        }
        onTrackpadWheelModeChanged?(false)
        markSurfaceDirty()
        return true
    }

    /// Manual toggle (Device menu / Cmd+T): enter Trackpad Wheel Mode now, or
    /// release whichever capture is active.
    @discardableResult
    func setTrackpadWheelMode(_ enabled: Bool) -> Bool {
        if enabled { return setWheelCapture(.trackpad) }
        return captureMode == nil ? true : releaseWheelCapture()
    }

    private func bumpTrackpadOverlay() {
        trackpadOverlayAlpha = 1.0
        trackpadFadeGen &+= 1
        let gen = trackpadFadeGen
        DispatchQueue.main.asyncAfter(deadline: .now() + 3.0) { [weak self] in
            guard let self, self.trackpadFadeGen == gen else { return }
            self.trackpadOverlayAlpha = 0
            self.markSurfaceDirty()
        }
    }

    private struct TrackpadWheelHit {
        let angle: CGFloat
        let radius: CGFloat
        let onCenter: Bool
        let sector: Int
    }

    /// Rectangular Select hit zone (the drawn center button stays a circle).
    /// Area 4 * 31 * 42.5 = 5270 vs the 40 pt circle's 5026 (+4.8%): slightly
    /// taller so a finger aiming Select that lands low presses Select instead
    /// of Play/Pause, and narrower at the sides so sideways drift does not add
    /// accidental Select presses.
    private func isSelectZone(_ q: NSPoint) -> Bool {
        abs(q.x - wheelCenter.x) <= Self.selectHalfWidth &&
            abs(q.y - wheelCenter.y) <= Self.selectHalfHeight
    }

    /// Wheel button under a point in view coordinates.
    private func wheelHit(at q: NSPoint) -> TrackpadWheelHit {
        let dx = q.x - wheelCenter.x
        let dy = q.y - wheelCenter.y
        let d = hypot(dx, dy)
        let a = atan2(dy, dx)
        let onCenter = isSelectZone(q)
        return TrackpadWheelHit(angle: a, radius: d, onCenter: onCenter,
                                sector: onCenter ? 0 : sector(q))
    }

    /// Map the physical trackpad onto the on-screen Click Wheel. The virtual
    /// wheel is centered on the trackpad and fills its short side, so a finger
    /// left of center lands on Previous, top on Menu, right on Next, bottom on
    /// Play/Pause, and the middle on Select.
    private func trackpadWheelHit(for touch: NSTouch) -> TrackpadWheelHit {
        let dev = touch.deviceSize
        let dw = dev.width > 0 ? dev.width : 1.6
        let dh = dev.height > 0 ? dev.height : 1.0
        let p = touch.normalizedPosition
        let u = (p.x - 0.5) * dw
        let v = (p.y - 0.5) * dh
        let halfMin = min(dw, dh) * 0.49
        let scale = wheelRadius / max(halfMin, 0.001)
        return wheelHit(at: NSPoint(x: wheelCenter.x + u * scale, y: wheelCenter.y + v * scale))
    }

    /// Move the captured wheel finger to `hit`: start or turn the capacitive
    /// ring, or lift it over the center button. Shared by Trackpad Wheel Mode
    /// and the Mouse Lock virtual finger. With `keepScrollingThroughCenter`, an
    /// active scroll gesture keeps turning while the finger crosses the center
    /// zone, so a tight circular motion never stops at the Select button.
    private func moveWheelFinger(to hit: TrackpadWheelHit, keepScrollingThroughCenter: Bool = false) {
        let onCenter = hit.onCenter && !(keepScrollingThroughCenter && trackpadRingActive)
        trackpadFingerOnCenter = onCenter
        trackpadFingerSector = onCenter ? 0 : (hit.onCenter ? sector(forAngle: hit.angle) : hit.sector)
        dragTouchAngle = hit.angle
        dragTouchRadius = hit.radius
        if onCenter {
            if trackpadRingActive {
                bridge.wheelTouchUp()
                trackpadRingActive = false
            }
            trackpadLastAngle = hit.angle
            trackpadAccum = 0
            return
        }
        if !trackpadRingActive {
            trackpadRingActive = true
            trackpadVirtualPos = raw96(forAngle: hit.angle)
            bridge.wheelTouchAt(wirePos(forRaw96: trackpadVirtualPos))
            trackpadLastAngle = hit.angle
            trackpadAccum = 0
            return
        }
        guard let last = trackpadLastAngle else {
            trackpadLastAngle = hit.angle
            return
        }
        let delta = normalize(last - hit.angle)
        if abs(delta) < .pi / 2 {
            trackpadAccum += delta * 180 / .pi
        }
        let stepDeg: CGFloat = 3.75
        var emitted = 0
        while abs(trackpadAccum) >= stepDeg && emitted < 24 {
            let dir: Int = trackpadAccum > 0 ? 1 : -1
            trackpadAccum -= CGFloat(dir) * stepDeg
            trackpadVirtualPos = ((trackpadVirtualPos + dir) % 96 + 96) % 96
            bridge.wheelTouchAt(wirePos(forRaw96: trackpadVirtualPos))
            trackpadTouchMoved = true
            emitted += 1
        }
        trackpadLastAngle = hit.angle
    }

    /// Count non-resting indirect fingers so a click can be told apart from a
    /// mouse click even before Trackpad Wheel Mode is entered.
    private func trackIndirectFingers(_ frame: IndirectTouches) {
        trackpadFingerCount = frame.touching.filter { $0.type == .indirect && !$0.isResting }.count
    }

    private func indirectTouches(from event: NSEvent) -> IndirectTouches {
        IndirectTouches(
            touching: Array(event.touches(matching: .touching, in: self)),
            began: Array(event.touches(matching: .began, in: self)),
            moved: Array(event.touches(matching: .moved, in: self)),
            ended: Array(event.touches(matching: .ended, in: self)),
            cancelled: Array(event.touches(matching: .cancelled, in: self)))
    }

    /// Freeze the pointer while fingers are down in shared capture, and
    /// re-associate it as soon as the trackpad is let go. The reserved tap
    /// already swallows the trackpad's pointer events, so it never freezes.
    private func updateTrackpadPointerFreeze(_ frame: IndirectTouches) {
        guard trackpadWheelMode, !cursorCapturedExclusive, !reservedCaptureActive else { return }
        if frame.touching.contains(where: { !$0.isResting }) {
            freezePointerForTrackpad()
        } else {
            unfreezePointerAfterTrackpad()
        }
    }

    /// Feed a trackpad gesture event into the wheel while the cursor is shared.
    /// The local `.gesture` monitor (or the reservation tap in the background)
    /// calls this for every gesture event routed to vPod. Returns true when
    /// the event was swallowed.
    @discardableResult
    func handleSharedGestureEvent(_ event: NSEvent) -> Bool {
        guard trackpadWheelMode, !cursorCapturedExclusive else { return false }
        let all = event.touches(matching: .any, in: nil).filter { $0.type == .indirect }
        guard !all.isEmpty else { return false }
        let frame = IndirectTouches(all: Array(all))
        trackIndirectFingers(frame)
        reservation?.fingersDown = !frame.touching.isEmpty
        noteCaptureActivity()
        updateTrackpadPointerFreeze(frame)
        if !frame.cancelled.isEmpty {
            handleTouchesCancelled(frame)
        } else {
            if !frame.began.isEmpty { handleTouchesBegan(frame) }
            if !frame.moved.isEmpty { handleTouchesMoved(frame) }
            if !frame.ended.isEmpty { handleTouchesEnded(frame) }
            pruneVanishedTrackpadFingers(frame.touching)
        }
        bumpTrackpadOverlay()
        markWheelDirty()
        return true
    }

    /// Trackpad click and drag events forwarded from the reservation tap while
    /// another app is focused. Mirrors the view's trackpad press branches.
    func handleReservedTrackpadMouse(_ event: NSEvent) {
        guard trackpadWheelMode, reservedCaptureActive else { return }
        noteCaptureActivity()
        switch event.type {
        case .leftMouseDown:
            trackpadClickDown()
        case .rightMouseDown:
            trackpadRightClickDown()
        case .leftMouseUp, .rightMouseUp:
            trackpadClickUp()
        default:
            break
        }
    }

    /// Esc pressed while the trackpad is reserved (other apps keep the keys).
    func handleReservedEscape() {
        guard reservedCaptureActive else { return }
        _ = setWheelCapture(nil)
    }

    /// The latched ring finger: keeps turning the capacitive ring even when it
    /// drifts into the Select zone, until it lifts. Emits wheel positions only
    /// while the guest's piezo clicker is on; with it off the finger stays
    /// latched and silent, and scrolling resumes on the next move once it is on.
    private func moveRingFinger(to hit: TrackpadWheelHit) {
        dragTouchAngle = hit.angle
        dragTouchRadius = hit.radius
        if !bridge.piezoClickerOn {
            if trackpadRingActive {
                bridge.wheelTouchUp()
                trackpadRingActive = false
            }
            trackpadLastAngle = hit.angle
            trackpadAccum = 0
            return
        }
        let sector = hit.onCenter ? sector(forAngle: hit.angle) : hit.sector
        if sector != trackpadRingSector {
            trackpadRingSector = sector
            if trackpadClickActive { syncTrackpadClickButtons() }
        }
        if !trackpadRingActive {
            trackpadRingActive = true
            trackpadVirtualPos = raw96(forAngle: hit.angle)
            bridge.wheelTouchAt(wirePos(forRaw96: trackpadVirtualPos))
            trackpadLastAngle = hit.angle
            trackpadAccum = 0
            return
        }
        guard let last = trackpadLastAngle else {
            trackpadLastAngle = hit.angle
            return
        }
        let delta = normalize(last - hit.angle)
        if abs(delta) < .pi / 2 {
            trackpadAccum += delta * 180 / .pi
        }
        let stepDeg: CGFloat = 3.75
        var emitted = 0
        while abs(trackpadAccum) >= stepDeg && emitted < 24 {
            let dir: Int = trackpadAccum > 0 ? 1 : -1
            trackpadAccum -= CGFloat(dir) * stepDeg
            trackpadVirtualPos = ((trackpadVirtualPos + dir) % 96 + 96) % 96
            bridge.wheelTouchAt(wirePos(forRaw96: trackpadVirtualPos))
            trackpadTouchMoved = true
            emitted += 1
        }
        trackpadLastAngle = hit.angle
    }

    /// A lone finger that landed on Select (button role) and then slid out to
    /// the ring becomes the ring finger, so it scrolls and stays latched.
    private func promoteToRing(_ identity: AnyHashable, hit: TrackpadWheelHit) {
        trackpadRoles[identity] = .ring
        trackpadRingFinger = identity
        trackpadRingSector = hit.sector
        trackpadLastAngle = hit.angle
        trackpadAccum = 0
        dragTouchAngle = hit.angle
        dragTouchRadius = hit.radius
        if bridge.piezoClickerOn && !trackpadRingActive {
            trackpadVirtualPos = raw96(forAngle: hit.angle)
            bridge.wheelTouchAt(wirePos(forRaw96: trackpadVirtualPos))
            trackpadRingActive = true
        }
        if trackpadClickActive { syncTrackpadClickButtons() }
    }

    /// One finger lifted or cancelled. A quick tap with no movement on Select
    /// (no ring finger down, no click held) still sends Select; held buttons
    /// for this finger are released while buttons other fingers still press
    /// stay held.
    private func trackpadFingerUp(_ identity: AnyHashable, cancelled: Bool) {
        guard let role = trackpadRoles[identity] else { return }
        let hit = trackpadFingerHits[identity]
        let wasPrimary = trackpadTouchID == identity
        let wasRing = trackpadRingFinger == identity
        let tap = !cancelled && wasPrimary && role == .button && !trackpadTouchMoved &&
            CACurrentMediaTime() - trackpadTouchStart < 0.30 &&
            (hit?.onCenter ?? false) && trackpadRingFinger == nil
        trackpadRoles[identity] = nil
        trackpadFingerHits[identity] = nil
        trackpadOrder.removeAll { $0 == identity }
        if wasRing {
            trackpadRingFinger = nil
            trackpadRingSector = 0
            if trackpadRingActive {
                bridge.wheelTouchUp()
                trackpadRingActive = false
            }
            trackpadLastAngle = nil
            trackpadAccum = 0
        }
        if wasPrimary {
            trackpadTouchID = trackpadOrder.first
            trackpadTouchStart = 0 // a finger that was already down is not a tap
        }
        syncTrackpadClickButtons()
        if trackpadOrder.isEmpty {
            trackpadClickUp()
            trackpadTouchMoved = false
            trackpadFingerOnCenter = false
            trackpadFingerSector = 0
            dragTouchAngle = nil
            dragTouchRadius = nil
        }
        if cancelled { cancelWheelPress() }
        if tap {
            bridge.press("\n", releaseDelay: 0.055)
        }
        syncTrackpadHighlight()
        markSurfaceDirty()
    }

    /// Install the reservation event tap. Returns false when macOS refuses it.
    private func startReservedCapture(_ r: TrackpadReservation) -> Bool {
        r.onGesture = { [weak self] event in _ = self?.handleSharedGestureEvent(event) }
        r.onTrackpadMouse = { [weak self] event in self?.handleReservedTrackpadMouse(event) }
        r.onEscape = { [weak self] in self?.handleReservedEscape() }
        guard r.start() else { return false }
        reservation = r
        reservedCaptureActive = true
        return true
    }

    private func trackpadIdentity(_ t: NSTouch) -> AnyHashable? {
        t.identity as? AnyHashable
    }

    /// Every new finger becomes a role: the first finger of a gesture that
    /// lands on the ring is the ring finger (latched until it lifts); every
    /// other finger is a button finger that presses the button under it while
    /// a click is held. A finger landing while a click is already held adds
    /// its button to the chord.
    private func handleTouchesBegan(_ frame: IndirectTouches) {
        let candidates = frame.began.isEmpty ? frame.touching : frame.began + frame.touching
        for t in candidates {
            guard let identity = trackpadIdentity(t), trackpadRoles[identity] == nil else { continue }
            let hit = trackpadWheelHit(for: t)
            trackpadFingerHits[identity] = hit
            trackpadOrder.append(identity)
            if trackpadOrder.count == 1, frame.touching.count <= 1,
               !hit.onCenter, trackpadRingFinger == nil {
                trackpadRoles[identity] = .ring
                trackpadRingFinger = identity
                trackpadRingSector = hit.sector
                trackpadTouchID = identity
                trackpadTouchStart = CACurrentMediaTime()
                trackpadTouchMoved = false
                trackpadLastAngle = hit.angle
                trackpadAccum = 0
                dragTouchAngle = hit.angle
                dragTouchRadius = hit.radius
                if bridge.piezoClickerOn && !trackpadRingActive {
                    trackpadVirtualPos = raw96(forAngle: hit.angle)
                    bridge.wheelTouchAt(wirePos(forRaw96: trackpadVirtualPos))
                    trackpadRingActive = true
                }
            } else {
                trackpadRoles[identity] = .button
                if trackpadTouchID == nil {
                    trackpadTouchID = identity
                    trackpadTouchStart = CACurrentMediaTime()
                    trackpadTouchMoved = false
                }
                trackpadFingerOnCenter = hit.onCenter
                trackpadFingerSector = hit.onCenter ? 0 : hit.sector
            }
        }
        if trackpadTouchID == nil, let first = trackpadOrder.first {
            trackpadTouchID = first
            trackpadTouchStart = 0
        }
        if trackpadClickActive { syncTrackpadClickButtons() }
        bumpTrackpadOverlay()
        markWheelDirty()
    }

    private func handleTouchesMoved(_ frame: IndirectTouches) {
        var changed = false
        for t in frame.moved {
            guard let identity = trackpadIdentity(t), let role = trackpadRoles[identity] else { continue }
            let hit = trackpadWheelHit(for: t)
            trackpadFingerHits[identity] = hit
            if identity == trackpadRingFinger {
                moveRingFinger(to: hit)
            } else {
                trackpadFingerOnCenter = hit.onCenter
                trackpadFingerSector = hit.onCenter ? 0 : hit.sector
                if role == .button, !hit.onCenter, trackpadOrder.count == 1,
                   trackpadRingFinger == nil {
                    promoteToRing(identity, hit: hit)
                } else if trackpadClickActive {
                    syncTrackpadClickButtons()
                }
            }
            changed = true
        }
        if changed {
            bumpTrackpadOverlay()
            markWheelDirty()
        }
    }

    private func handleTouchesEnded(_ frame: IndirectTouches) {
        for t in frame.ended {
            guard let identity = trackpadIdentity(t) else { continue }
            trackpadFingerHits[identity] = trackpadWheelHit(for: t)
            trackpadFingerUp(identity, cancelled: false)
        }
    }

    /// A complete touch frame (the background reservation tap carries every
    /// finger) lets a finger that vanished without an ended event let go.
    private func pruneVanishedTrackpadFingers(_ touching: [NSTouch]) {
        for identity in trackpadOrder where !touching.contains(where: { trackpadIdentity($0) == identity }) {
            trackpadFingerUp(identity, cancelled: false)
        }
    }

    private func handleTouchesCancelled(_ frame: IndirectTouches) {
        cancelTrackpadInput()
        cancelWheelPress()
    }

    override func touchesBegan(with event: NSEvent) {
        let frame = indirectTouches(from: event)
        trackIndirectFingers(frame)
        guard trackpadWheelMode else { super.touchesBegan(with: event); return }
        noteCaptureActivity()
        updateTrackpadPointerFreeze(frame)
        handleTouchesBegan(frame)
    }

    override func touchesMoved(with event: NSEvent) {
        let frame = indirectTouches(from: event)
        trackIndirectFingers(frame)
        guard trackpadWheelMode else { super.touchesMoved(with: event); return }
        noteCaptureActivity()
        updateTrackpadPointerFreeze(frame)
        handleTouchesMoved(frame)
    }

    override func touchesEnded(with event: NSEvent) {
        let frame = indirectTouches(from: event)
        trackIndirectFingers(frame)
        if trackpadWheelMode {
            noteCaptureActivity()
            updateTrackpadPointerFreeze(frame)
            handleTouchesEnded(frame)
        }
        else { super.touchesEnded(with: event) }
    }

    override func touchesCancelled(with event: NSEvent) {
        let frame = indirectTouches(from: event)
        trackIndirectFingers(frame)
        if trackpadWheelMode {
            updateTrackpadPointerFreeze(frame)
            handleTouchesCancelled(frame)
        }
        else { super.touchesCancelled(with: event) }
    }

    override func scrollWheel(with event: NSEvent) {
        // Touches already drive the wheel in exclusive mode; drop AppKit's
        // emulated scroll copies of a direct touch.
        guard !directTouchActive else { return }
        if trackpadWheelMode {
            noteCaptureActivity()
            // Trackpad two-finger scrolls belong to the wheel gesture stream;
            // a mouse wheel still scrolls while the trackpad is captured.
            if hidesCursorForTrackpadCapture || trackpadFingerCount > 0 { return }
            // Guest Clicker off: no trackpad capacitive scrolling input at all.
            if !bridge.piezoClickerOn && event.hasPreciseScrollingDeltas { return }
        }
        let delta = abs(event.scrollingDeltaY) >= abs(event.scrollingDeltaX)
            ? event.scrollingDeltaY
            : event.scrollingDeltaX
        scrollAccum += delta
        let step: CGFloat = 9
        var steps = 0
        while abs(scrollAccum) >= step {
            let down = scrollAccum < 0
            steps += down ? 1 : -1
            scrollAccum -= (down ? -1 : 1) * step
        }
        if steps != 0 { bridge.wheelPulse(down: steps > 0, count: abs(steps)) }
    }

    override func keyDown(with event: NSEvent) {
        if captureMode != nil {
            setWheelCapture(nil)
            return
        }
        if event.modifierFlags.contains(.option),
           event.charactersIgnoringModifiers?.lowercased() == "h" {
            toggleHoldSwitch()
            return
        }
        if event.modifierFlags.contains(.command) {
            super.keyDown(with: event)
            return
        }
        // Suppress auto-repeat for wheel/button keys so one press is one step.
        if event.isARepeat { return }
        switch event.keyCode {
        case 13, 126: bridge.wheelPulse(down: false, count: 1) // W / Up: wheel up
        case 1, 125: bridge.wheelPulse(down: true, count: 1)   // S / Down: wheel down
        case 0, 123: bridge.press("B", releaseDelay: 0.085) // A / Left: previous
        case 2, 124: bridge.press("F", releaseDelay: 0.085) // D / Right: next
        case 36, 76: bridge.press("\n", releaseDelay: 0.06) // Enter / Return: Select
        case 49: bridge.press("P", releaseDelay: 0.085)    // Space: Play/Pause
        case 51, 53, 117: bridge.press("M", releaseDelay: 0.085) // Backspace / Esc: Menu/Back
        default:
            if let s = event.charactersIgnoringModifiers?.lowercased() {
                switch s {
                case "w": bridge.wheelPulse(down: false, count: 1)
                case "s": bridge.wheelPulse(down: true, count: 1)
                case "a": bridge.press("B", releaseDelay: 0.085)
                case "d": bridge.press("F", releaseDelay: 0.085)
                case "\r", "\n": bridge.press("\n", releaseDelay: 0.06)
                case "\u{7f}": bridge.press("M", releaseDelay: 0.085)
                default: super.keyDown(with: event)
                }
            } else {
                super.keyDown(with: event)
            }
        }
    }

    /// Render the iPod Classic Liquid Glass shell, crisp display bezel, and Click Wheel.
    fileprivate func drawHardware(in ctx: CGContext) {
        let isDark = isDarkAppearance

        // Recessed Obsidian Display Bezel (concentric radii: 11 pt outer, 4 pt
        // inner) — a drawn hardware element around the display only; the
        // window material around it stays untouched.
        let bezelRect = screenRect.insetBy(dx: -7, dy: -7)
        let bezelPath = CGPath(roundedRect: bezelRect, cornerWidth: 11, cornerHeight: 11, transform: nil)
        let lcdClip = CGPath(roundedRect: screenRect, cornerWidth: 4, cornerHeight: 4, transform: nil)
        ctx.saveGState()
        ctx.addPath(bezelPath)
        ctx.addPath(lcdClip)
        ctx.setFillColor(NSColor(calibratedWhite: 0.07, alpha: 1.0).cgColor)
        ctx.fillPath(using: .evenOdd)
        ctx.addPath(bezelPath)
        ctx.setStrokeColor(NSColor(white: isDark ? 1.0 : 0.0, alpha: isDark ? 0.12 : 0.28).cgColor)
        ctx.setLineWidth(1.0)
        ctx.strokePath()
        ctx.restoreGState()

        // 320x240 Pixel-Exact LCD Panel placeholder (hidden while panelView shows live frames).
        ctx.saveGState()
        ctx.addPath(lcdClip)
        ctx.clip()

        if panelImage != nil && !bridge.isPoweredOff && !bridge.isDriveMounted {
            // panelView draws the LCD picture below this overlay. Keep only a
            // faint cover-glass sheen here so the panel layer is never occluded.
            let lens = CGGradient(colorsSpace: CGColorSpaceCreateDeviceRGB(),
                                  colors: [NSColor(white: 1, alpha: 0.055).cgColor,
                                           NSColor(white: 1, alpha: 0.0).cgColor] as CFArray,
                                  locations: [0.0, 1.0])!
            ctx.drawLinearGradient(lens,
                                   start: CGPoint(x: screenRect.minX, y: screenRect.maxY),
                                   end: CGPoint(x: screenRect.midX + 40, y: screenRect.midY - 20),
                                   options: [])
        } else {
            ctx.setFillColor(NSColor.black.cgColor)
            ctx.fill(screenRect)
            drawScreenStateMessage(in: ctx)
        }
        ctx.restoreGState()

        // Tactile Click Wheel: an input surface on the window material, not a
        // painted ring. Only hairline rims, glyphs and press tints are drawn;
        // the material shows through everywhere else.
        let outerRect = wheelRect
        let centerRect = NSRect(x: wheelCenter.x - centerRadius, y: wheelCenter.y - centerRadius,
                                width: centerRadius * 2, height: centerRadius * 2)
        let annulusPath = CGMutablePath()
        annulusPath.addEllipse(in: outerRect)
        annulusPath.addEllipse(in: centerRect)

        // Active sector press tint (clipped strictly to the outer ring annulus).
        var tintedSectors = Set(trackpadPressed.keys)
        if highlightedSector != 0 { tintedSectors.insert(highlightedSector) }
        for tinted in tintedSectors.sorted() where tinted != 0 {
            let angles: (CGFloat, CGFloat)
            switch tinted {
            case 1: angles = (45, 135)
            case 2: angles = (-45, 45)
            case 3: angles = (-135, -45)
            default: angles = (135, 225)
            }
            ctx.saveGState()
            ctx.addPath(annulusPath)
            ctx.clip(using: .evenOdd)
            ctx.move(to: wheelCenter)
            ctx.addArc(center: wheelCenter, radius: wheelRadius,
                       startAngle: angles.0 * .pi / 180,
                       endAngle: angles.1 * .pi / 180, clockwise: false)
            ctx.closePath()
            ctx.setFillColor(NSColor.controlAccentColor.withAlphaComponent(isDark ? 0.26 : 0.16).cgColor)
            ctx.fillPath()
            ctx.restoreGState()
        }

        // Subtle translucent ~3 s floating virtual scrollwheel cue while captured.
        if captureMode != nil && trackpadOverlayAlpha > 0.01 {
            let cueR: CGFloat = wheelRadius + 7
            let cueRect = NSRect(x: wheelCenter.x - cueR, y: wheelCenter.y - cueR,
                                 width: cueR * 2, height: cueR * 2)
            ctx.saveGState()
            ctx.setStrokeColor(NSColor.controlAccentColor.withAlphaComponent(0.28 * trackpadOverlayAlpha).cgColor)
            ctx.setLineWidth(1.25)
            ctx.strokeEllipse(in: cueRect)
            ctx.restoreGState()
        }

        // Subtle low-alpha hairline touch indicator offset along the wheel track.
        if let a = dragTouchAngle {
            let trackR = dragTouchRadius ?? 82
            let pt = NSPoint(x: wheelCenter.x + cos(a) * trackR, y: wheelCenter.y + sin(a) * trackR)
            ctx.saveGState()
            ctx.setStrokeColor(NSColor.controlAccentColor.withAlphaComponent(0.45).cgColor)
            ctx.setLineWidth(1.2)
            ctx.strokeEllipse(in: NSRect(x: pt.x - 8, y: pt.y - 8, width: 16, height: 16))
            ctx.setFillColor(NSColor.controlAccentColor.withAlphaComponent(0.22).cgColor)
            ctx.fillEllipse(in: NSRect(x: pt.x - 5, y: pt.y - 5, width: 10, height: 10))
            ctx.restoreGState()
        }

        ctx.addEllipse(in: outerRect)
        ctx.setStrokeColor(NSColor(white: isDark ? 0.34 : 0.62, alpha: 0.72).cgColor)
        ctx.setLineWidth(1.0)
        ctx.strokePath()

        // Center Select Button: completely transparent normally so the
        // window material behind shows through. Only the rim marks it; a
        // tinted fill gives click feedback while pressed.
        if centerPressed {
            ctx.saveGState()
            ctx.addEllipse(in: centerRect)
            ctx.clip()
            ctx.setFillColor(NSColor.controlAccentColor.withAlphaComponent(isDark ? 0.30 : 0.18).cgColor)
            ctx.fill(centerRect)
            ctx.restoreGState()
        }

        ctx.addEllipse(in: centerRect)
        ctx.setStrokeColor(centerPressed
            ? NSColor.controlAccentColor.withAlphaComponent(isDark ? 0.85 : 0.65).cgColor
            : NSColor(white: isDark ? 0.62 : 0.58, alpha: isDark ? 0.55 : 0.62).cgColor)
        ctx.setLineWidth(1.0)
        ctx.strokePath()
        ctx.saveGState()
        ctx.addEllipse(in: centerRect.insetBy(dx: 1.5, dy: 1.5))
        ctx.setStrokeColor(NSColor(white: 1.0, alpha: isDark ? 0.18 : 0.55).cgColor)
        ctx.setLineWidth(0.8)
        ctx.strokePath()
        ctx.restoreGState()

        // Wheel Legends: optically centered MENU, Next, Prev, Play/Pause.
        let glyphColor = isDark
            ? NSColor(calibratedWhite: 0.93, alpha: 0.96)
            : NSColor(calibratedWhite: 0.24, alpha: 0.96)
        drawWheelGlyphs(in: ctx, color: glyphColor)
    }

    private func drawScreenStateMessage(in ctx: CGContext) {
        let pStyle = NSMutableParagraphStyle()
        pStyle.alignment = .center

        let headline: String
        let subline: String
        if bridge.isDriveMounted {
            headline = "vPod Drive Mounted in Finder"
            subline = "Drag songs, videos, or photos into /Volumes/VPOD.\nClick here or use the Drive button to unmount & resume."
        } else if bridge.isPoweredOff {
            headline = "Powered Off"
            subline = "Click the center button or screen to power on."
        } else if !bridge.isRunning && bridge.restartNoticeState == .restarting {
            headline = "Restarting iPod…"
            subline = "vPod comes back on its own — your music and settings are kept."
        } else {
            headline = statusText
            subline = "\(bridge.activeSystem.displayName) · \(bridge.emulationMode.displayName) mode"
        }

        let titleAttrs: [NSAttributedString.Key: Any] = [
            .font: NSFont.systemFont(ofSize: 13.5, weight: .semibold),
            .foregroundColor: NSColor(calibratedWhite: 0.88, alpha: 1.0),
            .paragraphStyle: pStyle,
        ]
        let subAttrs: [NSAttributedString.Key: Any] = [
            .font: NSFont.systemFont(ofSize: 11, weight: .regular),
            .foregroundColor: NSColor(calibratedWhite: 0.56, alpha: 1.0),
            .paragraphStyle: pStyle,
        ]
        NSAttributedString(string: headline, attributes: titleAttrs)
            .draw(in: NSRect(x: screenRect.minX + 18, y: screenRect.midY + 4, width: screenRect.width - 36, height: 22))
        NSAttributedString(string: subline, attributes: subAttrs)
            .draw(in: NSRect(x: screenRect.minX + 22, y: screenRect.midY - 34, width: screenRect.width - 44, height: 34))
    }

    private func drawWheelGlyphs(in ctx: CGContext, color: NSColor) {
        let menuAttrs: [NSAttributedString.Key: Any] = [
            .font: NSFont.systemFont(ofSize: 13.5, weight: .semibold),
            .foregroundColor: color,
            .kern: 1.1,
        ]
        let menuStr = NSAttributedString(string: "MENU", attributes: menuAttrs)
        let ms = menuStr.size()
        menuStr.draw(at: NSPoint(x: wheelCenter.x - ms.width / 2, y: wheelCenter.y + 79 - ms.height / 2))

        ctx.setFillColor(color.cgColor)

        // Play / Pause at bottom (optically centered).
        let py = wheelCenter.y - 80
        let tri = CGMutablePath()
        tri.move(to: CGPoint(x: wheelCenter.x - 10, y: py - 5.5))
        tri.addLine(to: CGPoint(x: wheelCenter.x - 10, y: py + 5.5))
        tri.addLine(to: CGPoint(x: wheelCenter.x - 1, y: py))
        tri.closeSubpath()
        ctx.addPath(tri)
        ctx.fillPath()
        ctx.fill(CGRect(x: wheelCenter.x + 3, y: py - 5.5, width: 2.8, height: 11))
        ctx.fill(CGRect(x: wheelCenter.x + 8, y: py - 5.5, width: 2.8, height: 11))

        // Next (two forward triangles + vertical bar) on right.
        let rx = wheelCenter.x + 80
        for off in [-8.0, -0.5] {
            let t = CGMutablePath()
            t.move(to: CGPoint(x: rx + off, y: wheelCenter.y - 5.5))
            t.addLine(to: CGPoint(x: rx + off, y: wheelCenter.y + 5.5))
            t.addLine(to: CGPoint(x: rx + off + 7.5, y: wheelCenter.y))
            t.closeSubpath()
            ctx.addPath(t)
            ctx.fillPath()
        }
        ctx.fill(CGRect(x: rx + 7.5, y: wheelCenter.y - 5.5, width: 2.4, height: 11))

        // Previous (vertical bar + two backward triangles) on left.
        let lx = wheelCenter.x - 80
        ctx.fill(CGRect(x: lx - 9.5, y: wheelCenter.y - 5.5, width: 2.4, height: 11))
        for off in [0.5, 8.0] {
            let t = CGMutablePath()
            t.move(to: CGPoint(x: lx + off, y: wheelCenter.y - 5.5))
            t.addLine(to: CGPoint(x: lx + off, y: wheelCenter.y + 5.5))
            t.addLine(to: CGPoint(x: lx + off - 7.5, y: wheelCenter.y))
            t.closeSubpath()
            ctx.addPath(t)
            ctx.fillPath()
        }
    }
}

/// Transparent overlay view drawn atop the NSVisualEffectView so CoreGraphics
/// renders crisp hardware details directly over macOS vibrancy.
private final class HardwareSurfaceOverlay: NSView {
    weak var owner: IPodHardwareView?
    init(owner: IPodHardwareView) {
        self.owner = owner
        super.init(frame: .zero)
    }
    required init?(coder: NSCoder) { fatalError() }
    override func hitTest(_ point: NSPoint) -> NSView? { nil }
    override func draw(_ dirtyRect: NSRect) {
        guard let ctx = NSGraphicsContext.current?.cgContext else { return }
        owner?.drawHardware(in: ctx)
    }
}
