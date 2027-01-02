// Host checks for VpodTouchWheel and VpodLayout, run by test-ios-model.sh.
// Window sizes and fold positions of the iPhone Duo are test fixtures
// measured in the Xcode 27.1 simulator; the app reads them from UIKit.

import Foundation
import CoreGraphics

func runTouchWheelTests() {
    func check(_ ok: Bool, _ what: String) {
        if !ok { fputs("FAIL touch wheel: \(what)\n", stderr); exit(1) }
    }
    let g = VpodWheelGeometry(center: CGPoint(x: 200, y: 500), radius: 112)
    func at(_ deg: Double) -> CGPoint { g.point(angle: deg, radius: 80) }

    // Exact 0..95 raw ring <-> 0..119 wire position bijection (1 px wheel).
    for r in 0..<96 {
        let w = VpodWheelGeometry.wirePos(raw96: r)
        check(w >= 0 && w < 120 && (w * 96) / 120 == r, "wire mapping r=\(r) -> \(w)")
    }

    var out = ""
    let w = VpodTouchWheel()
    w.fixed = g
    w.area = CGRect(x: 0, y: 0, width: 400, height: 800)
    w.send = { out += String(decoding: $0.filter { $0 != 0 }, as: UTF8.self) }
    func expect(_ want: String, _ what: String) {
        check(out == want, "\(what): got \(out.debugDescription), want \(want.debugDescription)")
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

    // Clicks. Select alone is the '\n' tap; a sector tap is a fresh press
    // edge now and a release at the 85 ms minimum press width.
    w.began([(1, g.center)], time: 2); w.ended(1, time: 2.1)
    expect("\n", "select click")
    w.began([(1, at(90))], time: 3); w.ended(1, time: 3.1)
    expect("@1eF&", "next tap presses and lifts")
    w.tick(time: 3.2)
    expect("f", "sector tap holds the minimum press width")

    // Hold.
    w.began([(1, at(180))], time: 4)
    w.tick(time: 4.2); expect("@3c", "before hold")
    w.tick(time: 4.5); expect("P", "hold")
    w.moved(1, to: at(230), time: 5); expect("", "drift keeps hold")
    w.ended(1, time: 6); expect("p&", "hold released")

    // Combos: together, staggered, shared button, cancel.
    w.began([(1, at(0)), (2, g.center)], time: 7)
    expect("@00CM", "Menu+Select")
    check(w.heldButtons == [.select, .menu], "combo state")
    w.ended(1, time: 8); w.ended(2, time: 8)
    expect("mc&", "combo released")
    w.began([(1, g.center)], time: 9)
    w.began([(2, at(0)), (3, at(10))], time: 9.05)
    expect("CM", "shared button pressed once")
    w.cancel()
    expect("cm", "cancel releases")
    w.began([(1, g.center)], time: 10); w.cancel()
    expect("", "cancel never clicks")

    // Guest piezo click event payload decoding (12:12Z contract).
    let legacy = VpodPiezoHapticSpec.decode(11380)
    check(legacy.hz == 0 && abs(legacy.sharpness - 0.85) < 0.01 && legacy.continuousSeconds == 0, "legacy piezo")
    let stockClick = VpodPiezoHapticSpec.decode((500 << 16) | 1)
    check(stockClick.hz == 500 && stockClick.continuousSeconds == 0 && stockClick.sharpness > 0.3 && stockClick.sharpness < 0.4, "stock click piezo")
    let rbClick = VpodPiezoHapticSpec.decode((1250 << 16) | 0)
    check(rbClick.hz == 1250 && rbClick.sharpness > 0.6, "high-pitch piezo")
    let alertTone = VpodPiezoHapticSpec.decode((300 << 16) | 200)
    check(alertTone.continuousSeconds == 0.150, "alert tone cap")

    // Ring finger stays latched through the Select zone: no lift, no jump.
    w.began([(1, at(0))], time: 11)
    w.moved(1, to: g.center, time: 11.1)
    w.moved(1, to: at(180), time: 11.2)
    w.ended(1, time: 11.3)
    expect("@00&", "ring finger latched through the centre")

    // Other feels.
    w.feel = .absolute
    w.began([(1, at(0))], time: 12); w.moved(1, to: at(7), time: 12.1); w.moved(1, to: at(31), time: 12.2); w.ended(1, time: 12.3)
    expect("@00@02@0a&", "absolute")
    w.feel = .relative
    w.began([(1, at(0))], time: 13); w.moved(1, to: at(13), time: 13.1); w.ended(1, time: 13.2)
    expect("eee", "relative raw steps")
    w.feel = .stepped

    // Full surface: a corner of the deck is a button; its tap holds 85 ms.
    w.surface = CGRect(x: 0, y: 300, width: 400, height: 400)
    w.began([(1, CGPoint(x: 395, y: 480))], time: 14); w.ended(1, time: 14.1)
    check(out.hasPrefix("@") && out.contains("F") && out.hasSuffix("&"), "full surface corner presses Next (\(out))")
    w.tick(time: 14.2)
    check(out.hasSuffix("&f"), "full surface corner releases after min width (\(out))")
    out = ""
    w.surface = nil

    // Off the wheel.
    w.began([(1, CGPoint(x: 200, y: 150))], time: 20); w.ended(1, time: 20.1)
    expect("\n", "tap anywhere selects")
    w.began([(1, CGPoint(x: 5, y: 150))], time: 21); w.moved(1, to: CGPoint(x: 80, y: 155), time: 21.1); w.ended(1, time: 21.2)
    expect("Mm", "edge swipe is Menu")
    for dir in [1.0, -1.0] {
        w.floating = VpodFloatingWheelState()
        let c = VpodWheelGeometry(center: CGPoint(x: 200, y: 150), radius: 80)
        w.began([(1, c.point(angle: 0, radius: 60))], time: 30)
        for i in 1...20 { w.moved(1, to: c.point(angle: dir * Double(i) * 8, radius: 60), time: 30 + Double(i) * 0.02) }
        w.ended(1, time: 31)
        let pads = out.split(separator: "@").compactMap { Int($0.prefix(2), radix: 16) }
        check(pads.count >= 5, "floating circle scrolls (\(out))")
        let d = ((pads[1] - pads[0]) + 180) % 120 - 60
        check(Double(d) * dir > 0, "floating direction \(dir)")
        check(w.floating.isVisible && out.hasSuffix("&"), "floating wheel shown and lifted")
        out = ""
    }

    w.floating = VpodFloatingWheelState()
    w.began([(1, CGPoint(x: 200, y: 100))], time: 40)
    for i in 1...8 { w.moved(1, to: CGPoint(x: 200, y: 100 + 8 * i), time: 40 + Double(i) * 0.02) }
    check(out.hasPrefix("@1e@20@21@22@23"), "straight swipe scrolls in raw steps")
    out = ""
    w.tick(time: 41); check(out.hasPrefix("@"), "held swipe keeps scrolling")
    w.cancel(); out = ""

    // Layouts.
    let vFold = CGRect(x: 455.5, y: 0, width: 40, height: 669)
    let hFold = CGRect(x: 0, y: 455.5, width: 669, height: 40)
    let cases: [(String, CGRect, CGRect?, VpodLayout.Arrangement)] = [
        ("SE", CGRect(x: 0, y: 20, width: 375, height: 647), nil, .stacked),
        ("Pro Max", CGRect(x: 0, y: 62, width: 440, height: 860), nil, .stacked),
        ("SE landscape", CGRect(x: 0, y: 0, width: 667, height: 375), nil, .sideBySide),
        ("Duo closed", CGRect(x: 0, y: 0, width: 382, height: 644), nil, .stacked),
        ("Duo closed sideways", CGRect(x: 0, y: 0, width: 594, height: 432), nil, .sideBySide),
        ("Duo split", CGRect(x: 0, y: 0, width: 385, height: 635), nil, .stacked),
        ("Duo book", CGRect(x: 0, y: 0, width: 867, height: 635), vFold, .sideBySide),
        ("Duo laptop", CGRect(x: 0, y: 82, width: 669, height: 835), hFold, .stacked),
        ("iPad portrait", CGRect(x: 0, y: 24, width: 834, height: 1146), nil, .stacked),
        ("iPad landscape", CGRect(x: 0, y: 24, width: 1194, height: 810), nil, .sideBySide),
        ("iPad mini", CGRect(x: 0, y: 24, width: 744, height: 1085), nil, .stacked),
        ("iPad Split View", CGRect(x: 0, y: 24, width: 320, height: 1000), nil, .stacked),
        ("iPad Stage Manager", CGRect(x: 0, y: 28, width: 640, height: 680), nil, .stacked),
        ("tiny", CGRect(x: 0, y: 0, width: 320, height: 300), nil, .screenOnly),
    ]
    for (name, safe, fold, want) in cases {
        for fill in [false, true] {
            let l = VpodLayout.compute(safe: safe, fold: fold, fill: fill)
            check(l.arrangement == want, "\(name) arrangement \(l.arrangement)")
            var rects = [l.screen, l.toolbar]
            if let wh = l.wheel {
                check(wh.radius >= VpodLayout.minRadius, "\(name) wheel size")
                rects.append(CGRect(x: wh.center.x - wh.radius, y: wh.center.y - wh.radius, width: 2 * wh.radius, height: 2 * wh.radius))
            }
            for (i, r) in rects.enumerated() {
                check(safe.insetBy(dx: -0.5, dy: -0.5).contains(r), "\(name) rect \(i) inside safe area")
                if let f = fold { check(!r.intersects(f), "\(name) rect \(i) clear of fold") }
                for o in rects[(i + 1)...] { check(!r.intersects(o), "\(name) rect \(i) overlaps") }
            }
        }
    }
    let cam = CGRect(x: 300, y: 0, width: 100, height: 60)
    check(!VpodLayout.compute(safe: CGRect(x: 0, y: 0, width: 400, height: 800), occlusions: [cam]).toolbar.intersects(cam), "occlusion avoided")
}

/// Force Touch / Apple Pencil pressure wheel and the five-independent-buttons
/// contract: per-button press/release edges (guest-piezo-only haptics, no host
/// transients), minimum press widths, queued repeats, broad-press order,
/// shared holds, roll-click, scroll while held, rectangular Select zone, ring
/// latch through Select, clicker-off gate, Apple Pencil and the multitouch
/// fallback.
func runPressureWheelTests() {
    func check(_ ok: Bool, _ what: String) {
        if !ok { fputs("FAIL pressure wheel: \(what)\n", stderr); exit(1) }
    }
    let g = VpodWheelGeometry(center: CGPoint(x: 200, y: 500), radius: 112)
    func at(_ deg: Double) -> CGPoint { g.point(angle: deg, radius: 80) }
    let max3D = 6.67   // iPhone 6s maximumPossibleForce
    let maxPencil = 4.17
    check(VpodPressure(force: 3.0, maximum: max3D).normalized > 0.4, "normalize 3D Touch")
    check(VpodPressure(force: 3.0, maximum: 0).normalized == 0, "no pressure reports 0")

    // Rectangular Select hit zone: 31 x 42.5 pt at radius 112; drawn centre circular.
    check(g.button(g.center) == .select, "centre selects")
    check(g.button(CGPoint(x: 200, y: 500 - 41)) == .select, "above the circle still selects")
    check(g.button(CGPoint(x: 200, y: 500 + 42)) == .select, "below the circle still selects")
    check(g.button(CGPoint(x: 200, y: 500 + 43)) == .play, "1 pt below the rectangle is Play/Pause")
    check(g.button(CGPoint(x: 200, y: 500 - 43)) == .menu, "1 pt above the rectangle is Menu")
    check(g.button(CGPoint(x: 231, y: 500)) == .select, "inside the right edge selects")
    check(g.button(CGPoint(x: 232, y: 500)) == .next, "1 pt right of the rectangle is Next")
    check(g.button(CGPoint(x: 169, y: 500)) == .select, "inside the left edge selects")
    check(g.button(CGPoint(x: 168, y: 500)) == .previous, "1 pt left of the rectangle is Previous")
    check(g.button(CGPoint(x: 230, y: 542)) == .select, "bottom-right corner inside the rectangle selects")
    check(g.button(CGPoint(x: 236, y: 500)) == .next, "old circle right of the rectangle is Next")

    // Edge wire: minimum widths, queued repeat behind a pending release,
    // shared hold, and delayed releases in button order.
    do {
        var wire = VpodButtonWire()
        var o = ""
        func wsend(_ b: [UInt8]) { o += String(decoding: b, as: UTF8.self) }
        wsend(wire.press(.menu, time: 0))
        wsend(wire.release(.menu, time: 0.01))   // short tap: up waits to 0.085
        check(o == "M", "quick press sends down now (\(o))")
        wsend(wire.press(.menu, time: 0.03))     // repeat queued behind the release
        wsend(wire.release(.menu, time: 0.05))
        wsend(wire.tick(0.09))
        check(o == "Mm", "release fires at minimum width (\(o))")
        wsend(wire.tick(0.13))
        check(o == "MmM", "queued repeat presses after the release gap (\(o))")
        wsend(wire.tick(0.22))
        check(o == "MmMm", "queued repeat releases at its own minimum width (\(o))")
        check(!wire.hasPending, "wire drained")
        o = ""
        wsend(wire.press(.select, time: 1))
        wsend(wire.release(.select, time: 1.05))
        wsend(wire.press(.next, time: 1.1))
        wsend(wire.release(.next, time: 1.15))
        check(o == "CF", "two buttons down (\(o))")
        o = ""
        wsend(wire.tick(1.2))
        check(o == "f", "sector release fires at 85 ms before Select (\(o))")
        wsend(wire.tick(1.25))
        check(o == "fc", "Select release fires at 220 ms (\(o))")
        o = ""
        wsend(wire.press(.menu, time: 2))
        wsend(wire.press(.menu, time: 2.01))
        wsend(wire.release(.menu, time: 2.1))
        check(o == "M", "shared button pressed once (\(o))")
        wsend(wire.release(.menu, time: 2.2))
        check(o == "Mm", "shared button released when the last finger leaves (\(o))")
        o = ""
        wsend(wire.press(.menu, time: 3)); wsend(wire.press(.play, time: 3)); wsend(wire.press(.next, time: 3))
        wsend(wire.release(.play, time: 3.01)); wsend(wire.release(.menu, time: 3.01)); wsend(wire.release(.next, time: 3.01))
        check(o == "MPF", "three presses (\(o))")
        o = ""
        wsend(wire.tick(3.2))
        check(o == "mfp", "delayed releases fire in button order (\(o))")
        o = ""
        wsend(wire.press(.menu, time: 4))
        wsend(wire.release(.menu, time: 4.02))
        wsend(wire.tick(4.5))
        check(o == "Mm", "normal release after the minimum width (\(o))")
    }

    var out: [UInt8] = []
    let w = VpodTouchWheel()
    w.pressureEnabled = true
    w.fixed = g
    w.area = CGRect(x: 0, y: 0, width: 400, height: 800)
    w.send = { out += $0 }
    func expect(_ want: [UInt8], _ what: String) {
        check(out == want, "\(what): got \(out.debugDescription), want \(want.debugDescription)")
        out = []
    }
    func expectText(_ want: String, _ what: String) {
        let got = String(decoding: out.filter { $0 != 0 }, as: UTF8.self)
        check(got == want, "\(what): got \(got.debugDescription), want \(want.debugDescription)")
        out = []
    }

    // Pressure threshold and hysteresis: a light touch does nothing, a firm
    // press holds Menu, a mid pressure keeps it held, release drops it. No
    // host haptic: haptics come only from guest piezo pulses.
    w.began([(1, at(0))], time: 0)
    expectText("@00", "ring touch-down")
    w.pressure(1, force: 1.0, maximum: max3D, time: 0.05) // 0.15
    expect([], "below press threshold")
    w.pressure(1, force: 3.0, maximum: max3D, time: 0.10) // 0.45
    expect([UInt8(ascii: "M")], "Menu press")
    w.pressure(1, force: 1.7, maximum: max3D, time: 0.15) // 0.255, inside hysteresis
    expect([], "hysteresis keeps Menu held")
    w.pressure(1, force: 1.0, maximum: max3D, time: 0.20) // 0.15; held 0.10 s > 85 ms
    expect([UInt8(ascii: "m")], "Menu release")
    w.ended(1, time: 0.25)
    expectText("&", "lift after pressure release")

    // Pressure over the threshold on landing, release on lift.
    w.began([(1, at(90))], pressures: [1: VpodPressure(force: 3.0, maximum: max3D)], time: 1)
    expectText("@1eF", "Next pressed on landing")
    w.ended(1, time: 1.1)
    expectText("f&", "Next released on lift")

    // Select press/release use C/c; a release inside the 220 ms minimum width
    // waits for the next tick, and lifting after a pressure click never clicks twice.
    w.began([(1, g.center)], time: 2)
    expect([], "centre touch-down sends nothing")
    w.pressure(1, force: 3.0, maximum: max3D, time: 2.05)
    expect([UInt8(ascii: "C")], "Select press")
    w.pressure(1, force: 0.5, maximum: max3D, time: 2.10)
    expect([], "quick Select release waits for 220 ms minimum width")
    w.ended(1, time: 2.15)
    expect([], "lift after Select pressure click")
    w.tick(time: 2.30)
    expect([UInt8(ascii: "c")], "Select release fires at 220 ms")

    // A light tap still clicks on release on a Force Touch screen: Select alone
    // is the '\n' tap, a sector is a fresh press/release edge pair.
    w.began([(1, g.center)], time: 3)
    w.ended(1, time: 3.1)
    expect([VpodKeyByte.select, VpodKeyByte.release], "light tap clicks Select")
    w.began([(1, at(90))], time: 3.5)
    out = []
    w.ended(1, time: 3.6)
    expectText("F&", "light tap on Next presses and lifts")
    w.tick(time: 3.7)
    expect([UInt8(ascii: "f")], "Next tap release at 85 ms")

    // Two fingers land together without comboing; each presses its own
    // button, a third finger clicks Select while both are held (C/c, never
    // '\n'), and each release has its own edge.
    w.began([(1, at(0)), (2, at(90))], time: 4)
    expectText("@00", "two fingers land independently")
    w.pressure(1, force: 3.0, maximum: max3D, time: 4.05)
    expect([UInt8(ascii: "M")], "Menu down")
    w.pressure(2, force: 3.0, maximum: max3D, time: 4.10)
    expect([UInt8(ascii: "F")], "Next down while Menu held")
    check(w.heldButtons == [.menu, .next], "two buttons held")
    w.began([(3, g.center)], time: 4.15)
    expect([], "third finger lands")
    w.ended(3, time: 4.2)
    expect([UInt8(ascii: "C")], "Select click while Menu+Next held uses C")
    check(w.heldButtons == [.menu, .next], "held buttons stay down")
    w.tick(time: 4.5)
    expect([UInt8(ascii: "c")], "Select click release at 220 ms")
    w.pressure(1, force: 0, maximum: max3D, time: 4.6)
    expect([UInt8(ascii: "m")], "Menu release")
    w.pressure(2, force: 0, maximum: max3D, time: 4.65)
    expect([UInt8(ascii: "f")], "Next release")
    w.ended(1, time: 4.7)
    w.ended(2, time: 4.75)
    expectText("&", "lift")

    // Broad press: five fingers pressing at once emit their edges in button
    // order (Select, Menu, Next, Play/Pause, Previous).
    let broad = VpodTouchWheel()
    broad.pressureEnabled = true
    broad.fixed = g
    broad.area = CGRect(x: 0, y: 0, width: 400, height: 800)
    var bout = ""
    broad.send = { bout += String(decoding: $0.filter { $0 != 0 }, as: UTF8.self) }
    broad.began([(1, at(180)), (2, at(90)), (3, g.center), (4, at(0)), (5, at(270))],
                pressures: [1: VpodPressure(force: 3.0, maximum: max3D),
                            2: VpodPressure(force: 3.0, maximum: max3D),
                            3: VpodPressure(force: 3.0, maximum: max3D),
                            4: VpodPressure(force: 3.0, maximum: max3D),
                            5: VpodPressure(force: 3.0, maximum: max3D)], time: 0)
    check(bout.hasSuffix("CMFPB"), "broad press edges in button order (\(bout))")
    check(broad.heldButtons == [.select, .menu, .next, .play, .previous], "all five held")
    bout = ""
    broad.cancel()
    check(bout.hasPrefix("cmfpb"), "cancel releases all five in button order (\(bout))")

    // Rolling a pressed finger around the ring: the old button releases and
    // the next one presses (fresh edges), and the ring keeps scrolling.
    w.began([(1, at(0))], time: 5)
    expectText("@00", "roll touch-down")
    w.pressure(1, force: 3.0, maximum: max3D, time: 5.05)
    expect([UInt8(ascii: "M")], "roll starts on Menu")
    var rolled = ""
    for deg in stride(from: 10.0, through: 100.0, by: 10.0) {
        w.moved(1, to: at(deg), time: 5.05 + deg / 500)
        rolled += String(decoding: out.filter { $0 != 0 }, as: UTF8.self)
        out = []
    }
    check(rolled.contains("mF"), "rolling crosses Menu to Next (\(rolled))")
    check(rolled.filter { $0 == "@" }.count >= 10, "ring scrolls while pressed (\(rolled))")
    check(w.heldButtons == [.next], "Next held after rolling")
    w.pressure(1, force: 0, maximum: max3D, time: 6)
    expect([UInt8(ascii: "f")], "release Next after roll")
    w.ended(1, time: 6.1)
    expectText("&", "lift after roll")

    // Roll-click into the Select zone: the ring finger stays latched (no
    // lift), the sector releases and Select presses.
    w.began([(1, at(0))], time: 7)
    expectText("@00", "roll-into-Select touch-down")
    w.pressure(1, force: 3.0, maximum: max3D, time: 7.05)
    expect([UInt8(ascii: "M")], "Menu pressed")
    w.moved(1, to: at(50), time: 7.30)
    var rollOut = String(decoding: out.filter { $0 != 0 }, as: UTF8.self)
    out = []
    check(rollOut.contains("mF"), "roll Menu to Next (\(rollOut))")
    w.moved(1, to: g.center, time: 7.60)
    rollOut = String(decoding: out.filter { $0 != 0 }, as: UTF8.self)
    out = []
    check(rollOut.contains("fC") && !rollOut.contains("&"), "roll Next into Select, ring stays latched (\(rollOut))")
    check(w.heldButtons == [.select], "Select held by the rolled finger")
    w.ended(1, time: 7.90)
    expectText("c&", "Select release and lift")

    // Ring finger latched through Select keeps scrolling (no lift, smooth
    // angle across the zone) and a second finger clicks Select meanwhile.
    w.began([(1, at(0))], time: 8)
    expectText("@00", "latch touch-down")
    w.moved(1, to: at(30), time: 8.10)
    var latchOut = String(decoding: out.filter { $0 != 0 }, as: UTF8.self)
    out = []
    check(latchOut.hasPrefix("@"), "ring scrolls before the centre (\(latchOut))")
    w.moved(1, to: g.center, time: 8.20)
    w.moved(1, to: at(60), time: 8.30)
    latchOut = String(decoding: out.filter { $0 != 0 }, as: UTF8.self)
    out = []
    check(latchOut.hasPrefix("@") && !latchOut.contains("&"), "ring scrolls through Select without lifting (\(latchOut))")
    w.began([(2, g.center)], time: 8.40)
    w.ended(2, time: 8.45)
    let selTap = String(decoding: out.filter { $0 != 0 }, as: UTF8.self)
    out = []
    check(selTap == "C", "second finger clicks Select with C while ring latched (\(selTap))")
    w.tick(time: 8.70)
    expect([UInt8(ascii: "c")], "Select click release at 220 ms")
    w.ended(1, time: 8.80)
    expectText("&", "latched ring lifts once")

    // Lone finger landing on Select and sliding out to the ring becomes the
    // ring finger (no Select click).
    w.began([(1, g.center)], time: 9)
    expect([], "Select landing")
    w.moved(1, to: at(90), time: 9.1)
    expectText("@1e", "sliding out of Select becomes the ring finger")
    w.ended(1, time: 9.2)
    expectText("&", "ring finger lifts")

    // Clicker Off gate: ring scrolling stops and the latched ring lifts at
    // once; buttons still press and release; scrolling resumes when back on.
    w.began([(1, at(0))], time: 10)
    expectText("@00", "clicker gate touch-down")
    w.clickerOn = false
    expectText("&", "clicker off lifts the ring at once")
    w.moved(1, to: at(30), time: 10.1)
    expect([], "no scrolling while clicker off")
    w.pressure(1, force: 3.0, maximum: max3D, time: 10.2)
    expect([UInt8(ascii: "M")], "buttons still press while clicker off")
    w.pressure(1, force: 0, maximum: max3D, time: 10.4)
    expect([UInt8(ascii: "m")], "buttons still release while clicker off")
    w.clickerOn = true
    w.moved(1, to: at(60), time: 10.5)
    expectText("@13", "scrolling resumes with a fresh touch-down")
    w.moved(1, to: at(90), time: 10.6)
    check(out.filter { $0 == UInt8(ascii: "@") }.count >= 1, "ring steps resume while clicker back on")
    out = []
    w.ended(1, time: 10.7)
    expectText("&", "lift after resume")

    // The ring keeps scrolling while a button is held: Select pressed with
    // one finger, the ring dragged with another.
    w.began([(1, g.center)], time: 11)
    expect([], "Select finger lands")
    w.pressure(1, force: 3.0, maximum: max3D, time: 11.05)
    expect([UInt8(ascii: "C")], "Select held")
    w.began([(2, at(0))], time: 11.1)
    expect([], "ring finger lands while Select held")
    w.moved(2, to: at(12), time: 11.2)
    w.moved(2, to: at(24), time: 11.3)
    w.moved(2, to: at(36), time: 11.4)
    let scroll = String(decoding: out.filter { $0 != 0 }, as: UTF8.self)
    check(scroll.hasPrefix("@") && scroll.filter { $0 == "@" }.count >= 4, "ring scrolls with Select held (\(scroll))")
    out = []
    check(w.heldButtons == [.select], "Select stays held while scrolling")
    w.ended(2, time: 11.5)
    expect([], "ring finger lifts while Select held")
    w.ended(1, time: 11.6)
    expect([UInt8(ascii: "c"), VpodKeyByte.touchLift], "Select release and lift")

    // Light-touch rest-hold fallback still works on a Force Touch screen.
    w.began([(1, at(0))], time: 12)
    expectText("@00", "rest-hold touch-down")
    w.tick(time: 12.2)
    expect([], "before rest-hold delay")
    w.tick(time: 12.6)
    expect([UInt8(ascii: "M")], "rest-hold Menu")
    w.ended(1, time: 12.7)
    expectText("m&", "rest-hold release")

    // Multitouch fallback (no Force Touch): Select rest-held, a second finger
    // scrolls the ring while it stays held.
    let m = VpodTouchWheel()
    m.fixed = g
    m.area = CGRect(x: 0, y: 0, width: 400, height: 800)
    var mout = ""
    m.send = { mout += String(decoding: $0.filter { $0 != 0 }, as: UTF8.self) }
    m.began([(1, g.center)], time: 0)
    m.tick(time: 0.6)
    check(mout == "C", "rest-hold Select")
    mout = ""
    m.began([(2, at(0))], time: 0.7)
    m.moved(2, to: at(12), time: 0.8)
    m.moved(2, to: at(24), time: 0.9)
    check(mout.filter { $0 == "@" }.count >= 3 && m.heldButtons == [.select], "ring scrolls while Select rest-held (\(mout))")
    m.cancel()
    mout = ""

    // Regular multitouch (no Force Touch) chord presses on the wheel buttons:
    // fingers landing together or within the hold delay press every button
    // under them at once and release separately.
    m.began([(1, at(0)), (2, at(90))], time: 2)
    check(mout == "@00MF", "Menu+Next chord together (\(mout))")
    mout = ""
    check(m.heldButtons == [.menu, .next], "ring chord held")
    m.ended(1, time: 2.1)
    check(mout == "m", "Menu released while Next held")
    mout = ""
    m.ended(2, time: 2.2)
    check(mout == "f&", "Next released and lifted (\(mout))")
    mout = ""
    m.began([(1, at(0))], time: 3)
    mout = ""
    m.began([(2, at(180))], time: 3.05)
    check(mout == "MP", "staggered chord within hold delay (\(mout))")
    mout = ""
    check(m.heldButtons == [.menu, .play], "staggered chord held")
    m.cancel()
    mout = ""
    // A finger landing after a hold is independent: a tap clicks its button
    // while the held button stays down, and resting it holds a second button.
    m.began([(1, g.center)], time: 4)
    m.tick(time: 4.6)
    check(mout == "C", "Select rest-held (\(mout))")
    mout = ""
    m.began([(2, at(90))], time: 4.7)
    m.ended(2, time: 4.8)
    check(mout == "F" && m.heldButtons == [.select], "Next click while Select held (\(mout))")
    mout = ""
    m.tick(time: 4.9)
    check(mout == "f" && m.heldButtons == [.select], "Next tap release at 85 ms (\(mout))")
    mout = ""
    m.began([(3, at(90))], time: 5.0)
    m.tick(time: 5.6)
    check(mout == "F" && m.heldButtons == [.select, .next], "second button rest-held into a chord (\(mout))")
    mout = ""
    m.cancel()
    check(mout == "cf", "chord cancel releases both (\(mout))")
    mout = ""

    // Apple Pencil on iPad: finger touches stay multitouch, Pencil pressure
    // presses and releases buttons.
    let pen = VpodTouchWheel()
    pen.fixed = g
    pen.area = CGRect(x: 0, y: 0, width: 400, height: 800)
    var pout = ""
    pen.send = { pout += String(decoding: $0.filter { $0 != 0 }, as: UTF8.self) }
    pen.began([(1, at(270))], time: 0)
    check(pout == "@5a", "Pencil lands on Previous")
    pout = ""
    pen.pressure(1, force: 2.0, maximum: maxPencil, time: 0.05)
    check(pout == "B", "Pencil presses Previous")
    pout = ""
    pen.ended(1, time: 0.1)
    check(pout == "&", "Pencil lift holds Previous to minimum width (\(pout))")
    pen.tick(time: 0.2)
    check(pout == "&b", "Pencil releases Previous at 85 ms (\(pout))")

    // Left-edge back swipe is measured from the usable area's leading edge,
    // so a system vertical bar on the leading side does not hide it.
    let e = VpodTouchWheel()
    e.fixed = g
    e.area = CGRect(x: 44, y: 0, width: 356, height: 800)
    var eout = ""
    e.send = { eout += String(decoding: $0.filter { $0 != 0 }, as: UTF8.self) }
    e.began([(1, CGPoint(x: 50, y: 300))], time: 0)
    e.moved(1, to: CGPoint(x: 130, y: 302), time: 0.1)
    e.ended(1, time: 0.2)
    check(eout == "Mm", "edge swipe from safe-area leading edge is Menu")
}
