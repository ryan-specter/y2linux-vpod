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
    var taps: [VpodHaptic] = []
    let w = VpodTouchWheel()
    w.fixed = g
    w.area = CGRect(x: 0, y: 0, width: 400, height: 800)
    w.send = { out += String(decoding: $0.filter { $0 != 0 }, as: UTF8.self) }
    w.haptic = { taps.append($0) }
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
    check(taps.isEmpty, "no synthetic detent haptics")

    // Clicks.
    w.began([(1, g.center)], time: 2); w.ended(1, time: 2.1)
    expect("\n", "select click")
    w.began([(1, at(90))], time: 3); w.ended(1, time: 3.1)
    expect("@1eFf&", "next click")
    check(taps.isEmpty, "no synthetic click haptics")

    // Hold.
    w.began([(1, at(180))], time: 4)
    w.tick(time: 4.2); expect("@3c", "before hold")
    w.tick(time: 4.5); expect("P", "hold")
    w.moved(1, to: at(230), time: 5); expect("", "drift keeps hold")
    w.ended(1, time: 6); expect("p&", "hold released")

    // Combos: together, staggered, shared button, cancel.
    w.began([(1, at(0)), (2, g.center)], time: 7)
    expect("@00CM", "Menu+Select")
    check(w.heldButtons == [.select, .menu] && taps.isEmpty, "combo state")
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
    check(rbClick.hz == 1250 && rbClick.continuousSeconds == 0 && rbClick.sharpness > 0.6, "high-pitch piezo")
    let alertTone = VpodPiezoHapticSpec.decode((300 << 16) | 200)
    check(alertTone.continuousSeconds == 0.150, "alert tone cap")

    // Crossing the centre lifts and re-anchors.
    w.began([(1, at(0))], time: 11)
    w.moved(1, to: g.center, time: 11.1)
    w.moved(1, to: at(180), time: 11.2)
    w.ended(1, time: 11.3)
    expect("@00&@3c&", "centre crossing")

    // Other feels.
    w.feel = .absolute
    w.began([(1, at(0))], time: 12); w.moved(1, to: at(7), time: 12.1); w.moved(1, to: at(31), time: 12.2); w.ended(1, time: 12.3)
    expect("@00@02@0a&", "absolute")
    w.feel = .relative
    w.began([(1, at(0))], time: 13); w.moved(1, to: at(13), time: 13.1); w.ended(1, time: 13.2)
    expect("eee", "relative raw steps")
    w.feel = .stepped

    // Full surface: a corner of the deck is a button.
    w.surface = CGRect(x: 0, y: 300, width: 400, height: 400)
    w.began([(1, CGPoint(x: 395, y: 480))], time: 14); w.ended(1, time: 14.1)
    check(out.contains("Ff"), "full surface corner")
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

