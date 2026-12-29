// vPod for macOS: a native iPod Classic front end over the production runner.
//
// The runner boots the tracked Classic firmware body on the same S5L8702
// machine used on the player. It sends each present as 320x240 RGB565 over
// frames.fifo. This app shows those frames inside an iPod Classic shell, turns
// the wheel and keys into the runner's key stream, and keeps the guest as the
// only source of the pixels on screen.

import Cocoa
import CoreGraphics

let screenW = 320
let screenH = 240
let contentW: CGFloat = 460
let contentH: CGFloat = 760

func env(_ name: String, _ fallback: String) -> String {
    ProcessInfo.processInfo.environment[name].flatMap { $0.isEmpty ? nil : $0 } ?? fallback
}

final class RunnerLink {
    private let process = Process()
    private let input = Pipe()
    private let logHandle: FileHandle?
    private let logPath: String
    private let fifoPath: String
    private let stamp = String(Int(Date().timeIntervalSince1970))
    private let lock = NSLock()
    private var started = false
    private var readerStarted = false
    var onFrame: ((CGImage) -> Void)?
    var onExit: ((Int32) -> Void)?
    var onStatus: ((String) -> Void)?

    init() {
        let root = env("VPOD_ROOT", FileManager.default.currentDirectoryPath)
        let tmp = env("VPOD_RUNNER_TMP", "/tmp/vpod-mac-\(getpid())/")
        try? FileManager.default.createDirectory(atPath: tmp, withIntermediateDirectories: true)
        fifoPath = tmp + "frames.fifo"
        logPath = tmp + "runner.log"
        unlink(fifoPath)
        FileManager.default.createFile(atPath: logPath, contents: nil)
        logHandle = try? FileHandle(forWritingTo: URL(fileURLWithPath: logPath))

        let runner = env("VPOD_RUNNER", root + "/platform/macos/.build/runner-host")
        let body = env("VPOD_BODY", root + "/firmware/guest/classic-2.0.5/reprise.bin")
        let disk = env("VPOD_DISK", root + "/platform/macos/.build/disk.img")
        process.executableURL = URL(fileURLWithPath: runner)
        process.arguments = [body, disk]
        process.currentDirectoryURL = URL(fileURLWithPath: root)
        process.standardInput = input
        process.standardOutput = logHandle ?? FileHandle.nullDevice
        process.standardError = logHandle ?? FileHandle.nullDevice
        var e = ProcessInfo.processInfo.environment
        e["RUNNER_TMP"] = tmp
        e["FRAMES_FIFO"] = fifoPath
        e["VPOD_MACHINE"] = "classic"
        e["VPOD_CLASSIC_RAM_MB"] = e["VPOD_CLASSIC_RAM_MB"] ?? "96"
        e["VPOD_USB_VBUS"] = e["VPOD_USB_VBUS"] ?? "1"
        process.environment = e
        process.terminationHandler = { [weak self] p in
            DispatchQueue.main.async { self?.onExit?(p.terminationStatus) }
        }
    }

    deinit {
        if process.isRunning { process.terminate() }
        try? logHandle?.close()
    }

    func start() {
        lock.lock()
        defer { lock.unlock() }
        guard !started else { return }
        started = true
        do {
            try process.run()
        } catch {
            onStatus?("Cannot start runner: \(error.localizedDescription)")
            return
        }
        onStatus?("Booting Classic firmware…")
        DispatchQueue.global(qos: .userInitiated).async { [weak self] in self?.readFrames() }
    }

