// test-toolbar-drag.swift: drives the toolbar firmware-name handle with
// synthesized mouse events and checks click-vs-drag discrimination. Run
// through test-toolbar-drag.sh. It never enters a real window drag loop.

import Cocoa

let isStoreBuild = false

var failures = 0
func check(_ cond: Bool, _ what: String) {
    if cond { print("ok   \(what)") } else { print("FAIL \(what)"); failures += 1 }
}

final class ActionRecorder: NSObject {
    var system = 0
    var other = 0
    @objc func systemFired(_ sender: Any?) { system += 1 }
    @objc func otherFired(_ sender: Any?) { other += 1 }
}

_ = NSApplication.shared

let recorder = ActionRecorder()
let win = NSWindow(contentRect: NSRect(x: 120, y: 120, width: windowW, height: windowH),
                   styleMask: [.borderless], backing: .buffered, defer: false)
let barRect = NSRect(x: simPadX, y: simPadBottom + chassisH + barChassisGap, width: chassisW, height: topBarH)
let bar = SimulatorTopBar(frame: barRect, target: recorder,
                          closeAction: #selector(ActionRecorder.otherFired(_:)),
                          minAction: #selector(ActionRecorder.otherFired(_:)),
                          systemAction: #selector(ActionRecorder.systemFired(_:)),
                          getMoreAction: #selector(ActionRecorder.otherFired(_:)),
                          audioAction: #selector(ActionRecorder.otherFired(_:)),
                          driveAction: #selector(ActionRecorder.otherFired(_:)),
                          settingsAction: #selector(ActionRecorder.otherFired(_:)))
let root = NSView(frame: NSRect(x: 0, y: 0, width: windowW, height: windowH))
win.contentView = root
root.addSubview(bar)

let handle = bar.systemBtn
check(handle is FirmwareHandleButton, "toolbar firmware pill is the drag-handle button")
check(handle.frame == NSRect(x: 128, y: 7, width: 133, height: 24), "pill keeps its toolbar slot")
check(handle.acceptsFirstMouse(for: nil), "first click on an inactive window works")
check(FirmwareHandleButton.handleCursor == .openHand, "handle shows the open-hand cursor")

bar.update(system: .reprise, mode: .performance, muted: false, playing: false, mounted: false,
           holdOn: false, getMoreAvailable: true, capture: nil)
check(handle.toolTip?.contains("drag to move") == true, "tooltip names the drag affordance")
check(handle.title == "iPod Classic", "pill still names the firmware")

var dragEvents: [NSEvent] = []
handle.beginWindowDrag = { dragEvents.append($0) }

let center = handle.convert(NSPoint(x: handle.bounds.midX, y: handle.bounds.midY), to: nil)
func event(_ type: NSEvent.EventType, at p: NSPoint) -> NSEvent {
    NSEvent.mouseEvent(with: type, location: p, modifierFlags: [], timestamp: 0,
                       windowNumber: win.windowNumber, context: nil, eventNumber: 0,
                       clickCount: 1, pressure: 1)!
}
let idleFill = FirmwareHandleButton.idleFill.cgColor
let hoverFill = FirmwareHandleButton.hoverFill.cgColor
let pressedFill = FirmwareHandleButton.pressedFill.cgColor
func fillIs(_ want: CGColor) -> Bool {
    guard let got = handle.layer?.backgroundColor else { return false }
    return got == want
}

handle.mouseEntered(with: event(.mouseMoved, at: center))
check(fillIs(hoverFill), "hover lightens the pill")
handle.mouseExited(with: event(.mouseMoved, at: center))
check(fillIs(idleFill), "leaving the pill restores the idle fill")

// 1. Plain click: press and release with no movement opens the firmware menu.
handle.mouseDown(with: event(.leftMouseDown, at: center))
check(fillIs(pressedFill), "press shows the pressed state")
handle.mouseUp(with: event(.leftMouseUp, at: center))
check(recorder.system == 1, "click opens the firmware menu once")
check(recorder.other == 0 && dragEvents.isEmpty, "click starts no drag and no other action")
check(fillIs(hoverFill), "release restores the hover fill while the pointer is over the pill")

// 2. Sub-threshold jitter is still a click.
handle.mouseDown(with: event(.leftMouseDown, at: center))
handle.mouseDragged(with: event(.leftMouseDragged, at: NSPoint(x: center.x + 2, y: center.y)))
check(dragEvents.isEmpty && fillIs(pressedFill), "2 pt of jitter stays a press")
handle.mouseUp(with: event(.leftMouseUp, at: NSPoint(x: center.x + 2, y: center.y)))
check(recorder.system == 2 && dragEvents.isEmpty, "jitter below the threshold still clicks")

// 3. Reaching the threshold hands the original mouse-down to the window drag.
recorder.system = 0
let down = event(.leftMouseDown, at: center)
handle.mouseDown(with: down)
handle.mouseDragged(with: event(.leftMouseDragged, at: NSPoint(x: center.x + 3, y: center.y)))
check(dragEvents.count == 1 && dragEvents.first === down,
      "3 pt drag hands the original mouse-down to the window drag")
check(fillIs(hoverFill), "press state clears as the window drag takes over")
handle.mouseDragged(with: event(.leftMouseDragged, at: NSPoint(x: center.x + 40, y: center.y + 25)))
check(dragEvents.count == 1, "further motion does not restart the drag")
handle.mouseUp(with: event(.leftMouseUp, at: NSPoint(x: center.x + 40, y: center.y + 25)))
check(recorder.system == 0 && recorder.other == 0, "a drag never opens the firmware menu")

// 4. State resets: a drag whose mouseUp never arrives (the Window Server
// drag swallows it) still lets the next click work.
let down2 = event(.leftMouseDown, at: center)
handle.mouseDown(with: down2)
handle.mouseDragged(with: event(.leftMouseDragged, at: NSPoint(x: center.x, y: center.y + 3)))
check(dragEvents.count == 2 && dragEvents.last === down2, "vertical drag also moves the window")
handle.mouseDown(with: event(.leftMouseDown, at: center))
handle.mouseUp(with: event(.leftMouseUp, at: center))
check(recorder.system == 1, "click works again after a drag whose mouseUp never arrived")

// 5. Releasing outside the pill after sub-threshold motion cancels the click.
let outside = handle.convert(NSPoint(x: -20, y: -20), to: nil)
handle.mouseDown(with: event(.leftMouseDown, at: center))
handle.mouseDragged(with: event(.leftMouseDragged, at: NSPoint(x: center.x + 1, y: center.y + 1)))
handle.mouseUp(with: event(.leftMouseUp, at: outside))
check(recorder.system == 1, "releasing outside the pill cancels the click")

// 6. Keyboard / accessibility activation still goes through the button action.
handle.performClick(nil)
check(recorder.system == 2, "keyboard activation keeps the button action")

// 7. Stray drag or release without a press does nothing.
handle.mouseDragged(with: event(.leftMouseDragged, at: NSPoint(x: center.x + 30, y: center.y)))
handle.mouseUp(with: event(.leftMouseUp, at: center))
check(dragEvents.count == 2 && recorder.system == 2, "stray motion or release without a press is ignored")

// 8. The bar's empty-area drag is untouched by the handle.
let barPoint = NSPoint(x: barRect.midX, y: barRect.midY)
let before = win.frame.origin
bar.mouseDown(with: event(.leftMouseDown, at: barPoint))
bar.mouseDragged(with: event(.leftMouseDragged, at: NSPoint(x: barPoint.x + 15, y: barPoint.y + 9)))
bar.mouseUp(with: event(.leftMouseUp, at: NSPoint(x: barPoint.x + 15, y: barPoint.y + 9)))
check(win.frame.origin.x == before.x + 15 && win.frame.origin.y == before.y + 9,
      "dragging the bar background still moves the window")

if failures > 0 {
    print("test-toolbar-drag: FAIL (\(failures))")
    exit(1)
}
print("test-toolbar-drag: PASS")
