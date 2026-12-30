// Translucent ~3 s re-anchoring virtual scrollwheel overlay and adaptive
// UIKit host controller for iOS (portrait Classic fascia, compact/square
// AssistiveTouch, iPhone Duo dual-pane, and legacy 240p 1:1 mode).
//
// Gated behind `#if canImport(UIKit)` so the iOS package still type-checks
// cleanly on macOS hosts without an iOS SDK installed.

import Foundation

#if canImport(UIKit)
import UIKit

/// Renders the floating translucent ~3 s virtual scrollwheel hairline ring and
/// subtle offset fingertip cue from `VpodFloatingWheelState`.
public final class VpodFloatingWheelView: UIView {
    public var wheelState = VpodFloatingWheelState() {
        didSet { setNeedsDisplay() }
    }
    /// Tactile click feedback tint inside the transparent center Select cutout.
    public var centerPressed = false {
        didSet { setNeedsDisplay() }
    }

    public override init(frame: CGRect) {
        super.init(frame: frame)
        backgroundColor = .clear
        isOpaque = false
        isUserInteractionEnabled = false
    }

    public required init?(coder: NSCoder) {
        super.init(coder: coder)
        backgroundColor = .clear
        isOpaque = false
        isUserInteractionEnabled = false
    }

    public override func draw(_ rect: CGRect) {
        guard wheelState.isVisible, wheelState.alpha > 0.005,
              let ctx = UIGraphicsGetCurrentContext() else { return }

        let center = CGPoint(x: wheelState.anchorX, y: wheelState.anchorY)
        let r = CGFloat(wheelState.radius)
        let innerR = r * 0.36
        let a = CGFloat(wheelState.alpha)

        ctx.saveGState()
        // True annulus / donut ring cutout (even-odd fill): the center OK/Select
        // region stays transparent so the glass/faceplate material shows through.
        let ringPath = CGMutablePath()
        ringPath.addEllipse(in: CGRect(x: center.x - r, y: center.y - r, width: r * 2, height: r * 2))
        ringPath.addEllipse(in: CGRect(x: center.x - innerR, y: center.y - innerR, width: innerR * 2, height: innerR * 2))
        ctx.addPath(ringPath)
        ctx.setFillColor(UIColor(white: 1.0, alpha: a * 0.45).cgColor)
        ctx.fillPath(using: .evenOdd)

        // Hairline outer & inner rims
        ctx.setStrokeColor(UIColor(white: 1.0, alpha: min(1.0, a * 1.9)).cgColor)
        ctx.setLineWidth(1.0)
        ctx.addArc(center: center, radius: r, startAngle: 0, endAngle: .pi * 2, clockwise: false)
        ctx.strokePath()
        ctx.addArc(center: center, radius: innerR, startAngle: 0, endAngle: .pi * 2, clockwise: false)
        ctx.strokePath()

        // Translucent press-tint feedback on the transparent center Select cutout.
        if centerPressed {
            ctx.setFillColor(UIColor(white: 0.0, alpha: 0.16).cgColor)
            ctx.addArc(center: center, radius: innerR, startAngle: 0, endAngle: .pi * 2, clockwise: false)
            ctx.fillPath()
        }

        // Subtle offset fingertip cue (kept offset away from the finger)
        if wheelState.hasFingerCue {
            let cue = CGPoint(x: wheelState.fingerCueX, y: wheelState.fingerCueY)
            ctx.setStrokeColor(UIColor(red: 0.25, green: 0.62, blue: 1.0, alpha: min(1.0, a * 2.2)).cgColor)
            ctx.setLineWidth(1.25)
            ctx.addArc(center: cue, radius: 11.0, startAngle: 0, endAngle: .pi * 2, clockwise: false)
            ctx.strokePath()
        }
        ctx.restoreGState()
    }
}

/// Adaptive iOS host surface wiring anywhere-on-screen capacitive `@xx` wheel,
/// 3 s floating overlay, AssistiveTouch Quick Menu button (compact poses),
/// and EVENT_BACKLIGHT brightness / low-backlight hint handling.
public final class VpodHostViewController: UIViewController {
    public let input: VpodInput
    public let mediaSession: VpodMediaSessionBridge
    public let floatingWheelView = VpodFloatingWheelView()
    public let lowBacklightLabel = UILabel()
    public let assistiveButton = UIButton(type: .system)
    private let keySink: ([UInt8]) -> Void
    private var fadeTimer: Timer?

    public init(input: VpodInput = VpodInput(isPhone: UIDevice.current.userInterfaceIdiom == .phone),
                keySink: @escaping ([UInt8]) -> Void) {
        self.input = input
        self.keySink = keySink
        self.mediaSession = VpodMediaSessionBridge(keySink: keySink)
        super.init(nibName: nil, bundle: nil)
    }

    public required init?(coder: NSCoder) {
        fatalError("Use init(input:keySink:)")
    }

