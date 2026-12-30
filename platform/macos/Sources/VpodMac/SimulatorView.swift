// SimulatorView.swift: Borderless Apple Simulator-style iPod Classic shell
// with macOS Liquid Glass (NSVisualEffectView behindWindow vibrancy), floating
// top simulator control capsule, pixel-exact 320x240 display, and tactile
// Click Wheel supporting circular drag, trackpad scroll, and keyboard input.

import Cocoa
import CoreGraphics
import QuartzCore

let simPadX: CGFloat = 24
let simPadBottom: CGFloat = 26
let simPadTop: CGFloat = 14
let topBarH: CGFloat = 38
let barChassisGap: CGFloat = 12
let chassisW: CGFloat = 388
let chassisH: CGFloat = 626
let windowW: CGFloat = chassisW + simPadX * 2
let windowH: CGFloat = simPadTop + topBarH + barChassisGap + chassisH + simPadBottom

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

/// Top floating Liquid Glass Simulator bar (vibrancy capsule above the iPod).
final class SimulatorTopBar: NSView {
    private let effectView = NSVisualEffectView()
    let closeBtn: TrafficLightButton
    let minBtn: TrafficLightButton
    let holdControl = HoldSwitchControl(frame: NSRect(x: 57, y: 6, width: 70, height: 26))
    let systemBtn = NSButton()
    let audioBtn = NSButton()
    let driveBtn = NSButton()
    let settingsBtn = NSButton()

    private var dragOrigin: NSPoint?

    init(frame: NSRect, target: AnyObject,
         closeAction: Selector, minAction: Selector,
         systemAction: Selector, audioAction: Selector,
         driveAction: Selector, settingsAction: Selector) {
        closeBtn = TrafficLightButton(kind: .close, target: target, action: closeAction)
        minBtn = TrafficLightButton(kind: .minimize, target: target, action: minAction)
        super.init(frame: frame)
        wantsLayer = true
        layer?.cornerRadius = topBarH / 2
        layer?.masksToBounds = false

        effectView.frame = bounds
        effectView.autoresizingMask = [.width, .height]
        effectView.material = .hudWindow
        effectView.blendingMode = .behindWindow
        effectView.state = .active
        effectView.wantsLayer = true
        effectView.layer?.cornerRadius = topBarH / 2
        effectView.layer?.masksToBounds = true
        effectView.layer?.borderWidth = 0.85
        effectView.layer?.borderColor = NSColor(white: 1.0, alpha: 0.24).cgColor
        addSubview(effectView)

        // Subtle elevation shadow for the floating glass bar.
        let shadow = NSShadow()
        shadow.shadowOffset = NSSize(width: 0, height: -6)
        shadow.shadowBlurRadius = 16
        shadow.shadowColor = NSColor(white: 0, alpha: 0.28)
        self.shadow = shadow

        closeBtn.frame = NSRect(x: 13, y: (topBarH - 16) / 2, width: 16, height: 16)
        minBtn.frame = NSRect(x: 34, y: (topBarH - 16) / 2, width: 16, height: 16)
        effectView.addSubview(closeBtn)
        effectView.addSubview(minBtn)
        holdControl.frame = NSRect(x: 57, y: (topBarH - 26) / 2, width: 70, height: 26)
        effectView.addSubview(holdControl)

        // Center clickable firmware selector pill.
        systemBtn.target = target
        systemBtn.action = systemAction
        systemBtn.isBordered = false
        systemBtn.wantsLayer = true
        systemBtn.layer?.cornerRadius = 11
        systemBtn.layer?.backgroundColor = NSColor(white: 1.0, alpha: 0.09).cgColor
        systemBtn.font = NSFont.systemFont(ofSize: 12, weight: .semibold)
        systemBtn.contentTintColor = NSColor.labelColor
        systemBtn.imagePosition = .imageTrailing
        systemBtn.image = NSImage(systemSymbolName: "chevron.down", accessibilityDescription: nil)?
            .withSymbolConfiguration(NSImage.SymbolConfiguration(pointSize: 9, weight: .semibold))
        systemBtn.frame = NSRect(x: 130, y: 7, width: 146, height: 24)
        systemBtn.toolTip = "Switch Guest Firmware & Updates"
        effectView.addSubview(systemBtn)

        configureIconButton(audioBtn, symbol: "speaker.wave.2", x: bounds.width - 96,
                            target: target, action: audioAction, tip: "Audio & Quiet Volume")
        configureIconButton(driveBtn, symbol: "externaldrive", x: bounds.width - 66,
                            target: target, action: driveAction, tip: "Virtual Drive & Folder Sync")
        configureIconButton(settingsBtn, symbol: "slider.horizontal.3", x: bounds.width - 36,
                            target: target, action: settingsAction, tip: "Shell Finish & Developer Menu")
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
        audioBtn.contentTintColor = NSColor.labelColor.withAlphaComponent(0.88)
        driveBtn.contentTintColor = NSColor.labelColor.withAlphaComponent(0.88)
        settingsBtn.contentTintColor = NSColor.labelColor.withAlphaComponent(0.88)
    }

