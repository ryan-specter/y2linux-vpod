// CoreGraphics drawing of the iPod body and Click Wheel, in the colours and
// proportions of the macOS and Android hosts. Free of UIKit so the same
// drawing can be rendered on macOS for layout previews. The context has y
// growing downward.

import Foundation
import CoreGraphics
import CoreText

enum VpodWheelArt {
    private static func gray(_ w: CGFloat, _ a: CGFloat = 1) -> CGColor { CGColor(srgbRed: w, green: w, blue: w, alpha: a) }
    private static func accent(_ a: CGFloat) -> CGColor { CGColor(srgbRed: 0.04, green: 0.48, blue: 1, alpha: a) }
    private static func circle(_ c: CGPoint, _ r: CGFloat) -> CGRect { CGRect(x: c.x - r, y: c.y - r, width: 2 * r, height: 2 * r) }

    private static func gradient(_ ctx: CGContext, _ colors: [CGColor], from: CGPoint, to: CGPoint) {
        let g = CGGradient(colorsSpace: CGColorSpace(name: CGColorSpace.sRGB), colors: colors as CFArray, locations: nil)!
        ctx.drawLinearGradient(g, start: from, end: to, options: [.drawsBeforeStartLocation, .drawsAfterEndLocation])
    }

    /// Anodized body across the whole window and the recessed bezel around the screen.
    static func drawBody(_ ctx: CGContext, bounds: CGRect, screen: CGRect, dark: Bool) {
        ctx.saveGState()
        ctx.clip(to: bounds)
        gradient(ctx, dark ? [gray(0.20), gray(0.13), gray(0.09)] : [gray(0.96), gray(0.89), gray(0.82)],
                 from: CGPoint(x: bounds.minX, y: bounds.minY), to: CGPoint(x: bounds.maxX, y: bounds.maxY))
        let bezel = CGPath(roundedRect: screen.insetBy(dx: -7, dy: -7), cornerWidth: 11, cornerHeight: 11, transform: nil)
        ctx.addPath(bezel)
        ctx.setFillColor(gray(0.07))
        ctx.fillPath()
        ctx.addPath(bezel)
        ctx.setStrokeColor(dark ? gray(1, 0.14) : gray(0, 0.28))
        ctx.setLineWidth(1)
        ctx.strokePath()
        ctx.restoreGState()
    }

    /// The ring with its legends. The centre stays clear so the body shows through.
    static func drawWheel(_ ctx: CGContext, _ w: VpodWheelGeometry, dark: Bool) {
        let outer = circle(w.center, w.radius), inner = circle(w.center, w.centerRadius)
        let ring = CGMutablePath()
        ring.addEllipse(in: outer)
        ring.addEllipse(in: inner)

        ctx.saveGState()
        ctx.setShadow(offset: CGSize(width: 0, height: 2), blur: 12, color: gray(0, dark ? 0.45 : 0.14))
        ctx.addPath(ring)
        ctx.setFillColor(dark ? gray(0.17) : gray(0.985))
        ctx.fillPath(using: .evenOdd)
        ctx.restoreGState()

        ctx.setLineWidth(1)
        ctx.setStrokeColor(dark ? gray(0.36, 0.8) : gray(0.62, 0.7))
        ctx.strokeEllipse(in: outer)
        ctx.setStrokeColor(dark ? gray(0.5, 0.6) : gray(0.58, 0.65))
        ctx.strokeEllipse(in: inner)

        // Legends are laid out on the Mac's 112-point wheel and scaled.
        let ink = dark ? gray(0.92) : gray(0.36)
        ctx.saveGState()
        ctx.translateBy(x: w.center.x, y: w.center.y)
        let s = w.radius / 112
        ctx.scaleBy(x: s, y: s)
        ctx.setFillColor(ink)
        text(ctx, "MENU", at: CGPoint(x: 0, y: -80), size: 13.5, color: ink, kern: 1.1)
        func tri(_ x: CGFloat, _ y: CGFloat, _ d: CGFloat) {
            ctx.move(to: CGPoint(x: x, y: y - 5.5))
            ctx.addLine(to: CGPoint(x: x, y: y + 5.5))
            ctx.addLine(to: CGPoint(x: x + d, y: y))
            ctx.fillPath()
        }
        tri(-10, 80, 9)
        ctx.fill([CGRect(x: 3, y: 74.5, width: 2.8, height: 11), CGRect(x: 8, y: 74.5, width: 2.8, height: 11),
                  CGRect(x: 87.5, y: -5.5, width: 2.4, height: 11), CGRect(x: -89.5, y: -5.5, width: 2.4, height: 11)])
        tri(72, 0, 7.5); tri(79.5, 0, 7.5)
        tri(-72, 0, -7.5); tri(-79.5, 0, -7.5)
        ctx.restoreGState()
    }

    /// Per-frame feedback: tinted buttons and the cue that follows the finger.
    static func drawFeedback(_ ctx: CGContext, _ w: VpodWheelGeometry, held: Set<VpodWheelButton>,
                             touched: VpodWheelButton?, finger: CGPoint?, dark: Bool) {
        for b in VpodWheelButton.allCases where held.contains(b) || touched == b {
            let strong = held.contains(b)
            ctx.setFillColor(accent(strong ? (dark ? 0.38 : 0.26) : (dark ? 0.16 : 0.10)))
            if b == .select {
                ctx.fillEllipse(in: circle(w.center, w.centerRadius))
            } else {
                let mid = CGFloat(b.rawValue - 2) * .pi / 2 // CG angles start at 3 o'clock
                ctx.addArc(center: w.center, radius: w.radius, startAngle: mid - .pi / 4, endAngle: mid + .pi / 4, clockwise: false)
                ctx.addArc(center: w.center, radius: w.centerRadius, startAngle: mid + .pi / 4, endAngle: mid - .pi / 4, clockwise: true)
                ctx.closePath()
                ctx.fillPath()
            }
        }
        guard let p = finger, w.distance(p) > w.centerRadius else { return }
        // An arc just outside the rim stays visible past the fingertip.
        let a = CGFloat(w.angle(p) - 90) * .pi / 180
        ctx.saveGState()
        ctx.setLineCap(.round)
        ctx.setLineWidth(3)
        ctx.setStrokeColor(accent(0.55))
        ctx.addArc(center: w.center, radius: w.radius + 7, startAngle: a - 0.22, endAngle: a + 0.22, clockwise: false)
        ctx.strokePath()
        ctx.restoreGState()
    }

    /// One line of system text centred on `at`.
    static func text(_ ctx: CGContext, _ s: String, at: CGPoint, size: CGFloat, color: CGColor, kern: CGFloat = 0) {
        let font = CTFontCreateUIFontForLanguage(.emphasizedSystem, size, nil)!
        let attrs: [CFString: Any] = [kCTFontAttributeName: font, kCTForegroundColorAttributeName: color, kCTKernAttributeName: kern]
        let line = CTLineCreateWithAttributedString(CFAttributedStringCreate(nil, s as CFString, attrs as CFDictionary))
        let width = CGFloat(CTLineGetTypographicBounds(line, nil, nil, nil)) - kern
        ctx.saveGState()
        ctx.textMatrix = CGAffineTransform(scaleX: 1, y: -1)
        ctx.textPosition = CGPoint(x: at.x - width / 2, y: at.y + CTFontGetCapHeight(font) / 2)
        CTLineDraw(line, ctx)
        ctx.restoreGState()
    }
}