    public override func viewDidLoad() {
        super.viewDidLoad()
        view.backgroundColor = .black

        floatingWheelView.frame = view.bounds
        floatingWheelView.autoresizingMask = [.flexibleWidth, .flexibleHeight]
        view.addSubview(floatingWheelView)

        lowBacklightLabel.text = "BACKLIGHT LOW"
        lowBacklightLabel.font = .monospacedSystemFont(ofSize: 11, weight: .semibold)
        lowBacklightLabel.textColor = UIColor(red: 1.0, green: 0.87, blue: 0.48, alpha: 1.0)
        lowBacklightLabel.textAlignment = .center
        lowBacklightLabel.isHidden = true
        view.addSubview(lowBacklightLabel)

        assistiveButton.setTitle("•••", for: .normal)
        assistiveButton.backgroundColor = UIColor(white: 0.15, alpha: 0.55)
        assistiveButton.tintColor = .white
        assistiveButton.layer.cornerRadius = 22
        assistiveButton.isHidden = true
        view.addSubview(assistiveButton)

        mediaSession.activate()
        fadeTimer = Timer.scheduledTimer(withTimeInterval: 1.0 / 30.0, repeats: true) { [weak self] _ in
            guard let self else { return }
            let now = Date().timeIntervalSinceReferenceDate
            if self.input.floatingWheel.isVisible {
                _ = self.input.floatingWheel.tick(now: now)
                self.floatingWheelView.wheelState = self.input.floatingWheel
            }
        }
    }

    public override func viewDidLayoutSubviews() {
        super.viewDidLayoutSubviews()
        let scale = Double(UIScreen.main.scale)
        let metrics = VpodLayoutMetrics.compute(pixelWidth: Double(view.bounds.width) * scale,
                                                pixelHeight: Double(view.bounds.height) * scale,
                                                isDualScreen: false)
        assistiveButton.isHidden = !metrics.showAssistiveTouch
        assistiveButton.frame = CGRect(x: view.bounds.width - 58, y: view.safeAreaInsets.top + 12, width: 44, height: 44)
        lowBacklightLabel.frame = CGRect(x: 16, y: view.bounds.height - view.safeAreaInsets.bottom - 28,
                                         width: view.bounds.width - 32, height: 18)
    }

    public func handleFrameEvent(_ event: VpodFrameEvent) {
        input.apply(event: event)
        mediaSession.applyBacklightAndVolume(from: input)
        DispatchQueue.main.async { [weak self] in
            guard let self else { return }
            self.lowBacklightLabel.isHidden = !self.input.backlight.showsLowBacklightHint
        }
    }

    public override func touchesBegan(_ touches: Set<UITouch>, with event: UIEvent?) {
        guard !input.holdOn, let pt = touches.first?.location(in: view) else { return }
        let now = Date().timeIntervalSinceReferenceDate
        input.floatingWheel.reanchor(atX: Double(pt.x),
                                     y: Double(pt.y),
                                     now: now,
                                     viewportWidth: Double(view.bounds.width),
                                     viewportHeight: Double(view.bounds.height))
        input.capacitiveWheel.begin(centerX: input.floatingWheel.anchorX,
                                    centerY: input.floatingWheel.anchorY,
                                    x: Double(pt.x),
                                    y: Double(pt.y))
        floatingWheelView.wheelState = input.floatingWheel
    }

    public override func touchesMoved(_ touches: Set<UITouch>, with event: UIEvent?) {
        guard !input.holdOn, let pt = touches.first?.location(in: view) else { return }
        let now = Date().timeIntervalSinceReferenceDate
        input.floatingWheel.updateFingerCue(touchX: Double(pt.x), touchY: Double(pt.y), now: now)
        let bytes = input.capacitiveWheel.move(x: Double(pt.x), y: Double(pt.y))
        if !bytes.isEmpty { keySink(bytes) }
        floatingWheelView.centerPressed = false
        floatingWheelView.wheelState = input.floatingWheel
    }

    public override func touchesEnded(_ touches: Set<UITouch>, with event: UIEvent?) {
        let now = Date().timeIntervalSinceReferenceDate
        let res = input.capacitiveWheel.end()
        if res.wasDrag {
            keySink(res.bytes)
        } else if !input.holdOn {
            floatingWheelView.centerPressed = true
            keySink(input.selectDown() + input.selectUp())
            DispatchQueue.main.asyncAfter(deadline: .now() + 0.12) { [weak self] in
                self?.floatingWheelView.centerPressed = false
            }
        }
        input.floatingWheel.endTouch(now: now)
        floatingWheelView.wheelState = input.floatingWheel
    }

    public override func touchesCancelled(_ touches: Set<UITouch>, with event: UIEvent?) {
        let now = Date().timeIntervalSinceReferenceDate
        let res = input.capacitiveWheel.end()
        if res.wasDrag { keySink(res.bytes) }
        floatingWheelView.centerPressed = false
        input.floatingWheel.endTouch(now: now)
        floatingWheelView.wheelState = input.floatingWheel
    }

    deinit {
        fadeTimer?.invalidate()
        mediaSession.deactivate()
    }
}
#endif