    func update(system: GuestSystem, mode: EmulationMode, muted: Bool, playing: Bool, mounted: Bool, holdOn: Bool) {
        holdControl.isOn = holdOn
        let modeSuffix = (mode == .accurate) ? " · Acc" : ""
        let brandPrefix = isStoreBuild ? "vPod · " : ""
        systemBtn.title = " \(brandPrefix)\(system.shortName)\(modeSuffix) "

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

/// Interactive hardware body of the iPod Classic Simulator (chassis + screen + Click Wheel).
final class IPodHardwareView: NSView {
    let bridge: RunnerBridge
    private let vibrancyView = NSVisualEffectView()
    private var glassBodyView: NSView?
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
    var statusText: String = "Booting RepriseOS…"
    var backlightLevel: Int = 32
    var finish: ShellFinish = .liquidSilver {
        didSet {
            guard finish != oldValue else { return }
            updateVibrancyMaterial()
            animateFinishTransition()
            needsDisplay = true
        }
    }

    /// The chassis material follows the macOS appearance, not the finish name,
    /// so a dark finish turns light in Light Mode and a silver finish darkens in
    /// Dark Mode, matching the other native window materials.
    private var isDarkAppearance: Bool {
        effectiveAppearance.bestMatch(from: [.aqua, .darkAqua]) == .darkAqua
    }

    private let chassisCorner: CGFloat = 46
    private let screenRect: NSRect
    private let wheelCenter: NSPoint
    private let wheelRadius: CGFloat = 112
    private let centerRadius: CGFloat = 40

    private var dragLastAngle: CGFloat?
    private var dragAccum: CGFloat = 0
    private var dragMoved = false
    private var dragStartSector = 0
    private var dragVirtualPos = 0
    private var highlightedSector = 0
    private var centerPressed = false
    private var dragTouchAngle: CGFloat?
    private var scrollAccum: CGFloat = 0
    private var windowDragOrigin: NSPoint?

    private(set) var trackpadWheelMode = false
    private var trackpadKeyMonitor: Any?
    private var trackpadOriginalCursor: CGPoint?
    private var trackpadTouchID: AnyHashable?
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
    private var trackpadClickOnCenter = false
    private var trackpadClickSector = 0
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

        // Real macOS Liquid Glass vibrancy layer masked to the exact iPod Classic silhouette.
        vibrancyView.frame = bounds
        vibrancyView.autoresizingMask = [.width, .height]
        vibrancyView.blendingMode = .behindWindow
        vibrancyView.state = .active
        vibrancyView.wantsLayer = true
        vibrancyView.layer?.cornerRadius = chassisCorner
        vibrancyView.layer?.cornerCurve = .continuous
        vibrancyView.layer?.masksToBounds = true
        addSubview(vibrancyView)

        // The click wheel and center Select button have no backing fill of
        // their own: the chassis Liquid Glass shows straight through them, and
        // the overlay draws only rims, glyphs and press tints.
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

        // Grounded ambient elevation shadow beneath the floating iPod chassis.
        let shadow = NSShadow()
        shadow.shadowOffset = NSSize(width: 0, height: -14)
        shadow.shadowBlurRadius = 26
        shadow.shadowColor = NSColor(white: 0, alpha: 0.36)
        self.shadow = shadow

        // Trackpad Wheel Mode takes indirect touches exclusively: the pointer
        // is disassociated and hidden while a finger drives the wheel ring.
        acceptsTouchEvents = true
        allowedTouchTypes = [.indirect]
        wantsRestingTouches = true

        updateVibrancyMaterial()
    }

    required init?(coder: NSCoder) { fatalError() }

    private var wheelRect: NSRect {
        NSRect(x: wheelCenter.x - wheelRadius, y: wheelCenter.y - wheelRadius,
               width: wheelRadius * 2, height: wheelRadius * 2)
    }

    private func updateVibrancyMaterial() {
        glassBodyView?.removeFromSuperview()
        glassBodyView = nil
        let dark = (finish == .liquidBlack) || isDarkAppearance
        let appearance = NSAppearance(named: dark ? .darkAqua : .aqua)
        if #available(macOS 26.0, *) {
            vibrancyView.isHidden = true
            if finish != .anodizedSilver {
                // macOS 26+ Liquid Glass follows the active appearance. Keep
                // the tint light so desktop colors show through the glass.
                let glass = NSGlassEffectView(frame: bounds)
                glass.autoresizingMask = [.width, .height]
                glass.cornerRadius = chassisCorner
                glass.style = .clear
                if dark {
                    glass.tintColor = finish == .liquidBlack
                        ? NSColor(calibratedWhite: 0.10, alpha: 0.28)
                        : NSColor(calibratedWhite: 0.30, alpha: 0.13)
                } else {
                    glass.tintColor = finish == .liquidBlack
                        ? NSColor(calibratedWhite: 0.88, alpha: 0.30)
                        : NSColor(calibratedWhite: 0.99, alpha: 0.22)
                }
                glass.appearance = appearance
                let inside = NSView(frame: bounds)
                inside.wantsLayer = true
                inside.layer?.backgroundColor = NSColor.clear.cgColor
                glass.contentView = inside
                addSubview(glass, positioned: .below, relativeTo: vibrancyView)
                glassBodyView = glass
            }
        } else {
            // macOS 13 Ventura through macOS 15: under-window vibrancy gives
            // the same see-through glass body without a newer SDK.
            if finish == .anodizedSilver {
                vibrancyView.isHidden = true
            } else {
                vibrancyView.isHidden = false
                vibrancyView.material = .underWindowBackground
                vibrancyView.appearance = appearance
            }
        }
    }

