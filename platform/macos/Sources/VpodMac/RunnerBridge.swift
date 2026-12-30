// RunnerBridge: supervises the production S5L8702 runner process, decodes the
// IPF1/IPE1 frame & event stream, routes stdout PCM to CoreAudioPCMPlayer, and
// connects macOS capability-gated host helpers (YouTube Music, Get More...,
// library sync, power-off, virtual drive & firmware switching).

import Cocoa
import CoreGraphics
import Accelerate
import Foundation

let screenW = 320
let screenH = 240

func env(_ name: String, _ fallback: String) -> String {
    ProcessInfo.processInfo.environment[name].flatMap { $0.isEmpty ? nil : $0 } ?? fallback
}

/// Guest firmware choices available in the Simulator System Selector.
enum GuestSystem: String, CaseIterable {
    case reprise = "reprise"
    case osos = "osos"
    case rockbox = "rockbox"
    case podbox = "podbox"
    case rockpod = "rockpod"

    var displayName: String {
        switch self {
        case .reprise: return "RepriseOS"
        case .osos: return "iPod Classic OS 2.0.5"
        case .rockbox: return "Rockbox 6G"
        case .podbox: return "PodBox"
        case .rockpod: return "RockPod"
        }
    }

    var shortName: String {
        switch self {
        case .reprise: return "RepriseOS"
        case .osos: return "Classic 2.0.5"
        case .rockbox: return "Rockbox"
        case .podbox: return "PodBox"
        case .rockpod: return "RockPod"
        }
    }

    var subtitle: String {
        switch self {
        case .reprise: return "Default · Extensions, YouTube Music & Get More"
        case .osos: return "Stock Apple Classic 2.0.5 firmware"
        case .rockbox: return "Open-source audio player (6G)"
        case .podbox: return "Rockbox Classic theme edition"
        case .rockpod: return "Rockbox modern fork"
        }
    }
}

/// Emulation execution profile: Performance (Augmented, default) vs Accurate.
enum EmulationMode: String {
    case performance = "performance"
    case accurate = "accurate"

    var displayName: String {
        switch self {
        case .performance: return "Performance"
        case .accurate: return "Accurate"
        }
    }

    var detail: String {
        switch self {
        case .performance: return "96 MB RAM · Paravirtualized fast paths"
        case .accurate: return "64 MB stock RAM · Strict hardware timing"
        }
    }
}

/// Persistent summary returned by `vpod-drive-ctl info`.
struct DriveInfo {
    var exists: Bool = false
    var diskPath: String = ""
    var sizeMB: Double = 0
    var freeMB: Double = 0
    var isFolder: Bool = false
    var tracks: Int = 0
    var videos: Int = 0
    var photos: Int = 0
    var extensions: Int = 0
    var mountedPath: String? = nil
    var youtubeAvailable: Bool = false
}

/// Result of running a helper script asynchronously.
struct HelperResult {
    let ok: Bool
    let message: String
    let json: [String: Any]
}

final class RunnerBridge {
    let rootDir: String
    let macosDir: String
    let buildDir: String
    let dataDir: String
    let diskPath: String
    /// True when the vPod drive is a host folder mounted as FAT32 by the
    /// runner (VDISK); false when legacy disk.img mode is requested.
    let driveUsesFolder: Bool
    let audio: CoreAudioPCMPlayer

    private var process: Process?
    private var inputPipe: Pipe?
    private var pcmPipe: Pipe?
    private var logHandle: FileHandle?
    private var fifoPath: String = ""
    private var poweroffFlagPath: String = ""
    private(set) var logPath: String = ""
    private var sessionToken: UInt64 = 0
    private let lock = NSLock()
    private var pendingDisplayImage: CGImage?
    private var displayScheduled = false
    private var poweroffTimer: DispatchSourceTimer?
    private var wheelTouching = false
    private var wheelPulseGen = 0