    private func readFrames() {
        var fd: Int32 = -1
        while fd < 0 {
            if !process.isRunning { return }
            fd = open(fifoPath, O_RDONLY)
            if fd < 0 { usleep(50_000) }
        }
        defer { close(fd) }
        var header = [UInt8](repeating: 0, count: 16)
        var payload = [UInt8](repeating: 0, count: screenW * screenH * 2)
        func readFully(_ buf: inout [UInt8], _ count: Int) -> Bool {
            var got = 0
            while got < count {
                let n = buf.withUnsafeMutableBytes { raw -> Int in
                    read(fd, raw.baseAddress!.advanced(by: got), count - got)
                }
                if n <= 0 {
                    if n < 0 && errno == EINTR { continue }
                    return false
                }
                got += n
            }
            return true
        }
        while process.isRunning || fd >= 0 {
            guard readFully(&header, 16) else { return }
            let magic = UInt32(header[0]) | UInt32(header[1]) << 8
                | UInt32(header[2]) << 16 | UInt32(header[3]) << 24
            if magic == 0x31455049 { // "IPE1" event: header only
                continue
            }
            guard magic == 0x31465049 else { continue } // "IPF1"
            let count = screenW * screenH * 2
            guard readFully(&payload, count) else { return }
            guard let image = makeImage(payload) else { continue }
            DispatchQueue.main.async { [weak self] in
                self?.onStatus?("Classic UI · 320×240 · live")
                self?.onFrame?(image)
            }
        }
    }

    private func makeImage(_ payload: [UInt8]) -> CGImage? {
        var rgba = [UInt8](repeating: 0, count: screenW * screenH * 4)
        for i in 0..<(screenW * screenH) {
            let v = UInt16(payload[i * 2]) | UInt16(payload[i * 2 + 1]) << 8
            let r5 = (v >> 11) & 31
            let g6 = (v >> 5) & 63
            let b5 = v & 31
            rgba[i * 4] = UInt8((r5 << 3) | (r5 >> 2))
            rgba[i * 4 + 1] = UInt8((g6 << 2) | (g6 >> 4))
            rgba[i * 4 + 2] = UInt8((b5 << 3) | (b5 >> 2))
            rgba[i * 4 + 3] = 255
        }
        guard let provider = CGDataProvider(data: Data(rgba) as CFData) else { return nil }
        return CGImage(width: screenW, height: screenH, bitsPerComponent: 8, bitsPerPixel: 32,
                       bytesPerRow: screenW * 4, space: CGColorSpaceCreateDeviceRGB(),
                       bitmapInfo: CGBitmapInfo(rawValue: CGImageAlphaInfo.noneSkipLast.rawValue),
                       provider: provider, decode: nil, shouldInterpolate: false,
                       intent: .defaultIntent)
    }

    func send(_ byte: UInt8) {
        lock.lock()
        defer { lock.unlock() }
        guard process.isRunning else { return }
        var b = byte
        withUnsafeBytes(of: &b) { input.fileHandleForWriting.write(Data($0)) }
    }

    func press(_ bytes: String, releaseDelay: Double = 0.09) {
        let down = Array(bytes.utf8)
        for b in down { send(b) }
        let up: [UInt8] = down.map { b in
            if b >= 65 && b <= 90 { return b + 32 }
            if b == 10 { return 0 }
            return 0
        }
        guard releaseDelay >= 0 else { return }
        DispatchQueue.main.asyncAfter(deadline: .now() + releaseDelay) { [weak self] in
            for b in up { self?.send(b) }
        }
    }

    func stop() {
        lock.lock()
        let running = process.isRunning
        lock.unlock()
        if running {
            process.terminate()
            DispatchQueue.global().asyncAfter(deadline: .now() + 1.0) { [process] in
                if process.isRunning { kill(process.processIdentifier, SIGKILL) }
            }
        }
    }
}

final class VpodView: NSView {
    let link: RunnerLink
    var panelImage: CGImage?
    var statusText = "Starting vPod…"
    var running = true

    private let bodyRect: NSRect
    private let screenRect: NSRect
    private let wheelCenter: NSPoint
    private let wheelRadius: CGFloat = 116
    private let centerRadius: CGFloat = 41
    private var dragLastAngle: CGFloat?
    private var dragAccum: CGFloat = 0
    private var dragMoved = false
    private var dragStartSector = 0
    private var highlightedSector = 0
    private var dragTouchAngle: CGFloat?
    private var scrollAccum: CGFloat = 0

    override init(frame frameRect: NSRect) {
        link = RunnerLink()
        bodyRect = NSRect(x: 40, y: 58, width: contentW - 80, height: 654)
        screenRect = NSRect(x: 70, y: bodyRect.maxY - 276, width: 320, height: 240)
        wheelCenter = NSPoint(x: contentW / 2, y: 210)
        super.init(frame: frameRect)
    }