    /// Refresh the LCD layer without redrawing the static glass chrome.
    private func updatePanelLayer() {
        let visible = panelImage != nil && !bridge.isPoweredOff && !bridge.isDriveMounted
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
        updatePanelLayer()
    }

    private func animateFinishTransition() {
        guard let layer = surfaceOverlay?.layer else { return }
        let fade = CATransition()
        fade.type = .fade
        fade.duration = 0.22
        fade.timingFunction = CAMediaTimingFunction(name: .easeInEaseOut)
        layer.add(fade, forKey: "vpod.finish.fade")
    }

    override func viewDidChangeEffectiveAppearance() {
        super.viewDidChangeEffectiveAppearance()
        updateVibrancyMaterial()
        animateFinishTransition()
        markSurfaceDirty()
    }

    @objc func toggleHoldSwitch() {
        bridge.toggleHold()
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
        // 1: top (MENU), 2: right (Next), 3: bottom (Play/Pause), 4: left (Prev)
        let a = angle(p) * 180 / .pi
        if a >= 45 && a < 135 { return 1 }
        if a >= -45 && a < 45 { return 2 }
        if a >= -135 && a < -45 { return 3 }
        return 4
    }

    private func padPosition(forAngle a: CGFloat) -> Int {
        var cw = (90.0 - a * 180.0 / .pi).truncatingRemainder(dividingBy: 360.0)
        if cw < 0 { cw += 360.0 }
        return min(119, Int(cw / 3.0))
    }

