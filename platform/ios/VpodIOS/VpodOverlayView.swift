// Translucent ~3 s re-anchoring virtual scrollwheel overlay for gestures
// made off the drawn wheel. VpodApp.swift hosts it.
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
        // A dark under-stroke keeps the cue legible on the light body and on guest frames.
        ctx.addPath(ringPath)
        ctx.setStrokeColor(UIColor(white: 0.0, alpha: a).cgColor)
        ctx.setLineWidth(3.0)
        ctx.strokePath()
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
            ctx.setStrokeColor(UIColor(red: 0.25, green: 0.62, blue: 1.0, alpha: min(1.0, a * 3.2)).cgColor)
            ctx.setLineWidth(2)
            ctx.addArc(center: cue, radius: 11.0, startAngle: 0, endAngle: .pi * 2, clockwise: false)
            ctx.strokePath()
        }
        ctx.restoreGState()
    }
}

#endif