    required init?(coder: NSCoder) { fatalError() }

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
        // 1 top/menu, 2 right/next, 3 bottom/play, 4 left/previous
        let a = angle(p) * 180 / .pi
        if a >= 45 && a < 135 { return 1 }
        if a >= -45 && a < 45 { return 2 }
        if a >= -135 && a < -45 { return 3 }
        return 4
    }

    override func mouseDown(with event: NSEvent) {
        let p = convert(event.locationInWindow, from: nil)
        let d = hypot(p.x - wheelCenter.x, p.y - wheelCenter.y)
        highlightedSector = 0
        dragTouchAngle = nil
        if d <= wheelRadius {
            dragLastAngle = angle(p)
            dragAccum = 0
            dragMoved = false
            if d > centerRadius { dragStartSector = sector(p); highlightedSector = dragStartSector }
            needsDisplay = true
        }
    }

    override func mouseDragged(with event: NSEvent) {
        guard let last = dragLastAngle else { return }
        let p = convert(event.locationInWindow, from: nil)
        let a = angle(p)
        let delta = normalize(last - a) // clockwise drag gives a positive step
        dragLastAngle = a
        dragAccum += delta * 180 / .pi
        dragTouchAngle = a
        let step: CGFloat = 22
        while abs(dragAccum) >= step {
            let dir: CGFloat = dragAccum > 0 ? 1 : -1
            link.send(dir > 0 ? UInt8(ascii: "e") : UInt8(ascii: "q"))
            dragAccum -= dir * step
            dragMoved = true
            highlightedSector = 0
        }
        needsDisplay = true
    }

    override func mouseUp(with event: NSEvent) {
        defer {
            dragLastAngle = nil
            dragTouchAngle = nil
            highlightedSector = 0
            needsDisplay = true
        }
        guard let last = dragLastAngle else { return }
        let p = convert(event.locationInWindow, from: nil)
        let d = hypot(p.x - wheelCenter.x, p.y - wheelCenter.y)
        if !dragMoved && d <= wheelRadius {
            if d <= centerRadius {
                link.press("\n", releaseDelay: 0.05)
            } else {
                switch dragStartSector {
                case 1: link.press("M", releaseDelay: 0.085)
                case 2: link.press("F", releaseDelay: 0.085)
                case 3: link.press("P", releaseDelay: 0.085)
                default: link.press("B", releaseDelay: 0.085)
                }
            }
        } else if abs(normalize(angle(p) - last)) > 0.2 {
            _ = dragTouchAngle
        }
    }

    override func scrollWheel(with event: NSEvent) {
        scrollAccum += event.scrollingDeltaY
        let step: CGFloat = 10
        while abs(scrollAccum) >= step {
            let down = scrollAccum < 0
            link.send(down ? UInt8(ascii: "e") : UInt8(ascii: "q"))
            scrollAccum -= (down ? -1 : 1) * step
        }
    }

    override func keyDown(with event: NSEvent) {
        if event.modifierFlags.contains(.command) {
            if event.charactersIgnoringModifiers?.lowercased() == "q" {
                NSApp.terminate(nil)
                return
            }
        }
        if event.isARepeat {
            switch event.keyCode {
            case 13, 126: link.send(UInt8(ascii: "q")); return
            case 1, 125: link.send(UInt8(ascii: "e")); return
            default: break
            }
        }
        switch event.keyCode {
        case 13, 126: link.send(UInt8(ascii: "q"))      // W / Up: wheel up
        case 1, 125: link.send(UInt8(ascii: "e"))       // S / Down: wheel down
        case 0, 123: link.press("B", releaseDelay: 0.085) // A / Left: previous
        case 2, 124: link.press("F", releaseDelay: 0.085) // D / Right: next
        case 36, 76: link.press("\n", releaseDelay: 0.06) // Enter: select
        case 49: link.press("P", releaseDelay: 0.085)   // Space: play/pause
        case 51, 53, 117: link.press("M", releaseDelay: 0.085) // Backspace / Esc: back (Menu)
        default:
            if let s = event.charactersIgnoringModifiers?.lowercased() {
                switch s {
                case "w": link.send(UInt8(ascii: "q"))
                case "s": link.send(UInt8(ascii: "e"))
                case "a": link.press("B", releaseDelay: 0.085)
                case "d": link.press("F", releaseDelay: 0.085)
                case "\r", "\n": link.press("\n", releaseDelay: 0.06)
                case "\u{7f}": link.press("M", releaseDelay: 0.085)
                default: super.keyDown(with: event)
                }
            } else {
                super.keyDown(with: event)
            }
        }
    }

    override func draw(_ dirtyRect: NSRect) {
        guard let ctx = NSGraphicsContext.current?.cgContext else { return }
        ctx.setFillColor(NSColor(calibratedRed: 0.065, green: 0.075, blue: 0.09, alpha: 1).cgColor)
        ctx.fill(bounds)

        // Soft glow behind the device.
        let glow = CGGradient(colorsSpace: CGColorSpaceCreateDeviceRGB(),
                              colors: [NSColor(white: 0.26, alpha: 0.32).cgColor,
                                       NSColor(white: 0.1, alpha: 0).cgColor] as CFArray,
                              locations: [0, 1])!
        ctx.drawRadialGradient(glow, startCenter: CGPoint(x: contentW / 2, y: 390),
                               startRadius: 30, endCenter: CGPoint(x: contentW / 2, y: 390),
                               endRadius: 390, options: [])

        // Body with shadow.
        ctx.saveGState()
        ctx.setShadow(offset: CGSize(width: 0, height: -12), blur: 28,
                      color: NSColor(white: 0, alpha: 0.55).cgColor)
        let body = CGPath(roundedRect: bodyRect, cornerWidth: 54, cornerHeight: 54, transform: nil)
        ctx.addPath(body)
        ctx.clip()
        let bodyGrad = CGGradient(colorsSpace: CGColorSpaceCreateDeviceRGB(),
                                  colors: [NSColor(calibratedWhite: 0.97, alpha: 1).cgColor,
                                           NSColor(calibratedWhite: 0.86, alpha: 1).cgColor,
                                           NSColor(calibratedWhite: 0.80, alpha: 1).cgColor] as CFArray,
                                  locations: [0, 0.55, 1])!
        ctx.drawLinearGradient(bodyGrad, start: CGPoint(x: bodyRect.minX, y: bodyRect.maxY),
                               end: CGPoint(x: bodyRect.maxX, y: bodyRect.minY), options: [])
        ctx.restoreGState()

        // Body edge.
        ctx.addPath(body)
        ctx.setStrokeColor(NSColor(calibratedWhite: 0.58, alpha: 1).cgColor)
        ctx.setLineWidth(1.5)
        ctx.strokePath()
        let inner = CGPath(roundedRect: bodyRect.insetBy(dx: 3, dy: 3), cornerWidth: 51, cornerHeight: 51, transform: nil)
        ctx.addPath(inner)
        ctx.setStrokeColor(NSColor(white: 1, alpha: 0.55).cgColor)
        ctx.setLineWidth(1)
        ctx.strokePath()

        // Screen bezel and panel.
        let bezel = screenRect.insetBy(dx: -7, dy: -7)
        let bezelPath = CGPath(roundedRect: bezel, cornerWidth: 8, cornerHeight: 8, transform: nil)
        ctx.addPath(bezelPath)
        ctx.setFillColor(NSColor(calibratedWhite: 0.10, alpha: 1).cgColor)
        ctx.fillPath()
        ctx.addPath(bezelPath)
        ctx.setStrokeColor(NSColor(calibratedWhite: 0.02, alpha: 1).cgColor)
        ctx.setLineWidth(1)
        ctx.strokePath()
        ctx.setFillColor(NSColor.black.cgColor)
        ctx.fill(screenRect)
        if let panelImage {
            ctx.saveGState()
            ctx.interpolationQuality = .none
            ctx.draw(panelImage, in: screenRect)
            ctx.restoreGState()
            // Glass highlight.
            let sheen = CGGradient(colorsSpace: CGColorSpaceCreateDeviceRGB(),
                                   colors: [NSColor(white: 1, alpha: 0.10).cgColor,
                                            NSColor(white: 1, alpha: 0).cgColor] as CFArray,
                                   locations: [0, 1])!
            ctx.saveGState()
            ctx.clip(to: screenRect)
            ctx.drawLinearGradient(sheen, start: CGPoint(x: screenRect.minX, y: screenRect.maxY),
                                   end: CGPoint(x: screenRect.midX, y: screenRect.midY), options: [])
            ctx.restoreGState()
        } else {
            let paragraph = NSMutableParagraphStyle()
            paragraph.alignment = .center
            let attrs: [NSAttributedString.Key: Any] = [
                .font: NSFont.systemFont(ofSize: 13, weight: .medium),
                .foregroundColor: NSColor(calibratedWhite: 0.62, alpha: 1),
                .paragraphStyle: paragraph
            ]
            let text = running ? "Starting iPod Classic…" : "Runner stopped"
            NSAttributedString(string: text, attributes: attrs)
                .draw(in: NSRect(x: screenRect.minX + 12, y: screenRect.midY - 10,
                                 width: screenRect.width - 24, height: 22))
            let attrs2: [NSAttributedString.Key: Any] = [
                .font: NSFont.systemFont(ofSize: 10, weight: .regular),
                .foregroundColor: NSColor(calibratedWhite: 0.42, alpha: 1),
                .paragraphStyle: paragraph
            ]
            NSAttributedString(string: "320 × 240 panel", attributes: attrs2)
                .draw(in: NSRect(x: screenRect.minX + 12, y: screenRect.midY - 30,
                                 width: screenRect.width - 24, height: 16))
        }

        // Click wheel: outer ring.
        let outerRect = NSRect(x: wheelCenter.x - wheelRadius, y: wheelCenter.y - wheelRadius,
                               width: wheelRadius * 2, height: wheelRadius * 2)
        ctx.saveGState()
        ctx.setShadow(offset: CGSize(width: 0, height: -2), blur: 7,
                      color: NSColor(white: 0, alpha: 0.24).cgColor)
        ctx.setFillColor(NSColor(calibratedWhite: 0.90, alpha: 1).cgColor)
        ctx.fillEllipse(in: outerRect)
        ctx.restoreGState()
        ctx.saveGState()
        ctx.addEllipse(in: outerRect)
        ctx.clip()
        let ringGrad = CGGradient(colorsSpace: CGColorSpaceCreateDeviceRGB(),
                                  colors: [NSColor(calibratedWhite: 0.98, alpha: 1).cgColor,
                                           NSColor(calibratedWhite: 0.87, alpha: 1).cgColor,
                                           NSColor(calibratedWhite: 0.78, alpha: 1).cgColor] as CFArray,
                                  locations: [0, 0.55, 1])!
        ctx.drawLinearGradient(ringGrad, start: CGPoint(x: outerRect.minX, y: outerRect.maxY),
                               end: CGPoint(x: outerRect.maxX, y: outerRect.minY), options: [])
        ctx.restoreGState()

        // Highlighted sector or drag marker.
        if highlightedSector != 0 {
            let start: CGFloat
            let end: CGFloat
            switch highlightedSector {
            case 1: start = 45; end = 135
            case 2: start = -45; end = 45
            case 3: start = -135; end = -45
            default: start = 135; end = 225
            }
            ctx.saveGState()
            ctx.addEllipse(in: outerRect)
            ctx.clip()
            ctx.move(to: wheelCenter)
            ctx.addArc(center: wheelCenter, radius: wheelRadius, startAngle: start * .pi / 180,
                       endAngle: end * .pi / 180, clockwise: false)
            ctx.closePath()
            ctx.setFillColor(NSColor(calibratedRed: 0.11, green: 0.45, blue: 0.92, alpha: 0.22).cgColor)
            ctx.fillPath()
            ctx.restoreGState()
        }
        if let a = dragTouchAngle {
            let p = NSPoint(x: wheelCenter.x + cos(a) * 84, y: wheelCenter.y + sin(a) * 84)
            ctx.setFillColor(NSColor(calibratedRed: 0.15, green: 0.5, blue: 0.95, alpha: 0.75).cgColor)
            ctx.fillEllipse(in: NSRect(x: p.x - 7, y: p.y - 7, width: 14, height: 14))
        }

        ctx.addEllipse(in: outerRect)
        ctx.setStrokeColor(NSColor(calibratedWhite: 0.55, alpha: 0.9).cgColor)
        ctx.setLineWidth(1)
        ctx.strokePath()

        // Center button.
        let centerRect = NSRect(x: wheelCenter.x - centerRadius, y: wheelCenter.y - centerRadius,
                                width: centerRadius * 2, height: centerRadius * 2)
        ctx.saveGState()
        ctx.setShadow(offset: CGSize(width: 0, height: -1), blur: 4,
                      color: NSColor(white: 0, alpha: 0.20).cgColor)
        ctx.addEllipse(in: centerRect)
        ctx.clip()
        let centerGrad = CGGradient(colorsSpace: CGColorSpaceCreateDeviceRGB(),
                                    colors: [NSColor(calibratedWhite: 0.94, alpha: 1).cgColor,
                                             NSColor(calibratedWhite: 0.77, alpha: 1).cgColor] as CFArray,
                                    locations: [0, 1])!
        ctx.drawLinearGradient(centerGrad, start: CGPoint(x: centerRect.minX, y: centerRect.maxY),
                               end: CGPoint(x: centerRect.maxX, y: centerRect.minY), options: [])
        ctx.restoreGState()
        ctx.addEllipse(in: centerRect)
        ctx.setStrokeColor(NSColor(calibratedWhite: 0.58, alpha: 0.85).cgColor)
        ctx.setLineWidth(1)
        ctx.strokePath()

        // Wheel labels and icons.
        let labelColor = NSColor(calibratedWhite: 0.39, alpha: 1)
        let menuAttrs: [NSAttributedString.Key: Any] = [
            .font: NSFont.systemFont(ofSize: 16, weight: .semibold),
            .foregroundColor: labelColor,
            .kern: 1.2
        ]
        let menuText = NSAttributedString(string: "MENU", attributes: menuAttrs)
        let ms = menuText.size()
        menuText.draw(at: NSPoint(x: wheelCenter.x - ms.width / 2,
                                  y: wheelCenter.y + 83 - ms.height / 2))

        ctx.setFillColor(labelColor.cgColor)
        ctx.setStrokeColor(labelColor.cgColor)
        // Play / pause at the bottom.
        let baseY = wheelCenter.y - 86
        let tri = CGMutablePath()
        tri.move(to: CGPoint(x: wheelCenter.x - 9, y: baseY - 7))
        tri.addLine(to: CGPoint(x: wheelCenter.x - 9, y: baseY + 7))
        tri.addLine(to: CGPoint(x: wheelCenter.x + 2, y: baseY))
        tri.closeSubpath()
        ctx.addPath(tri)
        ctx.fillPath()
        ctx.fill(CGRect(x: wheelCenter.x + 6, y: baseY - 7, width: 3.5, height: 14))
        ctx.fill(CGRect(x: wheelCenter.x + 13, y: baseY - 7, width: 3.5, height: 14))
        // Next (double triangle) at the right.
        let rx = wheelCenter.x + 86
        for off in [-12.0, 0.0] {
            let t = CGMutablePath()
            t.move(to: CGPoint(x: rx + off - 5, y: wheelCenter.y - 9))
            t.addLine(to: CGPoint(x: rx + off - 5, y: wheelCenter.y + 9))
            t.addLine(to: CGPoint(x: rx + off + 6, y: wheelCenter.y))
            t.closeSubpath()
            ctx.addPath(t)
            ctx.fillPath()
        }
        // Previous (double triangle) at the left.
        let lx = wheelCenter.x - 86
        for off in [-6.0, 6.0] {
            let t = CGMutablePath()
            t.move(to: CGPoint(x: lx + off + 5, y: wheelCenter.y - 9))
            t.addLine(to: CGPoint(x: lx + off + 5, y: wheelCenter.y + 9))
            t.addLine(to: CGPoint(x: lx + off - 6, y: wheelCenter.y))
            t.closeSubpath()
            ctx.addPath(t)
            ctx.fillPath()
        }

        // Footer status outside the body.
        let footer = NSMutableParagraphStyle()
        footer.alignment = .center
        let statusAttrs: [NSAttributedString.Key: Any] = [
            .font: NSFont.systemFont(ofSize: 11, weight: .medium),
            .foregroundColor: NSColor(calibratedWhite: 0.58, alpha: 1),
            .paragraphStyle: footer
        ]
        NSAttributedString(string: statusText, attributes: statusAttrs)
            .draw(in: NSRect(x: 20, y: 28, width: contentW - 40, height: 16))
        let hintAttrs: [NSAttributedString.Key: Any] = [
            .font: NSFont.systemFont(ofSize: 10, weight: .regular),
            .foregroundColor: NSColor(calibratedWhite: 0.38, alpha: 1),
            .paragraphStyle: footer
        ]
        NSAttributedString(string: "Drag the wheel  ·  W A S D / arrows  ·  Enter  ·  Backspace", attributes: hintAttrs)
            .draw(in: NSRect(x: 12, y: 11, width: contentW - 24, height: 14))
    }
}