    private func clockwisePadPosition(_ p: NSPoint) -> Int {
        padPosition(forAngle: angle(p))
    }

    private func markSurfaceDirty() {
        for sub in subviews { sub.needsDisplay = true }
    }

    override func rightMouseDown(with event: NSEvent) {
        guard !trackpadWheelMode else { return }
        if let handler = onQuickMenuRequested {
            handler(event)
        } else {
            super.rightMouseDown(with: event)
        }
    }

    override func mouseDown(with event: NSEvent) {
        if trackpadWheelMode {
            window?.makeFirstResponder(self)
            guard trackpadTouchID != nil else { return }
            if trackpadFingerOnCenter {
                trackpadClickOnCenter = true
                centerPressed = true
            } else if trackpadFingerSector != 0 {
                trackpadClickSector = trackpadFingerSector
                highlightedSector = trackpadClickSector
            }
            markSurfaceDirty()
            return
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
            if d <= centerRadius {
                centerPressed = true
            } else {
                dragStartSector = sector(p)
                highlightedSector = dragStartSector
                dragVirtualPos = clockwisePadPosition(p)
                bridge.wheelTouchAt(dragVirtualPos) // absolute capacitive touch down
            }
            markSurfaceDirty()
        } else {
            // Dragging the chassis outside the wheel moves the Simulator window cleanly.
            windowDragOrigin = event.locationInWindow
        }
    }

    override func mouseDragged(with event: NSEvent) {
        guard !trackpadWheelMode else { return }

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
        let d = hypot(p.x - wheelCenter.x, p.y - wheelCenter.y)
        if centerPressed && d <= centerRadius + 8 { return }

        let a = angle(p)
        let delta = normalize(last - a) // clockwise drag = positive movement
        dragLastAngle = a
        dragAccum += delta * 180 / .pi
        dragTouchAngle = a

        // Absolute capacitive touch model: 12 degrees of thumb movement is
        // one virtual wheel row (8 raw ring counts = 10 @-pad units). A small
        // back-and-forth wiggle therefore hops exactly one adjacent item.
        let stepDeg: CGFloat = 12.0
        let padUnitsPerStep = 10
        var emitted = 0
        while abs(dragAccum) >= stepDeg && emitted < 6 {
            let dir: Int = dragAccum > 0 ? 1 : -1
            dragAccum -= CGFloat(dir) * stepDeg
            dragVirtualPos = ((dragVirtualPos + dir * padUnitsPerStep) % 120 + 120) % 120
            bridge.wheelTouchAt(dragVirtualPos)
            NSHapticFeedbackManager.defaultPerformer.perform(.alignment, performanceTime: .now)
            dragMoved = true
            highlightedSector = 0
            centerPressed = false
            emitted += 1
        }
        markSurfaceDirty()
    }