    private(set) var activeSystem: GuestSystem = .reprise
    private(set) var emulationMode: EmulationMode = .performance
    private(set) var clickerEnabled: Bool = true
    private(set) var isRunning: Bool = false
    private(set) var isPoweredOff: Bool = false
    private(set) var isDriveMounted: Bool = false
    /// Position of the simulated iPod hold switch. It stays on across guest
    /// restarts, like the physical switch on the hardware.
    private(set) var isHoldOn: Bool = false
    private(set) var frameCount: UInt64 = 0

    var onFrame: ((CGImage) -> Void)?
    var onBacklight: ((Int) -> Void)?
    var onStatus: ((String) -> Void)?
    var onStateChanged: (() -> Void)?
    var onExit: ((Int32) -> Void)?

    private static func defaultRoot(cwd: String) -> String {
        if let resources = Bundle.main.resourceURL {
            let packaged = resources.appendingPathComponent("vpod").path
            if FileManager.default.fileExists(atPath: packaged + "/platform/macos/vpod-drive-ctl") {
                return packaged
            }
        }
        return cwd
    }

    init() {
        let cwd = FileManager.default.currentDirectoryPath
        rootDir = env("VPOD_ROOT", RunnerBridge.defaultRoot(cwd: cwd))
        macosDir = rootDir + "/platform/macos"
        buildDir = macosDir + "/.build"

        let appSupport = (FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask).first?.path
                          ?? (NSHomeDirectory() + "/Library/Application Support")) + "/vPod"
        dataDir = env("VPOD_DATA_DIR", appSupport)
        try? FileManager.default.createDirectory(atPath: dataDir, withIntermediateDirectories: true)
        try? FileManager.default.createDirectory(atPath: dataDir + "/ytmusic", withIntermediateDirectories: true)

        // Default to a folder-backed FAT32 drive (capacity and free space
        // follow the host volume). Keep explicit disk images working for
        // existing installs and tests via VPOD_DRIVE_MODE=image or VPOD_DISK=<file>.
        let explicitDisk = ProcessInfo.processInfo.environment["VPOD_DISK"].flatMap { $0.isEmpty ? nil : $0 }
        let requestedMode = ProcessInfo.processInfo.environment["VPOD_DRIVE_MODE"]
        if let disk = explicitDisk {
            var isDir: ObjCBool = false
            let exists = FileManager.default.fileExists(atPath: disk, isDirectory: &isDir)
            if requestedMode == "image" {
                driveUsesFolder = false
            } else if requestedMode == "folder" || (exists && isDir.boolValue) {
                driveUsesFolder = true
            } else if exists && !isDir.boolValue {
                driveUsesFolder = false
            } else {
                driveUsesFolder = !disk.lowercased().hasSuffix(".img")
            }
            diskPath = disk
        } else if requestedMode == "image" {
            driveUsesFolder = false
            diskPath = dataDir + "/vpod-drive.img"
        } else {
            driveUsesFolder = true
            diskPath = env("VPOD_DRIVE_FOLDER", dataDir + "/Drive")
        }
        if driveUsesFolder {
            try? FileManager.default.createDirectory(atPath: diskPath, withIntermediateDirectories: true)
        }

        let savedVol = UserDefaults.standard.object(forKey: "vpod.hostVolume") as? Float
        let envVol = ProcessInfo.processInfo.environment["VPOD_VOLUME"].flatMap { Float($0) }
        audio = CoreAudioPCMPlayer(initialVolume: envVol ?? savedVol ?? 0.25)