final class AppDelegate: NSObject, NSApplicationDelegate {
    var window: NSWindow!
    var view: VpodView!
    var capturePath: String?
    var didCapture = false

    func applicationDidFinishLaunching(_ notification: Notification) {
        capturePath = ProcessInfo.processInfo.environment["VPOD_CAPTURE_PATH"]
        window = NSWindow(contentRect: NSRect(x: 0, y: 0, width: contentW, height: contentH),
                          styleMask: [.titled, .closable, .miniaturizable],
                          backing: .buffered, defer: false)
        window.title = "vPod — iPod Classic"
        window.isReleasedWhenClosed = false
        view = VpodView(frame: NSRect(x: 0, y: 0, width: contentW, height: contentH))
        window.contentView = view
        window.center()
        window.makeKeyAndOrderFront(nil)
        window.makeFirstResponder(view)
        NSApp.activate(ignoringOtherApps: true)

        view.link.onStatus = { [weak self] text in
            self?.view.statusText = text
            self?.view.needsDisplay = true
        }
        view.link.onFrame = { [weak self] image in
            guard let self else { return }
            self.view.panelImage = image
            self.view.running = true
            self.view.needsDisplay = true
            self.maybeCapture()
        }
        view.link.onExit = { [weak self] code in
            guard let self else { return }
            self.view.running = false
            self.view.statusText = "Runner exited (\(code))"
            self.view.needsDisplay = true
        }
        view.link.start()

        // A small app menu keeps Cmd+Q working for a bare swiftc build.
        let mainMenu = NSMenu()
        let appItem = NSMenuItem()
        mainMenu.addItem(appItem)
        let appMenu = NSMenu()
        appMenu.addItem(withTitle: "About vPod", action: #selector(NSApplication.orderFrontStandardAboutPanel(_:)), keyEquivalent: "")
        appMenu.addItem(NSMenuItem.separator())
        appMenu.addItem(withTitle: "Quit vPod", action: #selector(NSApplication.terminate(_:)), keyEquivalent: "q")
        appItem.submenu = appMenu
        NSApp.mainMenu = mainMenu
    }

    private func maybeCapture() {
        guard let path = capturePath, !didCapture else { return }
        didCapture = true
        let delay = Double(env("VPOD_CAPTURE_DELAY", "0.8")) ?? 0.8
        DispatchQueue.main.asyncAfter(deadline: .now() + delay) { [weak self] in
            guard let self, let rep = self.view.bitmapImageRepForCachingDisplay(in: self.view.bounds) else { return }
            self.view.cacheDisplay(in: self.view.bounds, to: rep)
            if let png = rep.representation(using: .png, properties: [:]) {
                try? png.write(to: URL(fileURLWithPath: path))
            }
        }
    }

    func applicationWillTerminate(_ notification: Notification) {
        view?.link.stop()
    }

    func applicationShouldTerminateAfterLastWindowClosed(_ sender: NSApplication) -> Bool { true }
}

let app = NSApplication.shared
let delegate = AppDelegate()
app.delegate = delegate
app.setActivationPolicy(.regular)
app.run()