    override func mouseUp(with event: NSEvent) {
        if trackpadWheelMode {
            let wasCenter = trackpadClickOnCenter
            let sec = trackpadClickSector
            trackpadClickOnCenter = false
            trackpadClickSector = 0
            centerPressed = false
            highlightedSector = trackpadFingerSector
            defer { markSurfaceDirty() }
            guard trackpadTouchID != nil else { return }
            if wasCenter && trackpadFingerOnCenter {
                if bridge.isPoweredOff {
                    onPowerOnRequested?()
                } else {
                    NSHapticFeedbackManager.defaultPerformer.perform(.generic, performanceTime: .now)
                    bridge.press("\n", releaseDelay: 0.055)
                }
            } else if sec != 0 {
                NSHapticFeedbackManager.defaultPerformer.perform(.generic, performanceTime: .now)
                switch sec {
                case 1: bridge.press("M", releaseDelay: 0.085)
                case 2: bridge.press("F", releaseDelay: 0.085)
                case 3: bridge.press("P", releaseDelay: 0.085)
                default: bridge.press("B", releaseDelay: 0.085)
                }
            }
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
            if d <= centerRadius {
                if bridge.isPoweredOff {
                    onPowerOnRequested?()
                } else {
                    NSHapticFeedbackManager.defaultPerformer.perform(.generic, performanceTime: .now)
                    bridge.press("\n", releaseDelay: 0.055)
                }
            } else {
                NSHapticFeedbackManager.defaultPerformer.perform(.generic, performanceTime: .now)
                switch dragStartSector {
                case 1: bridge.press("M", releaseDelay: 0.085)
                case 2: bridge.press("F", releaseDelay: 0.085)
                case 3: bridge.press("P", releaseDelay: 0.085)
                default: bridge.press("B", releaseDelay: 0.085)
                }
            }
        }
    }

    /// Capture pointer movement while the window is active; any key releases it.
    @discardableResult
    func setTrackpadWheelMode(_ enabled: Bool) -> Bool {
        guard enabled != trackpadWheelMode else { return true }
        if enabled {
            guard let window, window.isKeyWindow, let cursor = CGEvent(source: nil)?.location,
                  let primaryScreen = NSScreen.screens.first else { return false }
            let point = window.convertPoint(toScreen: convert(wheelCenter, to: nil))
            let target = CGPoint(x: point.x, y: primaryScreen.frame.maxY - point.y)
            guard CGWarpMouseCursorPosition(target) == .success else { return false }
            guard CGAssociateMouseAndMouseCursorPosition(boolean_t(0)) == .success else {
                CGWarpMouseCursorPosition(cursor)
                return false
            }
            trackpadOriginalCursor = cursor
            trackpadWheelMode = true
            window.makeFirstResponder(self)
            NSCursor.hide()
            trackpadKeyMonitor = NSEvent.addLocalMonitorForEvents(matching: .keyDown) { [weak self] event in
                guard let self, self.trackpadWheelMode else { return event }
                if !self.setTrackpadWheelMode(false) { NSSound.beep() }
                return nil
            }
            if trackpadKeyMonitor == nil {
                setTrackpadWheelMode(false)
                return false
            }
        } else {
            guard CGAssociateMouseAndMouseCursorPosition(boolean_t(1)) == .success else {
                NSLog("vPod: unable to release trackpad capture; press a key to retry")
                return false
            }
            if let monitor = trackpadKeyMonitor { NSEvent.removeMonitor(monitor) }
            trackpadKeyMonitor = nil
            if trackpadRingActive { bridge.wheelTouchUp() }
            trackpadTouchID = nil
            trackpadLastAngle = nil
            trackpadAccum = 0
            trackpadTouchMoved = false
            trackpadRingActive = false
            trackpadFingerOnCenter = false
            trackpadFingerSector = 0
            trackpadClickOnCenter = false
            trackpadClickSector = 0
            dragTouchAngle = nil
            dragTouchRadius = nil
            highlightedSector = 0
            centerPressed = false
            trackpadOverlayAlpha = 0
            trackpadFadeGen &+= 1
            trackpadWheelMode = false
            if let cursor = trackpadOriginalCursor { CGWarpMouseCursorPosition(cursor) }
            trackpadOriginalCursor = nil
            NSCursor.unhide()
        }
        onTrackpadWheelModeChanged?(trackpadWheelMode)
        markSurfaceDirty()
        return true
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
        let q = NSPoint(x: wheelCenter.x + u * scale, y: wheelCenter.y + v * scale)
        let dx = q.x - wheelCenter.x
        let dy = q.y - wheelCenter.y
        let d = hypot(dx, dy)
        let a = atan2(dy, dx)
        let onCenter = d <= centerRadius
        return TrackpadWheelHit(angle: a, radius: d, onCenter: onCenter,
                                sector: onCenter ? 0 : sector(q))
    }