        if let s = UserDefaults.standard.string(forKey: "vpod.guestSystem"),
           let g = GuestSystem(rawValue: s) {
            activeSystem = g
        }
        if let eSys = ProcessInfo.processInfo.environment["VPOD_SYSTEM"],
           let g = GuestSystem(rawValue: eSys.lowercased()) {
            activeSystem = g
        }
        if let m = UserDefaults.standard.string(forKey: "vpod.emulationMode"),
           let em = EmulationMode(rawValue: m) {
            emulationMode = em
        }
        if let accEnv = ProcessInfo.processInfo.environment["VPOD_ACCURATE"] {
            emulationMode = (accEnv == "1") ? .accurate : .performance
        }
        if UserDefaults.standard.object(forKey: "vpod.clicker") != nil {
            clickerEnabled = UserDefaults.standard.bool(forKey: "vpod.clicker")
        }
    }

    deinit {
        stop()
    }

    /// Run `vpod-drive-ctl` synchronously on a background thread and parse JSON.
    func runDriveCtl(_ args: [String], completion: @escaping (HelperResult) -> Void) {
        DispatchQueue.global(qos: .userInitiated).async { [weak self] in
            guard let self else { return }
            let result = self.runDriveCtlSync(args)
            DispatchQueue.main.async { completion(result) }
        }
    }

    func runDriveCtlSync(_ args: [String]) -> HelperResult {
        let p = Process()
        p.executableURL = URL(fileURLWithPath: "/usr/bin/python3")
        p.arguments = [macosDir + "/vpod-drive-ctl"] + args
        p.currentDirectoryURL = URL(fileURLWithPath: rootDir)
        var e = ProcessInfo.processInfo.environment
        e["VPOD_ROOT"] = rootDir
        e["VPOD_DATA_DIR"] = dataDir
        e["VPOD_DISK"] = diskPath
        e["VPOD_DRIVE_MODE"] = driveUsesFolder ? "folder" : "image"
        e["PATH"] = "/opt/homebrew/sbin:/opt/homebrew/bin:/usr/local/sbin:/usr/local/bin:" + (e["PATH"] ?? "/usr/bin:/bin")
        p.environment = e
        let out = Pipe()
        let err = Pipe()
        p.standardOutput = out
        p.standardError = err
        do {
            try p.run()
            p.waitUntilExit()
        } catch {
            return HelperResult(ok: false, message: error.localizedDescription, json: [:])
        }
        let outData = out.fileHandleForReading.readDataToEndOfFile()
        let errStr = String(data: err.fileHandleForReading.readDataToEndOfFile(), encoding: .utf8) ?? ""
        if let obj = try? JSONSerialization.jsonObject(with: outData) as? [String: Any] {
            let ok = (obj["ok"] as? Bool) ?? (p.terminationStatus == 0)
            let msg = (obj["message"] as? String) ?? (obj["error"] as? String) ?? (ok ? "Done" : errStr)
            return HelperResult(ok: ok, message: msg, json: obj)
        }
        let rawOut = String(data: outData, encoding: .utf8)?.trimmingCharacters(in: .whitespacesAndNewlines) ?? ""
        return HelperResult(ok: p.terminationStatus == 0,
                            message: rawOut.isEmpty ? errStr : rawOut,
                            json: [:])
    }

    /// Fetch live virtual drive statistics and capability status.
    func fetchDriveInfo(completion: @escaping (DriveInfo) -> Void) {
        runDriveCtl(["info", diskPath]) { res in
            var info = DriveInfo()
            info.exists = (res.json["exists"] as? Bool) ?? false
            info.diskPath = (res.json["disk"] as? String) ?? self.diskPath
            info.sizeMB = (res.json["size_mb"] as? Double) ?? 0
            info.freeMB = (res.json["free_mb"] as? Double) ?? 0
            info.isFolder = (res.json["mode"] as? String) == "folder"
            info.tracks = (res.json["tracks"] as? Int) ?? 0
            info.videos = (res.json["videos"] as? Int) ?? 0
            info.photos = (res.json["photos"] as? Int) ?? 0
            info.extensions = (res.json["extensions"] as? Int) ?? 0
            info.mountedPath = res.json["mounted"] as? String
            if let caps = res.json["capabilities"] as? [String: Any] {
                info.youtubeAvailable = (caps["youtube_music"] as? Bool) ?? false
            }
            self.isDriveMounted = (info.mountedPath != nil)
            completion(info)
        }
    }

    /// Switch active guest firmware and reboot immediately.
    func selectSystem(_ system: GuestSystem) {
        activeSystem = system
        UserDefaults.standard.set(system.rawValue, forKey: "vpod.guestSystem")
        restart()
    }

    /// Switch between Performance (Augmented) and Accurate emulation modes.
    func setEmulationMode(_ mode: EmulationMode) {
        guard mode != emulationMode else { return }
        emulationMode = mode
        UserDefaults.standard.set(mode.rawValue, forKey: "vpod.emulationMode")
        restart()
    }

    /// Toggle simulated wheel piezo clicker audio.
    func setClickerEnabled(_ on: Bool) {
        clickerEnabled = on
        UserDefaults.standard.set(on, forKey: "vpod.clicker")
        restart()
    }

    /// Start the active guest firmware inside the production S5L8702 runner.
    func start() {
        stop()
        isPoweredOff = false
        onStatus?("Preparing \(activeSystem.shortName)…")
        onStateChanged?()

        DispatchQueue.global(qos: .userInitiated).async { [weak self] in
            guard let self else { return }
            let prep = self.runDriveCtlSync(["prepare-guest", self.activeSystem.rawValue, self.diskPath])
            guard prep.ok, let bodyPath = prep.json["body"] as? String else {
                DispatchQueue.main.async {
                    self.onStatus?("Prepare failed: \(prep.message)")
                    self.onStateChanged?()
                }
                return
            }
            let extraEnv = (prep.json["env"] as? [String: String]) ?? [:]
            DispatchQueue.main.async {
                self.launchRunner(bodyPath: bodyPath, extraEnv: extraEnv)
            }
        }
    }

    /// Stop and re-launch the active guest cleanly.
    func restart() {
        guard !isDriveMounted else {
            onStatus?("Unmount drive in Finder before booting")
            return
        }
        start()
    }

    private func launchRunner(bodyPath: String, extraEnv: [String: String]) {
        lock.lock()
        sessionToken &+= 1
        let token = sessionToken
        lock.unlock()

        let tmp = env("VPOD_RUNNER_TMP", "/tmp/vpod-mac-\(getpid())-\(token)/")
        try? FileManager.default.createDirectory(atPath: tmp, withIntermediateDirectories: true)
        fifoPath = tmp + "frames.fifo"
        logPath = tmp + "runner.log"
        poweroffFlagPath = tmp + "poweroff.flag"
        unlink(fifoPath)
        unlink(poweroffFlagPath)
        FileManager.default.createFile(atPath: logPath, contents: nil)
        logHandle = try? FileHandle(forWritingTo: URL(fileURLWithPath: logPath))

        let runnerBin = env("VPOD_RUNNER", buildDir + "/runner-host")
        let proc = Process()
        let inPipe = Pipe()
        let outPcm = Pipe()
        proc.executableURL = URL(fileURLWithPath: runnerBin)
        proc.arguments = [bodyPath, diskPath]
        proc.currentDirectoryURL = URL(fileURLWithPath: rootDir)
        proc.standardInput = inPipe
        // stdout carries raw S16_LE stereo PCM (AUDIO_OUT=-); stderr carries logs.
        proc.standardOutput = outPcm
        proc.standardError = logHandle ?? FileHandle.nullDevice

        var e = ProcessInfo.processInfo.environment
        e["RUNNER_TMP"] = tmp
        e["FRAMES_FIFO"] = fifoPath
        e["AUDIO_OUT"] = "-"
        e["CLICKER"] = clickerEnabled ? "1" : "0"
        e["VPOD_MACHINE"] = "classic"
        e["VPOD_ROOT"] = rootDir
        e["VPOD_DATA_DIR"] = dataDir
        e["VPOD_DISK"] = diskPath
        e["VPOD_USB_VBUS"] = e["VPOD_USB_VBUS"] ?? "1"

        // Performance (Augmented, default) vs Accurate mode flags (shared contract with cpu.c / jit_arm64.c).
        if emulationMode == .accurate {
            e["VPOD_EMU_MODE"] = "accurate"
            e["VPOD_CLASSIC_RAM_MB"] = "64"
            e["PODIUM_NO_PV"] = "1"
            e["VPOD_VPU"] = "1"
            e["VPOD_ACCURATE"] = "1"
        } else {
            e["VPOD_EMU_MODE"] = "performance"
            e["VPOD_CLASSIC_RAM_MB"] = e["VPOD_CLASSIC_RAM_MB"] ?? "96"
            e.removeValue(forKey: "PODIUM_NO_PV")
            e["VPOD_VPU"] = "0"
            e.removeValue(forKey: "VPOD_ACCURATE")
        }

        // Cross-platform capability-gated host extension bridge.
        e["VPOD_RADIO_CTL"] = macosDir + "/vpod-host-ctl"
        e["VPOD_INSTALL_CTL"] = macosDir + "/vpod-install-ctl"
        e["VPOD_LIBRARY_CTL"] = macosDir + "/vpod-library-ctl"
        e["IRIDIUM_YT_LIB"] = macosDir + "/vpod-library-ctl"
        e["VPOD_POWEROFF_FLAG"] = poweroffFlagPath
        let ytBin = buildDir + "/iridium-youtube-ctl"
        if FileManager.default.isExecutableFile(atPath: ytBin) {
            e["VPOD_YOUTUBE_CTL"] = ytBin
        }
        e["IRIDIUM_YT_STATE_DIR"] = dataDir + "/ytmusic"
        e["PATH"] = "/opt/homebrew/sbin:/opt/homebrew/bin:/usr/local/sbin:/usr/local/bin:" + (e["PATH"] ?? "/usr/bin:/bin")

        if driveUsesFolder {
            e["VDISK"] = diskPath
            e["VDISK_SECTOR_SIZE"] = "4096"
            e.removeValue(forKey: "VDISK_SIZE_MB")
            e.removeValue(forKey: "VDISK_FREE_MB")
            let stagedFw = buildDir + "/staged-firmware/Firmware-38.9.0.5"
            let cacheFw = rootDir + "/firmware/.cache/classic/qemu/Firmware-38.9.0.5"
            if FileManager.default.fileExists(atPath: stagedFw) {
                e["VDISK_FIRMWARE"] = stagedFw
            } else if FileManager.default.fileExists(atPath: cacheFw) {
                e["VDISK_FIRMWARE"] = cacheFw
            }
        }
        for (k, v) in extraEnv {
            e[k] = v
        }
        proc.environment = e

        proc.terminationHandler = { [weak self] p in
            DispatchQueue.main.async {
                guard let self, self.sessionToken == token else { return }
                self.isRunning = false
                self.stopPoweroffWatcher()
                self.audio.flush()
                if !self.isPoweredOff {
                    self.onExit?(p.terminationStatus)
                }
                self.onStateChanged?()
            }
        }

        lock.lock()
        self.process = proc
        self.inputPipe = inPipe
        self.pcmPipe = outPcm
        self.frameCount = 0
        lock.unlock()

        do {
            try proc.run()
        } catch {
            onStatus?("Cannot start runner: \(error.localizedDescription)")
            onStateChanged?()
            return
        }

        isRunning = true
        if isHoldOn { send(UInt8(ascii: "L")) } // restore physical switch position
        onStatus?("Booting \(activeSystem.shortName)…")
        onStateChanged?()

        // Tell the runner our audio route is speaker ('s') so clicker ticks mix cleanly.
        sendRaw("~s")

        // Stream raw PCM audio from stdout into CoreAudioPCMPlayer.
        let pcmHandle = outPcm.fileHandleForReading
        DispatchQueue.global(qos: .userInteractive).async { [weak self] in
            while true {
                let chunk = pcmHandle.availableData
                if chunk.isEmpty { break }
                guard let self, self.sessionToken == token else { break }
                self.audio.enqueue(chunk)
            }
        }

        // Read IPF1 frames & IPE1 events from frames.fifo.
        let fifo = fifoPath
        DispatchQueue.global(qos: .userInitiated).async { [weak self] in
            self?.readFrames(fifoPath: fifo, token: token)
        }

        startPoweroffWatcher(flagPath: poweroffFlagPath, token: token)
    }

    private func startPoweroffWatcher(flagPath: String, token: UInt64) {
        stopPoweroffWatcher()
        let timer = DispatchSource.makeTimerSource(queue: .main)
        timer.schedule(deadline: .now() + 0.5, repeating: 0.5)
        timer.setEventHandler { [weak self] in
            guard let self, self.sessionToken == token else { return }
            if FileManager.default.fileExists(atPath: flagPath) {
                unlink(flagPath)
                self.isPoweredOff = true
                self.stop()
                self.onStatus?("Powered Off")
                self.onStateChanged?()
            }
        }
        timer.resume()
        poweroffTimer = timer
    }

    private func stopPoweroffWatcher() {
        poweroffTimer?.cancel()
        poweroffTimer = nil
    }

    private func readFrames(fifoPath: String, token: UInt64) {
        var fd: Int32 = -1
        while fd < 0 {
            if sessionToken != token { return }
            if process?.isRunning != true { return }
            fd = open(fifoPath, O_RDONLY)
            if fd < 0 { usleep(40_000) }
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

        while sessionToken == token {
            guard readFully(&header, 16) else { return }
            let magic = UInt32(header[0]) | (UInt32(header[1]) << 8)
                | (UInt32(header[2]) << 16) | (UInt32(header[3]) << 24)

            if magic == 0x31455049 { // "IPE1" event
                let kind = UInt16(header[4]) | (UInt16(header[5]) << 8)
                let value = UInt32(header[8]) | (UInt32(header[9]) << 8)
                    | (UInt32(header[10]) << 16) | (UInt32(header[11]) << 24)
                handleEvent(kind: kind, value: value, token: token)
                continue
            }

            guard magic == 0x31465049 else { continue } // "IPF1" frame
            let count = screenW * screenH * 2
            guard readFully(&payload, count) else { return }
            guard let image = makeImage(payload) else { continue }
            enqueueFrame(image, token: token)
        }
    }

    private func handleEvent(kind: UInt16, value: UInt32, token: UInt64) {
        switch kind {
        case 1: // FRAMEOUT_EVENT_CLICK — tactile haptic tick on Force Touch trackpad
            DispatchQueue.main.async {
                NSHapticFeedbackManager.defaultPerformer.perform(.alignment, performanceTime: .now)
            }
        case 3: // FRAMEOUT_EVENT_BACKLIGHT (0..32)
            DispatchQueue.main.async { [weak self] in
                guard let self, self.sessionToken == token else { return }
                self.onBacklight?(Int(value))
            }
        case 5: // FRAMEOUT_EVENT_AUDIO_RATE (8000..96000 Hz)
            if value >= 8000 && value <= 96000 {
                audio.setSampleRate(Double(value))
            }
        case 6: // FRAMEOUT_EVENT_GAME — apply staged Get More... items and reboot
            DispatchQueue.main.async { [weak self] in
                guard let self, self.sessionToken == token else { return }
                self.applyStagedAndRestart()
            }
        default:
            break
        }
    }

    /// Apply staged Get More... extensions/apps while guest is stopped, then reboot.
    private func applyStagedAndRestart() {
        stop()
        onStatus?("Installing staged items…")
        DispatchQueue.global(qos: .userInitiated).async { [weak self] in
            guard let self else { return }
            let p = Process()
            p.executableURL = URL(fileURLWithPath: "/usr/bin/python3")
            p.arguments = [self.macosDir + "/vpod-install-ctl", "--apply", self.diskPath]
            var e = ProcessInfo.processInfo.environment
            e["VPOD_ROOT"] = self.rootDir
            e["VPOD_DATA_DIR"] = self.dataDir
            e["VPOD_DISK"] = self.diskPath
            e["VPOD_DRIVE_MODE"] = self.driveUsesFolder ? "folder" : "image"
            e["PATH"] = "/opt/homebrew/sbin:/opt/homebrew/bin:/usr/local/sbin:/usr/local/bin:" + (e["PATH"] ?? "/usr/bin:/bin")
            p.environment = e
            try? p.run()
            p.waitUntilExit()
            DispatchQueue.main.async {
                self.start()
            }
        }
    }

    /// Keep only the newest frame waiting for the main thread. A busy main
    /// loop then drops stale frames instead of building input/frame lag.
    private func enqueueFrame(_ image: CGImage, token: UInt64) {
        lock.lock()
        guard sessionToken == token else { lock.unlock(); return }
        pendingDisplayImage = image
        let schedule = !displayScheduled
        if schedule { displayScheduled = true }
        lock.unlock()
        guard schedule else { return }
        DispatchQueue.main.async { [weak self] in
            guard let self else { return }
            self.lock.lock()
            let image = self.pendingDisplayImage
            self.pendingDisplayImage = nil
            self.displayScheduled = false
            let tokenMatches = self.sessionToken == token
            self.lock.unlock()
            guard tokenMatches, let image else { return }
            self.frameCount &+= 1
            self.onFrame?(image)
        }
    }

    private func makeImage(_ payload: [UInt8]) -> CGImage? {
        // Accelerate converts 320x240 RGB565 in SIMD; the old Swift per-pixel
        // loop took milliseconds per frame on Intel and slowed the whole host.
        var rgba = [UInt8](repeating: 0, count: screenW * screenH * 4)
        payload.withUnsafeBytes { srcRaw in
            rgba.withUnsafeMutableBytes { dstRaw in
                var src = vImage_Buffer(
                    data: UnsafeMutableRawPointer(mutating: srcRaw.baseAddress!),
                    height: vImagePixelCount(screenH),
                    width: vImagePixelCount(screenW),
                    rowBytes: screenW * 2)
                var dst = vImage_Buffer(
                    data: dstRaw.baseAddress!,
                    height: vImagePixelCount(screenH),
                    width: vImagePixelCount(screenW),
                    rowBytes: screenW * 4)
                _ = vImageConvert_RGB565toRGBA8888(255, &src, &dst,
                                                   vImage_Flags(kvImageNoFlags))
            }
        }
        guard let provider = CGDataProvider(data: Data(rgba) as CFData) else { return nil }
        return CGImage(
            width: screenW,
            height: screenH,
            bitsPerComponent: 8,
            bitsPerPixel: 32,
            bytesPerRow: screenW * 4,
            space: CGColorSpaceCreateDeviceRGB(),
            bitmapInfo: CGBitmapInfo(rawValue: CGImageAlphaInfo.noneSkipLast.rawValue),
            provider: provider,
            decode: nil,
            shouldInterpolate: false,
            intent: .defaultIntent
        )
    }

    func send(_ byte: UInt8) {
        lock.lock()
        defer { lock.unlock() }
        guard let p = process, p.isRunning, let pipe = inputPipe else { return }
        var b = byte
        withUnsafeBytes(of: &b) {
            try? pipe.fileHandleForWriting.write(contentsOf: Data($0))
        }
    }

    func sendRaw(_ str: String) {
        for b in str.utf8 { send(b) }
    }

    /// Move the iPod hold switch. The runner blocks guest keys and wheel input
    /// while it is on; absolute L/U also wakes the firmware's hold screen at once.
    func setHold(_ on: Bool) {
        guard isHoldOn != on else { return }
        isHoldOn = on
        send(UInt8(ascii: on ? "L" : "U"))
        onStateChanged?()
    }

    func toggleHold() {
        setHold(!isHoldOn)
    }

    /// Begin a click-wheel touch gesture (if one is not already active).
    func wheelTouchDown() {
        guard !isHoldOn else { return }
        if !wheelTouching {
            wheelTouching = true
            send(UInt8(ascii: "T"))
        }
    }

    /// Absolute capacitive wheel position, 0..119 clockwise from 12 o'clock.
    /// The runner scales this to its 0..95 raw ring count; sending positions
    /// (instead of relative keys) preserves the real Classic touch model.
    func wheelTouchAt(_ pos: Int) {
        guard !isHoldOn else { return }
        let wrapped = ((pos % 120) + 120) % 120
        wheelTouching = true
        for b in String(format: "@%02X", wrapped).utf8 { send(b) }
    }

    /// Finish the current click-wheel touch gesture.
    func wheelTouchUp() {
        wheelPulseGen += 1
        if wheelTouching {
            wheelTouching = false
            send(UInt8(ascii: "&"))
        }
    }

    /// One wheel detent inside the active touch gesture.
    func wheelStep(down: Bool) {
        guard !isHoldOn else { return }
        wheelTouchDown()
        send(UInt8(ascii: down ? "e" : "q"))
    }

    /// A complete tap-style wheel gesture that lifts after the detents settle.
    func wheelPulse(down: Bool, count: Int = 1) {
        guard !isHoldOn else { return }
        wheelTouchDown()
        let byte = UInt8(ascii: down ? "e" : "q")
        for _ in 0..<max(1, count) { send(byte) }
        wheelPulseGen += 1
        let gen = wheelPulseGen
        DispatchQueue.main.asyncAfter(deadline: .now() + 0.20) { [weak self] in
            guard let self, self.wheelPulseGen == gen else { return }
            self.wheelTouchUp()
        }
    }

    func press(_ bytes: String, releaseDelay: Double = 0.085) {
        guard !isHoldOn else { return }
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
        stopPoweroffWatcher()
        lock.lock()
        sessionToken &+= 1
        let proc = process
        process = nil
        inputPipe = nil
        pcmPipe = nil
        let lh = logHandle
        logHandle = nil
        lock.unlock()

        isRunning = false
        audio.flush()
        try? lh?.close()

        if let proc, proc.isRunning {
            proc.terminate()
            DispatchQueue.global().asyncAfter(deadline: .now() + 0.8) {
                if proc.isRunning { kill(proc.processIdentifier, SIGKILL) }
            }
        }
    }

    /// Pause guest and mount vpod-drive.img in Finder via hdiutil.
    func mountDriveInFinder(completion: @escaping (HelperResult) -> Void) {
        stop()
        onStatus?("Mounting vPod drive in Finder…")
        runDriveCtl(["mount", diskPath, "--open"]) { [weak self] res in
            guard let self else { return }
            self.isDriveMounted = res.ok
            self.onStatus?(res.ok ? "Drive mounted in Finder" : "Mount failed: \(res.message)")
            self.onStateChanged?()
            completion(res)
        }
    }

    /// Unmount Finder drive, sync changes back into vpod-drive.img, and resume guest.
    func unmountDriveAndResume(completion: @escaping (HelperResult) -> Void) {
        onStatus?("Syncing drive & unmounting…")
        runDriveCtl(["unmount", diskPath]) { [weak self] res in
            guard let self else { return }
            self.isDriveMounted = false
            self.onStateChanged?()
            completion(res)
            self.start()
        }
    }

    /// Sync selected Mac Music / Videos / Photos folders into iTunesDB and resume.
    func syncFolders(music: String?, videos: String?, photos: String?, completion: @escaping (HelperResult) -> Void) {
        let wasRunning = isRunning
        stop()
        onStatus?("Syncing library to iTunesDB…")
        var args = ["sync", diskPath]
        if let m = music, !m.isEmpty { args += ["--music", m] }
        if let v = videos, !v.isEmpty { args += ["--videos", v] }
        if let p = photos, !p.isEmpty { args += ["--photos", p] }
        runDriveCtl(args) { [weak self] res in
            guard let self else { return }
            completion(res)
            if wasRunning && !self.isDriveMounted {
                self.start()
            } else {
                self.onStateChanged?()
            }
        }
    }

    /// Trigger RepriseOS or Rockbox update from the GUI and resume cleanly.
    func updateFirmware(target: String, completion: @escaping (HelperResult) -> Void) {
        let wasRunning = isRunning
        stop()
        onStatus?("Updating \(target)…")
        runDriveCtl(["update", target, diskPath]) { [weak self] res in
            guard let self else { return }
            completion(res)
            if wasRunning && !self.isDriveMounted {
                self.start()
            } else {
                self.onStateChanged?()
            }
        }
    }
}
