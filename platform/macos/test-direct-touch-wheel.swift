// Host checks for the macOS direct-touch wheel state machine. Runs on macOS
// without touch hardware; the recognizer's AppKit delivery is typechecked
// only (no touch display or Sidecar iPad on this machine).

import Foundation
import CoreGraphics

func dtCheck(_ ok: Bool, _ what: String) {
    if !ok { fputs("FAIL direct-touch wheel: \(what)\n", stderr); exit(1) }
}

func runDirectTouchWheelTests() {
    let g = VpodDirectWheelGeometry(center: CGPoint(x: 200, y: 500), radius: 112)
    func at(_ deg: Double) -> CGPoint { g.point(angle: deg, radius: 80) }

    // Exact 0..95 raw ring <-> 0..119 wire position bijection (1 px wheel).
    for r in 0..<96 {
        let w = VpodDirectWheelGeometry.wirePos(raw96: r)
        dtCheck(w >= 0 && w < 120 && (w * 96) / 120 == r, "wire mapping r=\(r) -> \(w)")
    }

    var out = ""
    let w = VpodDirectTouchWheel()
    w.fixed = g
    w.send = { out += String(decoding: $0.filter { $0 != 0 }, as: UTF8.self) }
    func expect(_ want: String, _ what: String) {
        dtCheck(out == want, "\(what): got \(out.debugDescription), want \(want.debugDescription)")
        out = ""
    }

    // Capacitive touch-down, 3.75 degree raw steps both ways, lift without a click.
    w.began([(1, at(0))], time: 0)
    expect("@00", "touch down")
    w.moved(1, to: at(4), time: 0.05)
    expect("@02", "one raw count clockwise")
    w.moved(1, to: at(-1), time: 0.1)
    expect("@00", "wiggle back")
    w.tick(time: 1)
    expect("", "no hold after scrolling")
    w.ended(1, time: 1)
    expect("&", "lift")

    // Full turn: 360 degrees is exactly 96 raw counts and returns to the start.
    out = ""
    w.began([(1, at(0))], time: 2)
    var pads: [Int] = []
    for step in 1...360 {
        w.moved(1, to: at(Double(step)), time: 2 + Double(step) * 0.002)
        if out.hasPrefix("@") {
            for chunk in out.split(separator: "@") {
                if let p = Int(chunk.prefix(2), radix: 16) { pads.append(p) }
            }
            out = ""
        }
    }
    w.ended(1, time: 3)
    expect("&", "lift after full turn")
    // The first pad is the touch-down position; the rest are the 96 detents.
    dtCheck(pads.first == 0, "touch down at 0")
    let raws = pads.dropFirst().map { ($0 * 96) / 120 }
    dtCheck(raws.count == 96, "360 degrees sends 96 raw counts (got \(raws.count))")
    dtCheck(Set(raws).count == 96 && Set(raws) == Set(0..<96), "every raw count 0..95 exactly once")
    dtCheck(raws.last == 0, "full turn returns to raw 0")

    // Clicks.
    w.began([(1, g.center)], time: 4); w.ended(1, time: 4.1)
    expect("\n", "select click")
    w.began([(1, at(90))], time: 5); w.ended(1, time: 5.1)
    expect("@1eFf&", "next click")
    w.began([(1, at(270))], time: 6); w.ended(1, time: 6.1)
    expect("@5aBb&", "previous click")

    // Hold.
    w.began([(1, at(180))], time: 7)
    w.tick(time: 7.2); expect("@3c", "before hold")
    w.tick(time: 7.5); expect("P", "hold")
    w.moved(1, to: at(230), time: 8); expect("", "drift keeps hold")
    w.ended(1, time: 9); expect("p&", "hold released")

    // Combos: together, staggered, shared button, cancel.
    w.began([(1, at(0)), (2, g.center)], time: 10)
    expect("@00CM", "Menu+Select")
    dtCheck(w.heldButtons == [.select, .menu], "combo state")
    w.ended(1, time: 11); w.ended(2, time: 11)
    expect("mc&", "combo released")
    w.began([(1, g.center)], time: 12)
    w.began([(2, at(0)), (3, at(10))], time: 12.05)
    expect("CM", "shared button pressed once")
    w.cancel()
    expect("cm", "cancel releases")
    w.began([(1, g.center)], time: 13); w.cancel()
    expect("", "cancel never clicks")

    // Regular multitouch chords (no Force Touch): a second finger landing
    // while the first is held presses its own button, and each finger lifts
    // independently. This is the touch-screen chord contract shared with the
    // iOS, Android and HarmonyOS on-screen wheels.
    w.began([(1, at(0))], time: 13.5)
    expect("@00", "multitouch chord: first finger starts the ring at Menu")
    w.began([(2, at(90))], time: 13.6)
    expect("MF", "multitouch chord: a second finger landing adds Next while Menu stays held")
    dtCheck(w.heldButtons == [.menu, .next], "multitouch chord state")
    w.ended(2, time: 13.7)
    expect("f", "multitouch chord: lifting the second finger releases only Next")
    w.ended(1, time: 13.8)
    expect("m&", "multitouch chord: lifting the first finger releases Menu and lifts the ring")

    // Crossing the centre lifts and re-anchors.
    w.began([(1, at(0))], time: 14)
    w.moved(1, to: g.center, time: 14.1)
    w.moved(1, to: at(180), time: 14.2)
    w.ended(1, time: 14.3)
    expect("@00&@3c&", "centre crossing")

    // Whole-view surface: a corner maps to the button in its quadrant.
    w.surface = CGRect(x: 0, y: 300, width: 400, height: 400)
    w.began([(1, CGPoint(x: 395, y: 480))], time: 15); w.ended(1, time: 15.1)
    dtCheck(out.contains("Ff"), "full surface corner")
    out = ""
    w.surface = nil

    // Off the wheel: tap selects, a rest holds Select, a drag does not click.
    w.began([(1, CGPoint(x: 200, y: 150))], time: 20); w.ended(1, time: 20.1)
    expect("\n", "tap off the wheel selects")
    w.began([(1, CGPoint(x: 200, y: 150))], time: 21)
    w.tick(time: 21.5); expect("C", "rest off the wheel holds Select")
    w.ended(1, time: 22); expect("c", "hold released off the wheel")
    w.began([(1, CGPoint(x: 200, y: 150))], time: 23)
    w.moved(1, to: CGPoint(x: 200, y: 250), time: 23.1)
    w.ended(1, time: 23.2)
    expect("", "drag off the wheel does not click")

    // Rectangular Select hit zone: +~5% area over the drawn 40 pt circle, a
    // little taller (absorbs low/high Select aims that used to hit Play/Pause
    // or Menu) and narrower at the sides (sideways drift no longer adds
    // accidental Select presses). The drawn shape stays circular.
    let rectArea = 4 * g.selectHalfWidth * g.selectHalfHeight
    let circleArea = CGFloat.pi * g.centerRadius * g.centerRadius
    let ratio = rectArea / circleArea
    dtCheck(ratio > 1.03 && ratio < 1.07, "Select zone area ratio \(ratio) ~ +5%")
    let cx = g.center.x, cy = g.center.y
    let hw = g.selectHalfWidth, hh = g.selectHalfHeight
    dtCheck(g.button(CGPoint(x: cx, y: cy)) == .select, "Select zone: exact center")
    dtCheck(g.button(CGPoint(x: cx, y: cy + hh - 1)) == .select,
            "Select zone: 1 pt inside the bottom edge selects (used to hit Play/Pause)")
    dtCheck(g.button(CGPoint(x: cx, y: cy + hh + 1)) == .play,
            "Select zone: 1 pt below the bottom edge is Play/Pause")
    dtCheck(g.button(CGPoint(x: cx, y: cy - hh + 1)) == .select,
            "Select zone: 1 pt inside the top edge selects")
    dtCheck(g.button(CGPoint(x: cx, y: cy - hh - 1)) == .menu,
            "Select zone: 1 pt above the top edge is Menu")
    dtCheck(g.button(CGPoint(x: cx + hw - 1, y: cy)) == .select,
            "Select zone: 1 pt inside the right edge selects")
    dtCheck(g.button(CGPoint(x: cx + hw + 1, y: cy)) == .next,
            "Select zone: 1 pt right of the right edge is Next")
    dtCheck(g.button(CGPoint(x: cx - hw + 1, y: cy)) == .select,
            "Select zone: 1 pt inside the left edge selects")
    dtCheck(g.button(CGPoint(x: cx - hw - 1, y: cy)) == .previous,
            "Select zone: 1 pt left of the left edge is Previous")
    dtCheck(g.button(CGPoint(x: cx + hw - 1, y: cy + hh - 1)) == .select,
            "Select zone: bottom-right corner inside the rectangle selects")
    dtCheck(g.button(CGPoint(x: cx + 38, y: cy + 12)) != .select,
            "Select zone: point inside the old circle but right of the rectangle is not Select")
    dtCheck(g.distance(CGPoint(x: cx + 38, y: cy + 12)) < g.centerRadius,
            "Select zone: that point really was inside the 40 pt circle")
}