    override func touchesBegan(with event: NSEvent) {
        guard trackpadWheelMode else { super.touchesBegan(with: event); return }
        let touching = event.touches(matching: .touching, in: self)
        guard trackpadTouchID == nil, touching.count <= 1,
              let t = event.touches(matching: .began, in: self).first ?? touching.first,
              let identity = t.identity as? AnyHashable else { return }
        let hit = trackpadWheelHit(for: t)
        trackpadTouchID = identity
        trackpadLastAngle = hit.angle
        trackpadAccum = 0
        trackpadTouchStart = CACurrentMediaTime()
        trackpadTouchMoved = false
        trackpadFingerOnCenter = hit.onCenter
        trackpadFingerSector = hit.sector
        dragTouchAngle = hit.angle
        dragTouchRadius = hit.radius
        highlightedSector = hit.sector
        if hit.onCenter {
            trackpadRingActive = false
        } else {
            trackpadVirtualPos = padPosition(forAngle: hit.angle)
            trackpadRingActive = true
            bridge.wheelTouchAt(trackpadVirtualPos)
        }
        bumpTrackpadOverlay()
        markSurfaceDirty()
    }

    override func touchesMoved(with event: NSEvent) {
        guard trackpadWheelMode else { super.touchesMoved(with: event); return }
        if event.touches(matching: .touching, in: self).count > 1 {
            trackpadLastAngle = nil
            return
        }
        guard let identity = trackpadTouchID,
              let t = event.touches(matching: .moved, in: self).first(where: {
                  ($0.identity as? AnyHashable) == identity
              }) else { return }
        let hit = trackpadWheelHit(for: t)
        trackpadFingerOnCenter = hit.onCenter
        trackpadFingerSector = hit.sector
        dragTouchAngle = hit.angle
        dragTouchRadius = hit.radius
        if hit.onCenter {
            if trackpadRingActive {
                bridge.wheelTouchUp()
                trackpadRingActive = false
            }
            highlightedSector = 0
            trackpadLastAngle = hit.angle
            trackpadAccum = 0
            bumpTrackpadOverlay()
            markSurfaceDirty()
            return
        }
        highlightedSector = hit.sector
        if !trackpadRingActive {
            trackpadRingActive = true
            trackpadVirtualPos = padPosition(forAngle: hit.angle)
            bridge.wheelTouchAt(trackpadVirtualPos)
            trackpadLastAngle = hit.angle
            trackpadAccum = 0
            bumpTrackpadOverlay()
            markSurfaceDirty()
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
        let stepDeg: CGFloat = 12.0
        var emitted = 0
        while abs(trackpadAccum) >= stepDeg && emitted < 6 {
            let dir: Int = trackpadAccum > 0 ? 1 : -1
            trackpadAccum -= CGFloat(dir) * stepDeg
            trackpadVirtualPos = ((trackpadVirtualPos + dir * 10) % 120 + 120) % 120
            bridge.wheelTouchAt(trackpadVirtualPos)
            NSHapticFeedbackManager.defaultPerformer.perform(.alignment, performanceTime: .now)
            trackpadTouchMoved = true
            emitted += 1
        }
        trackpadLastAngle = hit.angle
        bumpTrackpadOverlay()
        markSurfaceDirty()
    }

    private func endTrackpadTouch(_ event: NSEvent, phase: NSTouch.Phase) {
        guard let identity = trackpadTouchID,
              event.touches(matching: phase, in: self).contains(where: {
                  ($0.identity as? AnyHashable) == identity
              }) else { return }
        let tap = phase == .ended && !trackpadTouchMoved &&
            CACurrentMediaTime() - trackpadTouchStart < 0.30 && trackpadFingerOnCenter
        if trackpadRingActive {
            bridge.wheelTouchUp()
            trackpadRingActive = false
        }
        trackpadTouchID = nil
        trackpadLastAngle = nil
        trackpadAccum = 0
        trackpadTouchMoved = false
        trackpadFingerOnCenter = false
        trackpadFingerSector = 0
        dragTouchAngle = nil
        dragTouchRadius = nil
        if trackpadClickOnCenter { centerPressed = false }
        trackpadClickOnCenter = false
        trackpadClickSector = 0
        highlightedSector = 0
        if tap {
            NSHapticFeedbackManager.defaultPerformer.perform(.generic, performanceTime: .now)
            bridge.press("\n", releaseDelay: 0.055)
        }
        markSurfaceDirty()
    }

    override func touchesEnded(with event: NSEvent) {
        if trackpadWheelMode { endTrackpadTouch(event, phase: .ended) }
        else { super.touchesEnded(with: event) }
    }

    override func touchesCancelled(with event: NSEvent) {
        if trackpadWheelMode { endTrackpadTouch(event, phase: .cancelled) }
        else { super.touchesCancelled(with: event) }
    }

    override func scrollWheel(with event: NSEvent) {
        // Touches already drive the wheel in exclusive mode.
        guard !trackpadWheelMode else { return }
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
        if trackpadWheelMode {
            setTrackpadWheelMode(false)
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
        let bodyRect = bounds
        let bodyPath = CGPath(roundedRect: bodyRect, cornerWidth: chassisCorner, cornerHeight: chassisCorner, transform: nil)
        let isDark = (finish == .liquidBlack) || isDarkAppearance

        // 1. Translucent Liquid Glass or Anodized metal surface tint. Both
        // liquid finishes follow the window appearance: light glass in Light
        // Mode, dark glass in Dark Mode, with a subtle finish tint.
        ctx.saveGState()
        ctx.addPath(bodyPath)
        ctx.clip()
        let bodyColors: [CGColor]
        switch finish {
        case .liquidSilver:
            bodyColors = isDark ? [
                NSColor(calibratedWhite: 0.40, alpha: 0.08).cgColor,
                NSColor(calibratedWhite: 0.25, alpha: 0.05).cgColor,
                NSColor(calibratedWhite: 0.15, alpha: 0.02).cgColor,
            ] : [
                NSColor(calibratedWhite: 0.99, alpha: 0.11).cgColor,
                NSColor(calibratedWhite: 0.92, alpha: 0.045).cgColor,
                NSColor(calibratedWhite: 0.85, alpha: 0.015).cgColor,
            ]
        case .liquidBlack:
            bodyColors = isDark ? [
                NSColor(calibratedRed: 0.12, green: 0.13, blue: 0.15, alpha: 0.17).cgColor,
                NSColor(calibratedRed: 0.07, green: 0.08, blue: 0.10, alpha: 0.10).cgColor,
                NSColor(calibratedRed: 0.04, green: 0.05, blue: 0.06, alpha: 0.05).cgColor,
            ] : [
                NSColor(calibratedWhite: 0.93, alpha: 0.10).cgColor,
                NSColor(calibratedWhite: 0.87, alpha: 0.05).cgColor,
                NSColor(calibratedWhite: 0.82, alpha: 0.02).cgColor,
            ]
        case .anodizedSilver:
            bodyColors = isDark ? [
                NSColor(calibratedWhite: 0.35, alpha: 1.0).cgColor,
                NSColor(calibratedWhite: 0.25, alpha: 1.0).cgColor,
                NSColor(calibratedWhite: 0.19, alpha: 1.0).cgColor,
            ] : [
                NSColor(calibratedWhite: 0.96, alpha: 1.0).cgColor,
                NSColor(calibratedWhite: 0.87, alpha: 1.0).cgColor,
                NSColor(calibratedWhite: 0.78, alpha: 1.0).cgColor,
            ]
        }
        let bodyGrad = CGGradient(colorsSpace: CGColorSpaceCreateDeviceRGB(),
                                  colors: bodyColors as CFArray,
                                  locations: [0.0, 0.52, 1.0])!
        ctx.drawLinearGradient(bodyGrad,
                               start: CGPoint(x: bodyRect.minX, y: bodyRect.maxY),
                               end: CGPoint(x: bodyRect.maxX, y: bodyRect.minY),
                               options: [])

        // Subtle diagonal Liquid Glass specular sheen across top chamfer.
        let topSheen = CGGradient(colorsSpace: CGColorSpaceCreateDeviceRGB(),
                                  colors: [
                                      NSColor(white: 1.0, alpha: isDark ? 0.14 : 0.38).cgColor,
                                      NSColor(white: 1.0, alpha: 0.0).cgColor,
                                  ] as CFArray,
                                  locations: [0.0, 1.0])!
        ctx.drawLinearGradient(topSheen,
                               start: CGPoint(x: bodyRect.midX, y: bodyRect.maxY),
                               end: CGPoint(x: bodyRect.midX, y: bodyRect.maxY - 120),
                               options: [])
        ctx.restoreGState()

        // Outer glass rim + machined inner highlight bevel.
        ctx.addPath(bodyPath)
        ctx.setStrokeColor(NSColor(white: isDark ? 0.58 : 1.0, alpha: isDark ? 0.36 : 0.62).cgColor)
        ctx.setLineWidth(1.2)
        ctx.strokePath()

        let innerRim = CGPath(roundedRect: bodyRect.insetBy(dx: 1.6, dy: 1.6),
                              cornerWidth: chassisCorner - 1.6, cornerHeight: chassisCorner - 1.6, transform: nil)
        ctx.addPath(innerRim)
        ctx.setStrokeColor(NSColor(white: 1.0, alpha: isDark ? 0.24 : 0.78).cgColor)
        ctx.setLineWidth(1.0)
        ctx.strokePath()

        // 2. Recessed Obsidian Display Bezel (concentric radii: 11 pt outer, 4 pt inner).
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

        // 3. Tactile Click Wheel: true annulus (outer ring minus center Select
        // cutout). The ring carries a subtle frosted glass tint while the center
        // OK/Select cutout stays 100% transparent, revealing the chassis Liquid
        // Glass material straight through it.
        let outerRect = wheelRect
        let centerRect = NSRect(x: wheelCenter.x - centerRadius, y: wheelCenter.y - centerRadius,
                                width: centerRadius * 2, height: centerRadius * 2)
        let annulusPath = CGMutablePath()
        annulusPath.addEllipse(in: outerRect)
        annulusPath.addEllipse(in: centerRect)

        ctx.saveGState()
        ctx.setShadow(offset: CGSize(width: 0, height: -2), blur: 10,
                      color: NSColor(white: 0, alpha: isDark ? 0.38 : 0.14).cgColor)
        ctx.addPath(annulusPath)
        ctx.setFillColor((isDark ? NSColor(calibratedWhite: 0.22, alpha: 0.22)
                                 : NSColor(calibratedWhite: 0.98, alpha: 0.30)).cgColor)
        ctx.fillPath(using: .evenOdd)
        ctx.restoreGState()

        // Active sector press tint (clipped strictly to the outer ring annulus).
        if highlightedSector != 0 {
            let angles: (CGFloat, CGFloat)
            switch highlightedSector {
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

        // Subtle translucent ~3 s floating virtual scrollwheel cue while in Trackpad Wheel Mode.
        if trackpadWheelMode && trackpadOverlayAlpha > 0.01 {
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
            subline = "Drag music, videos, or photos into /Volumes/VPOD.\nClick here or use the Drive button to unmount & resume."
        } else if bridge.isPoweredOff {
            headline = "Powered Off"
            subline = "Click the center button or screen to power on."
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