/// Force Touch / Apple Pencil pressure wheel: per-button press and release
/// bytes and haptics, hysteresis, multiple buttons, rolling, scroll while held,
/// and the multitouch fallback for phones without pressure.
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

    var out: [UInt8] = []
    var haps: [VpodHaptic] = []
    let w = VpodTouchWheel()
    w.pressureEnabled = true
    w.fixed = g
    w.area = CGRect(x: 0, y: 0, width: 400, height: 800)
    w.send = { out += $0 }
    w.haptic = { haps.append($0) }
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
    // press holds Menu, a mid pressure keeps it held, release drops it.
    w.began([(1, at(0))], time: 0)
    expectText("@00", "ring touch-down")
    w.pressure(1, force: 1.0, maximum: max3D, time: 0.05) // 0.15
    expect([], "below press threshold")
    check(haps.isEmpty, "no haptic below threshold")
    w.pressure(1, force: 3.0, maximum: max3D, time: 0.10) // 0.45
    expect([UInt8(ascii: "M")], "Menu press")
    check(haps == [.press(.menu)], "Menu press haptic")
    w.pressure(1, force: 1.7, maximum: max3D, time: 0.15) // 0.255, inside hysteresis
    expect([], "hysteresis keeps Menu held")
    w.pressure(1, force: 1.0, maximum: max3D, time: 0.20) // 0.15
    expect([UInt8(ascii: "m")], "Menu release")
    check(haps == [.press(.menu), .release(.menu)], "Menu release haptic")
    w.ended(1, time: 0.25)
    expectText("&", "lift after pressure release")
    check(haps.count == 2, "no extra haptic on lift")
    haps = []

    // Pressure already over the threshold on landing, release on lift.
    w.began([(1, at(90))], pressures: [1: VpodPressure(force: 3.0, maximum: max3D)], time: 1)
    expectText("@1eF", "Next pressed on landing")
    check(haps == [.press(.next)], "Next press haptic")
    w.ended(1, time: 1.1)
    expectText("f&", "Next released on lift")
    check(haps == [.press(.next), .release(.next)], "Next release haptic")
    haps = []

    // Select press and release use the raw Select bytes, and lifting after a
    // pressure click does not click a second time.
    w.began([(1, g.center)], time: 2)
    expect([], "centre touch-down sends nothing")
    w.pressure(1, force: 3.0, maximum: max3D, time: 2.05)
    expect([UInt8(ascii: "C")], "Select press")
    check(haps == [.press(.select)], "Select press haptic")
    w.pressure(1, force: 0.5, maximum: max3D, time: 2.10)
    expect([UInt8(ascii: "c")], "Select release")
    check(haps == [.press(.select), .release(.select)], "Select release haptic")
    w.ended(1, time: 2.15)
    expect([], "lift after Select pressure click")
    haps = []

    // A light tap still clicks on release on a Force Touch screen.
    w.began([(1, g.center)], time: 3)
    w.ended(1, time: 3.1)
    expect([VpodKeyByte.select, VpodKeyByte.release], "light tap clicks Select")
    check(haps.isEmpty, "tap click has no pressure haptic")

    // Two fingers land together without comboing; each presses its own
    // button, a third finger clicks Select while both are held, and each
    // release has its own haptic.
    w.began([(1, at(0)), (2, at(90))], time: 4)
    expectText("@00", "two fingers land independently")
    w.pressure(1, force: 3.0, maximum: max3D, time: 4.05)
    expect([UInt8(ascii: "M")], "Menu down")
    w.pressure(2, force: 3.0, maximum: max3D, time: 4.10)
    expect([UInt8(ascii: "F")], "Next down while Menu held")
    check(haps == [.press(.menu), .press(.next)], "multi-button press haptics")
    check(w.heldButtons == [.menu, .next], "two buttons held")
    w.began([(3, g.center)], time: 4.15)
    expect([], "third finger lands")
    w.ended(3, time: 4.2)
    expect([VpodKeyByte.select, VpodKeyByte.release], "Select click while Menu+Next held")
    check(w.heldButtons == [.menu, .next], "held buttons stay down")
    w.pressure(1, force: 0, maximum: max3D, time: 4.3)
    w.pressure(2, force: 0, maximum: max3D, time: 4.35)
    expectText("mf", "both release")
    check(haps == [.press(.menu), .press(.next), .release(.menu), .release(.next)], "per-button release haptics")
    w.ended(1, time: 4.4)
    w.ended(2, time: 4.5)
    expectText("&", "lift")
    haps = []

    // Rolling a pressed finger around the ring: the button under the finger
    // releases and the next one presses with haptics, and the ring keeps
    // scrolling the whole way.
    w.began([(1, at(0))], time: 5)
    expectText("@00", "roll touch-down")
    w.pressure(1, force: 3.0, maximum: max3D, time: 5.05)
    expect([UInt8(ascii: "M")], "roll starts on Menu")
    haps = []
    var rolled = ""
    for deg in stride(from: 10.0, through: 100.0, by: 10.0) {
        w.moved(1, to: at(deg), time: 5.1 + deg / 1000)
        rolled += String(decoding: out.filter { $0 != 0 }, as: UTF8.self)
        out = []
    }
    check(rolled.contains("mF"), "rolling crosses Menu to Next (\(rolled))")
    check(rolled.filter { $0 == "@" }.count >= 10, "ring scrolls while pressed (\(rolled))")
    check(w.heldButtons == [.next], "Next held after rolling")
    check(haps == [.release(.menu), .press(.next)], "roll release/press haptics")
    haps = []
    w.pressure(1, force: 0, maximum: max3D, time: 6)
    expect([UInt8(ascii: "f")], "release Next after roll")
    check(haps == [.release(.next)], "release haptic after roll")
    w.ended(1, time: 6.1)
    expectText("&", "lift after roll")
    haps = []

    // The ring keeps scrolling while a button is held: Select pressed with
    // one finger, the ring dragged with another.
    w.began([(1, g.center)], time: 7)
    expect([], "Select finger lands")
    w.pressure(1, force: 3.0, maximum: max3D, time: 7.05)
    expect([UInt8(ascii: "C")], "Select held")
    check(haps == [.press(.select)], "Select press haptic")
    haps = []
    w.began([(2, at(0))], time: 7.1)
    expect([], "ring finger lands while Select held")
    w.moved(2, to: at(12), time: 7.2)
    w.moved(2, to: at(24), time: 7.3)
    w.moved(2, to: at(36), time: 7.4)
    let scroll = String(decoding: out.filter { $0 != 0 }, as: UTF8.self)
    check(scroll.hasPrefix("@") && scroll.filter { $0 == "@" }.count >= 4, "ring scrolls with Select held (\(scroll))")
    out = []
    check(w.heldButtons == [.select], "Select stays held while scrolling")
    check(haps.isEmpty, "no extra button haptics while scrolling")
    w.ended(2, time: 7.5)
    expect([], "ring finger lifts while Select held")
    w.ended(1, time: 7.6)
    expect([UInt8(ascii: "c"), VpodKeyByte.touchLift], "Select release and lift")
    check(haps == [.release(.select)], "Select release haptic")
    haps = []

    // Light-touch rest-hold fallback still works on a Force Touch screen.
    w.began([(1, at(0))], time: 8)
    expectText("@00", "rest-hold touch-down")
    w.tick(time: 8.2)
    expect([], "before rest-hold delay")
    w.tick(time: 8.6)
    expect([UInt8(ascii: "M")], "rest-hold Menu")
    w.ended(1, time: 8.7)
    expectText("m&", "rest-hold release")
    check(haps.isEmpty, "rest-hold has no pressure haptic")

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
    check(mout == "Ff" && m.heldButtons == [.select], "Next clicks while Select held (\(mout))")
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
    var phaps: [VpodHaptic] = []
    pen.send = { pout += String(decoding: $0.filter { $0 != 0 }, as: UTF8.self) }
    pen.haptic = { phaps.append($0) }
    pen.began([(1, at(270))], time: 0)
    check(pout == "@5a", "Pencil lands on Previous")
    pout = ""
    pen.pressure(1, force: 2.0, maximum: maxPencil, time: 0.05)
    check(pout == "B" && phaps == [.press(.previous)], "Pencil presses Previous")
    pout = ""
    pen.ended(1, time: 0.1)
    check(pout.hasPrefix("b") && phaps == [.press(.previous), .release(.previous)], "Pencil releases Previous")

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
