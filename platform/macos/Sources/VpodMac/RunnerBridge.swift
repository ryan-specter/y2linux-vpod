// RunnerBridge: supervises the production S5L8702 runner process, decodes the
// IPF1/IPE1 frame & event stream, routes stdout PCM to CoreAudioPCMPlayer, and
// connects macOS capability-gated host helpers (Get More, library sync,
// power-off, virtual drive & firmware switching).

import Cocoa
import CoreGraphics
import Accelerate
import Foundation

let screenW = 320
let screenH = 240

func env(_ name: String, _ fallback: String) -> String {
    ProcessInfo.processInfo.environment[name].flatMap { $0.isEmpty ? nil : $0 } ?? fallback
}

/// Guest firmware choices available in the Simulator System Selector. The
/// stock Apple 2.0.5 firmware is no longer a selectable guest: `.osos`
/// survives as the RepriseOS toggle's off body (and the VPOD_SYSTEM=osos dev
/// path) and renders under the iPod Classic name wherever it surfaces.
enum GuestSystem: String, CaseIterable {
    case reprise = "reprise"
    case osos = "osos"
    case rockbox = "rockbox"
    case podbox = "podbox"
    case rockpod = "rockpod"

    var displayName: String {
        switch self {
        case .reprise: return isStoreBuild ? "RepriseOS" : "iPod Classic"
        case .osos: return isStoreBuild ? "RepriseOS" : "iPod Classic"
        case .rockbox: return "Rockbox 6G"
        case .podbox: return "PodBox"
        case .rockpod: return "RockPod"
        }
    }

    var shortName: String {
        switch self {
        case .reprise: return isStoreBuild ? "RepriseOS" : "iPod Classic"
        case .osos: return isStoreBuild ? "RepriseOS" : "iPod Classic"
        case .rockbox: return "Rockbox"
        case .podbox: return "PodBox"
        case .rockpod: return "RockPod"
        }
    }

    var subtitle: String {
        switch self {
        case .reprise: return isStoreBuild
            ? "Your own reprise.bin unlocked the RepriseOS guest"
            : "Default · RepriseOS engine & homebrew games"
        case .osos: return isStoreBuild
            ? "RepriseOS stock firmware"
            : "Stock Apple Classic 2.0.5 firmware"
        case .rockbox: return isStoreBuild ? "Default · open-source audio player (6G)" : "Open-source audio player (6G)"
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
    var realIpod: Bool = false
    var rockboxPresent: Bool = false
    var rockboxFork: String = ""
    var rockboxLabel: String = ""
    var rockboxVersion: String = ""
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
    /// Path of the guest drive (folder tree or legacy image); re-pointed by
    /// reapplyDriveLocation after onboarding.
    private(set) var diskPath: String
    /// True when the vPod drive is a host folder mounted as FAT32 by the
    /// runner (VDISK); false when legacy disk.img mode is requested.
    private(set) var driveUsesFolder: Bool
    /// The user's chosen location when the selected folder is the vPod drive;
    /// nil for the app-managed default folder.
    private(set) var storeLocation: String?

    /// The drive path for a chosen location: the folder itself, or its legacy
    /// `.vpod-store/drive` when an old install still keeps the drive there.
    static func resolvedDrivePath(forLocation location: String) -> String {
        let legacy = (location as NSString).appendingPathComponent(".vpod-store/drive")
        let mark = (location as NSString).appendingPathComponent(".vpod-store/vpod-owned")
        var isDir: ObjCBool = false
        if FileManager.default.fileExists(atPath: mark),
           FileManager.default.fileExists(atPath: legacy, isDirectory: &isDir), isDir.boolValue {
            return legacy
        }
        return location
    }
    let audio: CoreAudioPCMPlayer
    /// Trackpad click feedback for the guest's piezo clicker (FRAMEOUT_EVENT_CLICK).
    let taptic = TapticClicker()
    /// Host battery/charging passthrough (IOKit -> PODIUM_POWER_JSON).
    let battery = BatteryPassthrough()
    /// Host microphone capture into the runner's PODIUM_MIC_CAPTURE FIFO.
    private var microphone: HostMicrophone?
    private var micFifoPath: String = ""
    private var accessoryDir: String = ""
    private(set) var microphoneEnabled: Bool = true

    private var process: Process?
    private var inputPipe: Pipe?
    private var pcmPipe: Pipe?
    private var logHandle: FileHandle?
    private var fifoPath: String = ""
    private var poweroffFlagPath: String = ""
    private(set) var logPath: String = ""
    private var sessionToken: UInt64 = 0
    private let lock = NSLock()

    /// True while `token` is still the active runner session. `stop()` and
    /// every `start()` advance the token, so stale async work can bow out.
    private func isCurrentSession(_ token: UInt64) -> Bool {
        lock.lock()
        defer { lock.unlock() }
        return sessionToken == token
    }
    private var pendingDisplayImage: CGImage?
    private var displayScheduled = false
    private var poweroffTimer: DispatchSourceTimer?
    /// Drive-place watcher: a 2 s reachability poll while a guest runs, so an
    /// ejected card, unplugged stick or deleted folder stops the guest and
    /// offers re-onboarding instead of failing the runner.
    private var driveWatcher: DispatchSourceTimer?
    private var driveVanishFired = false
    private var wheelTouching = false
    private var wheelPulseGen = 0
    private var lastHapticTime: TimeInterval = 0

    private(set) var activeSystem: GuestSystem = .reprise
    /// What the iPod Classic entry boots: the RepriseOS engine (default) or
    /// the stock Apple Classic 2.0.5 firmware. App Store builds never show
    /// the toggle and always boot RepriseOS.
    private(set) var repriseosEnabled: Bool = true
    private(set) var emulationMode: EmulationMode = .performance
    private(set) var clickerEnabled: Bool = true
    /// The guest's own piezo clicker state (FRAMEOUT_EVENT_CLICKER): true until
    /// the guest's Clicker setting reports Off. Gates the trackpad's capacitive
    /// wheel input; CLICKER=0 (host audio mute) never changes it.
    private(set) var piezoClickerOn: Bool = true
    private(set) var isRunning: Bool = false
    private(set) var isPoweredOff: Bool = false
    private(set) var isDriveMounted: Bool = false
    /// Position of the simulated iPod hold switch. It stays on across guest
    /// restarts, like the physical switch on the hardware.
    private(set) var isHoldOn: Bool = false
    private(set) var frameCount: UInt64 = 0

    var onFrame: ((CGImage) -> Void)?
    var onPiezoClickerChanged: ((Bool) -> Void)?
    /// Guest volume from FRAMEOUT_EVENT_VOLUME: attenuation in cB (0xffff mute).
    private(set) var guestVolumeCb: UInt32 = GuestVolume.mute
    /// 0...1 level the host volume slider shows for the guest's own volume.
    var guestVolumePercent: Double { GuestVolume.percent(leftCb: guestVolumeCb) }
    /// True while the guest's audio is playing (FRAMEOUT_EVENT_PLAYSTATE).
    private(set) var guestPlaying = false
    /// Volume path of the track the guest opened ("iPod_Control/Music/...").
    private(set) var nowPlayingPath = ""
    private var runnerTmpPath = ""
    /// Gaming Extras (docs/GAMING-EXTRAS.md): the runner's latest gx.state
    /// reading and the command sequence counter.
    private(set) var gamingState: GamingState?
    private var gamingSeq = 0
    private var gamingTimer: DispatchSourceTimer?
    var onGamingState: ((GamingState) -> Void)?
    private var volumeTargetPercent: Double?
    private var volumeTimer: DispatchSourceTimer?
    private var volumeStallTicks = 0
    private var volumeLastStepCb: UInt32 = GuestVolume.mute

    var onBacklight: ((Int) -> Void)?
    var onStatus: ((String) -> Void)?
    /// Guest volume changed (cB): the slider/indicator mirror it.
    var onGuestVolume: ((UInt32) -> Void)?
    /// The guest opened a track; path is the volume-relative file path.
    var onTrackChanged: ((String) -> Void)?
    /// The guest's audio started (true) or paused/stopped (false).
    var onPlayStateChanged: ((Bool) -> Void)?
    var onStateChanged: (() -> Void)?
    var onExit: ((Int32) -> Void)?
    /// Restart/stop notices (docs/GUEST-RESTART-NOTICES.md). The app binds
    /// this to show the before/after copy; asks stay in the caller's hands.
    var onRestartNotice: ((RestartNotice) -> Void)?
    /// A click-wheel game mapped (true) or dropped (false) its guest window
    /// (FRAMEOUT_EVENT_GAME_LIFE). vPod Play uses it to leave and return to
    /// its games home; the full Simulator ignores it.
    var onGameLife: ((Bool) -> Void)?
    /// The guest's drive place vanished while it ran (card ejected, stick
    /// unplugged, folder deleted). Fired on the main queue after the guest is
    /// stopped; the app offers re-onboarding here.
    var onDriveRemoved: (() -> Void)?
    /// The runner could not open the drive's store at boot (an uncleanly
    /// ejected card back in place, a moved folder). Fired on the main queue
    /// instead of the generic "Guest exited" line; the app offers
    /// re-onboarding here.
    var onBootFailed: (() -> Void)?
    /// Contract state across an install/sync/update (idle while powered off).
    private(set) var restartNoticeState: RestartNoticeState = .idle
    /// The needs-restart banner line while staged items wait; nil when none.
    private(set) var pendingNoticeLine: String?

    static func storeLocationKey(dataDir: String) -> String {
        "vpod.storeLocation." + dataDir
    }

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

        #if VPOD_PLAY
        // The Play variety manages its own folder; no shared vPod state.
        let appFolderName = "vPod Play"
        #else
        let appFolderName = "vPod"
        #endif
        let appSupport = (FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask).first?.path
                          ?? (NSHomeDirectory() + "/Library/Application Support")) + "/" + appFolderName
        dataDir = env("VPOD_DATA_DIR", appSupport)
        try? FileManager.default.createDirectory(atPath: dataDir, withIntermediateDirectories: true)

        // Default to a folder-backed FAT32 drive (capacity and free space
        // follow the host volume). Keep explicit disk images working for
        // existing installs and tests via VPOD_DRIVE_MODE=image or VPOD_DISK=<file>.
        let explicitDisk = ProcessInfo.processInfo.environment["VPOD_DISK"].flatMap { $0.isEmpty ? nil : $0 }
        let explicitFolder = ProcessInfo.processInfo.environment["VPOD_DRIVE_FOLDER"].flatMap { $0.isEmpty ? nil : $0 }
        let requestedMode = ProcessInfo.processInfo.environment["VPOD_DRIVE_MODE"]
        let envLocation = ProcessInfo.processInfo.environment["VPOD_DRIVE_LOCATION"].flatMap { $0.isEmpty ? nil : $0 }
        // Only use the saved choice when neither explicit test/script folder
        // setting nor a saved location key for another data folder applies.
        let savedLocation = envLocation
            ?? (explicitFolder == nil
                ? UserDefaults.standard.string(forKey: RunnerBridge.storeLocationKey(dataDir: dataDir))
                : nil)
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
            storeLocation = nil
        } else if requestedMode == "image" {
            driveUsesFolder = false
            diskPath = dataDir + "/vpod-drive.img"
            storeLocation = nil
        } else if let location = savedLocation, !location.isEmpty {
            driveUsesFolder = true
            storeLocation = location
            diskPath = RunnerBridge.resolvedDrivePath(forLocation: location)
        } else {
            driveUsesFolder = true
            storeLocation = nil
            diskPath = explicitFolder ?? (dataDir + "/Drive")
        }
        // A chosen location must get its marker from the helper, never from a
        // plain mkdir here: an unmarked .vpod-store is refused by the runner.
        if driveUsesFolder && storeLocation == nil {
            try? FileManager.default.createDirectory(atPath: diskPath, withIntermediateDirectories: true)
        }

        // Host output runs at unity: the listener volume is the guest's own
        // (docs/MEDIA-INTEGRATION.md); the Audio popover slider drives it.
        let envVol = ProcessInfo.processInfo.environment["VPOD_VOLUME"].flatMap { Float($0) }
        audio = CoreAudioPCMPlayer(initialVolume: envVol ?? 1.0)

        if UserDefaults.standard.object(forKey: "vpod.repriseos") != nil {
            repriseosEnabled = UserDefaults.standard.bool(forKey: "vpod.repriseos")
        }
        if let s = UserDefaults.standard.string(forKey: "vpod.guestSystem"),
           let g = GuestSystem(rawValue: s) {
            applyGuestSystem(g, persist: g == .osos)
        }
        if let eSys = ProcessInfo.processInfo.environment["VPOD_SYSTEM"],
           let g = GuestSystem(rawValue: eSys.lowercased()) {
            applyGuestSystem(g, persist: false)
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
        if UserDefaults.standard.object(forKey: "vpod.microphone") != nil {
            microphoneEnabled = UserDefaults.standard.bool(forKey: "vpod.microphone")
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

    /// Run one Python helper to completion. JSON output fills `json`; plain
    /// output (vpod-install-ctl's tab-separated lines) comes back as `message`.
    func runDriveCtlSync(_ args: [String], helper: String = "vpod-drive-ctl", extraEnv: [String: String] = [:]) -> HelperResult {
        let p = Process()
        p.executableURL = URL(fileURLWithPath: "/usr/bin/python3")
        p.arguments = [macosDir + "/" + helper] + args
        p.currentDirectoryURL = URL(fileURLWithPath: rootDir)
        var e = ProcessInfo.processInfo.environment
        e["VPOD_ROOT"] = rootDir
        e["VPOD_DATA_DIR"] = dataDir
        e["VPOD_DISK"] = diskPath
        e["VPOD_DRIVE_MODE"] = driveUsesFolder ? "folder" : "image"
#if VPOD_STORE_BUILD
        e["VPOD_STORE_BUILD"] = "1"
#else
        e["VPOD_STORE_BUILD"] = "0"
#endif
#if VPOD_PLAY && VPOD_STORE_BUILD
        // Store Play installs/updates RepriseOS homebrew from its catalogue;
        // click-wheel and extensions stay off (homebrew + local files only).
        e["VPOD_STORE_PLAY"] = "1"
#endif
#if VPOD_PLAY
        e["VPOD_PLAY"] = "1"
#endif
        if let location = storeLocation { e["VPOD_DRIVE_LOCATION"] = location }
        for (key, value) in extraEnv { e[key] = value }
        e["PATH"] = "/opt/homebrew/sbin:/opt/homebrew/bin:/usr/local/sbin:/usr/local/bin:" + (e["PATH"] ?? "/usr/bin:/bin")
        p.environment = e
        let out = Pipe()
        p.standardOutput = out
        p.standardError = FileHandle.nullDevice
        do {
            try p.run()
        } catch {
            return HelperResult(ok: false, message: error.localizedDescription, json: [:])
        }
        // Read before waiting: a full pipe would otherwise block the helper for good.
        let outData = out.fileHandleForReading.readDataToEndOfFile()
        p.waitUntilExit()
        let errStr = "\(helper) exited with status \(p.terminationStatus)"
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

    /// The record file the install helpers rewrite while they work
    /// (docs/INSTALL-PROGRESS.md): "<pct>\t<phase>\t<done>\t<total>\t<eta>".
    var installProgressPath: String { InstallProgressObserver.path(dataDir: dataDir) }

    /// Run one vpod-install-ctl verb with the shared progress record path in
    /// its environment and report every record through `onProgress` (main
    /// queue). The record, not the coarse phase callbacks, carries the real
    /// percent, byte counts and ETA while a download runs.
    private func runInstallCtlWithProgress(_ args: [String],
                                           onProgress: ((InstallProgressSnapshot) -> Void)?) -> HelperResult {
        let path = installProgressPath
        let observer = InstallProgressObserver(path: path)
        observer.onChange = { snap in
            DispatchQueue.main.async { onProgress?(snap) }
        }
        DispatchQueue.main.async { observer.start() }
        defer { DispatchQueue.main.async { observer.stop() } }
        return runDriveCtlSync(args, helper: "vpod-install-ctl",
                               extraEnv: ["VPOD_PROGRESS_FILE": path])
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
            info.realIpod = (res.json["real_ipod"] as? Bool) ?? false
            if let rb = res.json["rockbox"] as? [String: Any] {
                info.rockboxPresent = (rb["present"] as? Bool) ?? false
                info.rockboxFork = (rb["fork"] as? String) ?? ""
                info.rockboxLabel = (rb["label"] as? String) ?? ""
                info.rockboxVersion = (rb["version"] as? String) ?? ""
            }
            self.isDriveMounted = (info.mountedPath != nil)
            completion(info)
        }
    }

    /// Live Rockbox fork status for this drive: fork identity (podbox, rockpod,
    /// rockbox/generic), backups and whether the drive is an actual iPod Classic.
    func rockboxStatusSync() -> [String: Any] {
        runDriveCtlSync(["rockbox-status", diskPath]).json
    }

    /// Warning before changing the Rockbox build/fork on an actual iPod Classic.
    /// Picking Rockbox itself (which boots the Rockbox on the iPod) or the fork
    /// the iPod already runs is not a change and returns nil.
    func realIpodForkWarning(for system: GuestSystem) -> String? {
        guard [.rockbox, .podbox, .rockpod].contains(system) else { return nil }
        let st = rockboxStatusSync()
        let real = (st["real_ipod"] as? Bool) ?? false
        let detected = (st["fork"] as? String) ?? "rockbox"
        return RockboxForkGuard.forkSwitchWarning(picked: system.rawValue, detected: detected, realIpod: real)
    }

    /// Warning before updating Rockbox on an actual iPod Classic.
    func realIpodUpdateWarning() -> String? {
        let st = rockboxStatusSync()
        return RockboxForkGuard.updateWarning(realIpod: (st["real_ipod"] as? Bool) ?? false)
    }

    /// Human explanation for a runner exit status, from the tail of its log.
    func explainExit(_ code: Int32) -> String {
        var last: String?
        if let fh = try? FileHandle(forReadingFrom: URL(fileURLWithPath: logPath)) {
            defer { try? fh.close() }
            let end = (try? fh.seekToEnd()) ?? 0
            let start = end > 65536 ? end - 65536 : 0
            try? fh.seek(toOffset: start)
            let data = (try? fh.readToEnd()) ?? Data()
            if let text = String(data: data, encoding: .utf8) {
                for line in text.split(separator: "\n").reversed() {
                    let s = String(line)
                    if s.hasPrefix("runner:") || s.hasPrefix("rockbox root:") || s.hasPrefix("vdisk:") {
                        last = s
                        break
                    }
                }
            }
        }
        return RockboxForkGuard.explainExit(code, lastRunnerLine: last, diskPath: diskPath)
    }

    /// True when the drive holds real content — media, artwork or recordings —
    /// beyond the folders and settings vPod seeds. Drives the onboarding
    /// question between keeping what is there and starting fresh.
    func driveHasContent(_ completion: @escaping (Bool) -> Void) {
        runDriveCtl(["info", diskPath]) { res in
            let counts = ["tracks", "videos", "photos"].map { (res.json[$0] as? Int) ?? 0 }
            completion(counts.contains { $0 > 0 })
        }
    }

    /// Start fresh: empty the iPod drive (a root store's selected folder
    /// except .vpod-store, a legacy nested drive, or the app Drive) and
    /// re-seed the folders. The caller stops the guest and closes the drive
    /// first; files outside the selected drive folder are never touched.
    func freshDrive(_ completion: @escaping (HelperResult) -> Void) {
        runDriveCtl(["fresh", diskPath, "--yes"], completion: completion)
    }

    /// Announce a planned guest stop (Start Fresh, Restart Guest): the LCD
    /// shows the restart splash and this status line while vPod is down,
    /// never the frozen last frame.
    func beginPlannedRestart(_ line: String) {
        onStatus?(line)
        restartNoticeState = .restarting
        onStateChanged?()
    }

    /// A planned stop resolved; the caller boots the guest itself.
    func endPlannedRestart() {
        restartNoticeState = .idle
        onStateChanged?()
    }

    // MARK: Drive place (ejection / removal recovery)

    /// True while the drive's place is still reachable — the folder drive's
    /// directory or the legacy image file. A card ejected, a stick unplugged
    /// or a folder deleted makes this false and the guest cannot run.
    func driveAvailable() -> Bool {
        var isDir: ObjCBool = false
        let exists = FileManager.default.fileExists(atPath: diskPath, isDirectory: &isDir)
        return driveUsesFolder ? (exists && isDir.boolValue) : exists
    }

    /// True when the boot that just ended died because the runner could not
    /// open the drive's store — the signature the runner logs before exit
    /// (an uncleanly ejected card back in place, a moved or damaged folder).
    /// Scoped to this boot's log: each start() writes a fresh runner.log.
    private func bootFailedOnDrive() -> Bool {
        guard let data = try? Data(contentsOf: URL(fileURLWithPath: logPath)) else { return false }
        return String(decoding: data.suffix(8192), as: UTF8.self)
            .contains("cannot build the disk")
    }

    /// Re-point the guest after onboarding: `nil` returns to vPod's own
    /// folder. Saves the choice like first-run onboarding does and keeps
    /// path, mode and store consistent without relaunching the app. The
    /// caller stops the guest first and boots it itself when this returns ok.
    @discardableResult
    func reapplyDriveLocation(_ location: String?) -> HelperResult {
        if let location, !location.isEmpty {
            let res = runDriveCtlSync(["init", "--location", location])
            guard res.ok, (res.json["store"] as? Bool) == true else { return res }
            UserDefaults.standard.set(location, forKey: RunnerBridge.storeLocationKey(dataDir: dataDir))
            storeLocation = location
            diskPath = RunnerBridge.resolvedDrivePath(forLocation: location)
            driveUsesFolder = true
        } else {
            UserDefaults.standard.removeObject(forKey: RunnerBridge.storeLocationKey(dataDir: dataDir))
            storeLocation = nil
            diskPath = dataDir + "/Drive"
            driveUsesFolder = true
            try? FileManager.default.createDirectory(atPath: diskPath, withIntermediateDirectories: true)
        }
        return HelperResult(ok: true, message: "Drive location saved", json: ["store": true])
    }

    /// Watch the drive's place while a guest runs: one 2 s poll, one fire.
    /// Fires the drive-removed stop notices, stops the guest the normal way
    /// (never a force-kill first), then hands the app `onDriveRemoved`.
    private func startDriveWatcher() {
        stopDriveWatcher()
        driveVanishFired = false
        let timer = DispatchSource.makeTimerSource(queue: DispatchQueue.global(qos: .utility))
        timer.schedule(deadline: .now() + 2, repeating: 2)
        timer.setEventHandler { [weak self] in
            guard let self else { return }
            guard self.isRunning, self.process?.isRunning == true else {
                self.stopDriveWatcher()
                return
            }
            guard !self.driveVanishFired, !self.driveAvailable() else { return }
            self.driveVanishFired = true
            self.stopDriveWatcher()
            DispatchQueue.main.async { [weak self] in
                guard let self, self.isRunning else { return }
                self.onRestartNotice?(RestartNotice(kind: .driveRemoved, subjects: [],
                                                    phase: .before, effect: .stop))
                self.stop()
                self.onRestartNotice?(RestartNotice(kind: .driveRemoved, subjects: [],
                                                    phase: .done, effect: .stop))
                self.onDriveRemoved?()
            }
        }
        timer.resume()
        driveWatcher = timer
    }

    private func stopDriveWatcher() {
        driveWatcher?.cancel()
        driveWatcher = nil
    }


    /// True when the user supplied their own RepriseOS firmware body. App Store
    /// builds ship none, so the RepriseOS guest row appears only after an import.
    var hasUserRepriseFirmware: Bool {
        FileManager.default.fileExists(atPath: dataDir + "/fw/user-classic/reprise.bin")
    }

    /// Switch active guest firmware and reboot immediately.
    func selectSystem(_ system: GuestSystem) {
        applyGuestSystem(system, persist: true)
        restart()
    }

    /// The stock 2.0.5 firmware is no longer a guest of its own: a stored or
    /// env-forced `.osos` folds into the single iPod Classic entry with the
    /// RepriseOS toggle off.
    private func applyGuestSystem(_ system: GuestSystem, persist: Bool) {
        if system == .osos {
            activeSystem = .reprise
            repriseosEnabled = false
        } else {
            activeSystem = system
        }
        if persist {
            UserDefaults.standard.set(activeSystem.rawValue, forKey: "vpod.guestSystem")
            if system == .osos {
                UserDefaults.standard.set(false, forKey: "vpod.repriseos")
            }
        }
    }

    /// Persist the RepriseOS toggle and reboot the guest.
    func setRepriseosEnabled(_ on: Bool) {
        guard on != repriseosEnabled else { return }
        repriseosEnabled = on
        UserDefaults.standard.set(on, forKey: "vpod.repriseos")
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

    var batteryPassthroughEnabled: Bool { battery.isEnabled }

    /// Toggle host battery/charging passthrough (opt-out, persisted).
    func setBatteryPassthrough(_ on: Bool) {
        battery.setEnabled(on)
        onStateChanged?()
    }

    // MARK: - Gaming Extras (save states, pause, rewind)

    var gamingExtrasEnabled: Bool { GamingExtrasSettings.isEnabled() }

    /// Persistent save-state folder, one per guest, so a state survives an
    /// app restart and a guest switch.
    var gamingSlotsDir: String { dataDir + "/Gaming/" + activeSystem.rawValue }

    /// Toggle Gaming Extras (persisted). The runner reads the setting at
    /// launch, so a running guest restarts to pick it up.
    func setGamingExtras(_ on: Bool) {
        guard on != GamingExtrasSettings.isEnabled() else { return }
        GamingExtrasSettings.setEnabled(on)
        onStateChanged?()
        if isRunning { restart() }
    }

    /// Send one command to the runner's Gaming Extras control file.
    @discardableResult
    func gamingSend(_ verb: String, _ arg: String = "") -> Bool {
        guard isRunning, gamingExtrasEnabled, !runnerTmpPath.isEmpty else { return false }
        gamingSeq = GamingCommand.send(verb, arg, to: runnerTmpPath, seq: gamingSeq)
        return true
    }

    func gamingTogglePause() { gamingSend(gamingState?.paused == true ? "resume" : "pause") }
    func gamingRewindHold(_ on: Bool) { gamingSend("rewind", on ? "on" : "off") }
    func gamingStep(_ forward: Bool) { gamingSend("rewind", forward ? "fwd" : "back") }
    func gamingSave(_ slot: String) { gamingSend("save", slot) }
    func gamingLoad(_ slot: String) { gamingSend("load", slot) }
    func gamingDelete(_ slot: String) { gamingSend("delete", slot) }
    func gamingQuickSave() { gamingSend("save", "quick") }
    func gamingQuickLoad() { gamingSend("load", "quick") }

    private func startGamingWatcher(token: UInt64) {
        stopGamingWatcher()
        gamingSeq = 0
        gamingState = nil
        guard GamingExtrasSettings.isEnabled() else { return }
        let timer = DispatchSource.makeTimerSource(queue: .main)
        timer.schedule(deadline: .now() + 0.15, repeating: 0.2)
        timer.setEventHandler { [weak self] in
            guard let self, self.sessionToken == token, self.isRunning else { return }
            guard let st = GamingCommand.readState(from: self.runnerTmpPath) else { return }
            if st != self.gamingState {
                self.gamingState = st
                self.onGamingState?(st)
            }
        }
        timer.resume()
        gamingTimer = timer
    }

    private func stopGamingWatcher() {
        gamingTimer?.cancel()
        gamingTimer = nil
    }

    /// Share the Mac's microphone with the guest as a voice-recorder
    /// accessory (Voice Memos). Opt-out preference; applies without a restart.
    func setMicrophoneEnabled(_ on: Bool) {
        microphoneEnabled = on
        UserDefaults.standard.set(on, forKey: "vpod.microphone")
        if on {
            if microphone == nil && !micFifoPath.isEmpty {
                microphone = HostMicrophone(fifoPath: micFifoPath)
            }
            startMicrophone()
        } else {
            microphone?.stop()
            microphone = nil
            writeMicrophoneState(false)
        }
        onStateChanged?()
    }

    /// Start capture and mirror its state into $PODIUM_ACCESSORY_DIR/mic: the
    /// runner presents the accessory only while capture actually runs.
    private func startMicrophone() {
        guard microphoneEnabled, let mic = microphone else { return }
        mic.onStateChange = { [weak self] state in
            guard let self, self.microphone === mic else { return }
            self.writeMicrophoneState(state.isCapturing)
            self.onStateChanged?()
        }
        mic.start()
    }

    /// Write the runner's accessory state file whole ("on"/"off"), so a
    /// half-written file can never half-enable the capture input (acc.c).
    private func writeMicrophoneState(_ on: Bool) {
        guard !accessoryDir.isEmpty else { return }
        let path = accessoryDir + "/mic"
        let tmp = path + ".tmp"
        try? (on ? "on\n" : "off\n").write(toFile: tmp, atomically: false, encoding: .utf8)
        try? FileManager.default.removeItem(atPath: path)
        try? FileManager.default.moveItem(atPath: tmp, toPath: path)
    }

    /// Start the active guest firmware inside the production S5L8702 runner.
    func start() {
        stop()
        let token = sessionToken
        isPoweredOff = false
        // A stored location on a volume that is gone must say so, not spawn a
        // runner that exits 1 ("Guest exited (1)").
        guard driveAvailable() else {
            restartNoticeState = .idle
            onStatus?("Drive folder not found: \(diskPath) — connect the volume or choose a location in Drive & Folder Sync.")
            onStateChanged?()
            return
        }
        onStatus?("Preparing \(activeSystem.shortName)…")
        onStateChanged?()

        DispatchQueue.global(qos: .userInitiated).async { [weak self] in
            guard let self, self.isCurrentSession(token) else { return }
            let prep = self.runDriveCtlSync(
                ["prepare-guest", self.activeSystem.rawValue, self.diskPath],
                extraEnv: ["VPOD_REPRISEOS": self.repriseosEnabled ? "1" : "0"])
            guard prep.ok, let bodyPath = prep.json["body"] as? String else {
                DispatchQueue.main.async {
                    guard self.isCurrentSession(token) else { return }
                    self.onStatus?("Prepare failed: \(prep.message)")
                    self.onStateChanged?()
                }
                return
            }
            let extraEnv = (prep.json["env"] as? [String: String]) ?? [:]
            let bootRaw = (prep.json["system"] as? String) ?? self.activeSystem.rawValue
            let requested = (prep.json["requested"] as? String) ?? self.activeSystem.rawValue
            let label = (prep.json["label"] as? String) ?? self.activeSystem.shortName
            let realIpod = (prep.json["real_ipod"] as? Bool) ?? false
            DispatchQueue.main.async {
                guard self.isCurrentSession(token) else { return }
                if let bootSystem = GuestSystem(rawValue: bootRaw), bootSystem != self.activeSystem {
                    // The fork detected on the drive (e.g. PodBox on a real iPod)
                    // drives which Rockbox variant boots.
                    self.activeSystem = bootSystem
                    UserDefaults.standard.set(bootSystem.rawValue, forKey: "vpod.guestSystem")
                    self.onStateChanged?()
                }
                if realIpod && requested != bootRaw {
                    self.onStatus?("Using \(label) — booting…")
                }
                self.launchRunner(bodyPath: bodyPath, extraEnv: extraEnv)
            }
        }
    }

    /// Stop and re-launch the active guest cleanly. A confirmed restart gets
    /// the graceful splash: the LCD says "Restarting iPod…" while vPod is
    /// down, never the frozen last frame.
    func restart() {
        guard !isDriveMounted else {
            onStatus?("Unmount drive in Finder before booting")
            return
        }
        beginPlannedRestart(isStoreBuild ? "Restarting…" : "Restarting iPod…")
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
        runnerTmpPath = tmp
        logPath = tmp + "runner.log"
        poweroffFlagPath = tmp + "poweroff.flag"
        let powerJSONPath = tmp + "power.json"
        battery.attach(path: powerJSONPath)
        let videoHelperPath = buildDir + "/podium-video"
        let micFifo = tmp + "mic.fifo"
        accessoryDir = tmp + "accessory"
        try? FileManager.default.createDirectory(atPath: accessoryDir, withIntermediateDirectories: true)
        unlink(micFifo)
        micFifoPath = mkfifo(micFifo, 0o600) == 0 ? micFifo : ""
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
        // Host output latency the movie picture compensates: measured 258 ms
        // mean on CoreAudioPCMPlayer (ring cushion ~120 ms + four 1536-frame
        // AudioQueue buffers ~112 ms + device ~14 ms; renders/VPOD-46).
        e["VPOD_AV_LAG_MS"] = e["VPOD_AV_LAG_MS"] ?? "255"
        // The runner saves its disk and exits when this app goes away.
        e["HIBERNATE_ON_EOF"] = "1"
        e["CLICKER"] = clickerEnabled ? "1" : "0"
        e["VPOD_MACHINE"] = "classic"
        e["VPOD_ROOT"] = rootDir
        e["VPOD_DATA_DIR"] = dataDir
        e["VPOD_DISK"] = diskPath
        e["VPOD_USB_VBUS"] = e["VPOD_USB_VBUS"] ?? "0"
        e["PODIUM_POWER_JSON"] = powerJSONPath
        // Host video decode (VideoToolbox helper) and host microphone capture.
        if FileManager.default.fileExists(atPath: videoHelperPath) {
            e["PODIUM_VIDEO"] = videoHelperPath
        }
        e["PODIUM_ACCESSORY_DIR"] = accessoryDir
        if !micFifoPath.isEmpty {
            e["PODIUM_MIC_CAPTURE"] = micFifoPath
        }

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
#if VPOD_STORE_BUILD
        e["VPOD_STORE_BUILD"] = "1"
#else
        e["VPOD_STORE_BUILD"] = "0"
#endif
#if VPOD_PLAY && VPOD_STORE_BUILD
        // Store Play installs/updates RepriseOS homebrew from its catalogue;
        // click-wheel and extensions stay off (homebrew + local files only).
        e["VPOD_STORE_PLAY"] = "1"
#endif
#if VPOD_PLAY
        e["VPOD_PLAY"] = "1"
#endif
        if let location = storeLocation { e["VPOD_DRIVE_LOCATION"] = location }
        e["VPOD_RADIO_CTL"] = macosDir + "/vpod-host-ctl"
        e["VPOD_INSTALL_CTL"] = macosDir + "/vpod-install-ctl"
        e["VPOD_LIBRARY_CTL"] = macosDir + "/vpod-library-ctl"
        e["VPOD_POWEROFF_FLAG"] = poweroffFlagPath
        e["PATH"] = "/opt/homebrew/sbin:/opt/homebrew/bin:/usr/local/sbin:/usr/local/bin:" + (e["PATH"] ?? "/usr/bin:/bin")

        if driveUsesFolder {
            e["VDISK"] = diskPath
            e["VDISK_SECTOR_SIZE"] = "4096"
            e.removeValue(forKey: "VDISK_SIZE_MB")
            e.removeValue(forKey: "VDISK_FREE_MB")
            // media.c resolves the movie the guest opened to a host path
            // through PODIUM_MEDIA (the folder drive is the volume root);
            // without it the host decoder never finds the film on the Mac.
            e["PODIUM_MEDIA"] = diskPath
            let stagedFw = buildDir + "/staged-firmware/Firmware-38.9.0.5"
            let cacheFw = rootDir + "/firmware/.cache/classic/qemu/Firmware-38.9.0.5"
            if FileManager.default.fileExists(atPath: stagedFw) {
                e["VDISK_FIRMWARE"] = stagedFw
            } else if FileManager.default.fileExists(atPath: cacheFw) {
                e["VDISK_FIRMWARE"] = cacheFw
            }
        }
        // Gaming Extras: save states, pause and rewind (docs/GAMING-EXTRAS.md).
        // The runner stays off unless the setting is on; the slot folder is
        // persistent so states outlive app restarts and guest switches.
        if GamingExtrasSettings.isEnabled() {
            let slots = gamingSlotsDir
            try? FileManager.default.createDirectory(atPath: slots, withIntermediateDirectories: true)
            e["VPOD_GAMING_EXTRAS"] = "1"
            e["VPOD_GAMING_DIR"] = slots
            e["VPOD_GAMING_GAME"] = activeSystem.rawValue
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
                self.stopGamingWatcher()
                self.audio.flush()
                if !self.isPoweredOff {
                    if self.bootFailedOnDrive() {
                        self.onBootFailed?()
                    } else {
                        self.onExit?(p.terminationStatus)
                    }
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
        if !piezoClickerOn { applyClickerState(true) } // a fresh runner starts with the clicker on
        // A planned stop (Start Fresh, Restart Guest) resolved: the boot is
        // the completion, so the restarting splash hands back to the guest.
        restartNoticeState = (restartNoticeState == .restarting) ? .running : restartNoticeState
        if isHoldOn { send(UInt8(ascii: "L")) } // restore physical switch position
        onStatus?("Booting \(activeSystem.shortName)…")
        // The voice-recorder accessory stays hidden until capture is running.
        writeMicrophoneState(false)
        if !micFifoPath.isEmpty && microphoneEnabled {
            microphone = HostMicrophone(fifoPath: micFifoPath)
            startMicrophone()
        } else {
            microphone = nil
        }
        onStateChanged?()

        // Tell the runner our audio route is speaker ('s') so clicker ticks mix cleanly.
        sendRaw("~s")

        // Stream raw PCM audio from stdout into CoreAudioPCMPlayer.
        let pcmHandle = outPcm.fileHandleForReading
        DispatchQueue.global(qos: .userInteractive).async { [weak self] in
            while true {
                // This block lives as long as the guest. Without a pool of its
                // own, every chunk read stays in memory until the guest stops.
                let more = autoreleasepool { () -> Bool in
                    let chunk = pcmHandle.availableData
                    guard !chunk.isEmpty, let self, self.sessionToken == token else { return false }
                    self.audio.enqueue(chunk)
                    return true
                }
                if !more { break }
            }
        }

        // Read IPF1 frames & IPE1 events from frames.fifo.
        let fifo = fifoPath
        DispatchQueue.global(qos: .userInitiated).async { [weak self] in
            self?.readFrames(fifoPath: fifo, token: token)
        }

        startPoweroffWatcher(flagPath: poweroffFlagPath, token: token)
        startDriveWatcher()
        startGamingWatcher(token: token)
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

    /// One guest piezo pulse: the only source of trackpad click feedback.
    /// Pulses closer than 20 ms merge into one; the pitch and length shape
    /// the tone or the public haptic pattern.
    func applyPiezoClick(hz: Int, durMs: Int, now: TimeInterval = CACurrentMediaTime()) {
        if now - lastHapticTime < 0.020 { return }
        lastHapticTime = now
        taptic.click(hz: hz, durMs: durMs)
    }

    /// The guest's Clicker setting changed (FRAMEOUT_EVENT_CLICKER).
    func applyClickerState(_ on: Bool) {
        guard piezoClickerOn != on else { return }
        piezoClickerOn = on
        onPiezoClickerChanged?(on)
    }

    private func handleEvent(kind: UInt16, value: UInt32, token: UInt64) {
        switch kind {
        case 2: // FRAMEOUT_EVENT_VOLUME — guest listener volume (cB, 0xffff mute)
            let cb = value & 0xffff
            DispatchQueue.main.async { [weak self] in
                guard let self, self.sessionToken == token else { return }
                self.guestVolumeCb = cb
                self.volumeStallTicks = 0
                self.onGuestVolume?(cb)
            }
        case 9: // FRAMEOUT_EVENT_TRACK — the guest opened a track; path in $RUNNER_TMP/nowplaying
            let tmp = runnerTmpPath
            DispatchQueue.global(qos: .userInitiated).async { [weak self] in
                let path = RunnerBridge.readNowPlayingPath(tmp)
                DispatchQueue.main.async { [weak self] in
                    guard let self, self.sessionToken == token else { return }
                    self.nowPlayingPath = path
                    self.onTrackChanged?(path)
                }
            }
        case 10: // FRAMEOUT_EVENT_PLAYSTATE — guest audio playing (1) or paused/stopped (0)
            let playing = value != 0
            DispatchQueue.main.async { [weak self] in
                guard let self, self.sessionToken == token else { return }
                self.guestPlaying = playing
                self.onPlayStateChanged?(playing)
            }
        case 1: // FRAMEOUT_EVENT_CLICK — haptics driven strictly by guest piezo (hz<<16 | durMs)
            let hz = Int((value >> 16) & 0xffff)
            let durMs = Int(value & 0xffff)
            DispatchQueue.main.async { [weak self] in
                guard let self, self.sessionToken == token else { return }
                self.applyPiezoClick(hz: hz, durMs: durMs)
            }
        case 8: // FRAMEOUT_EVENT_CLICKER — the guest's piezo clicker state (1 on, 0 Off)
            let on = value != 0
            DispatchQueue.main.async { [weak self] in
                guard let self, self.sessionToken == token else { return }
                self.applyClickerState(on)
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
        case 7: // FRAMEOUT_EVENT_GAME_LIFE — a click-wheel game started (1) or ended (0)
            let started = value == 1
            DispatchQueue.main.async { [weak self] in
                guard let self, self.sessionToken == token else { return }
                self.onGameLife?(started)
            }
        default:
            break
        }
    }

    /// Apply staged Get More items while guest is stopped, then reboot. The
    /// caller passes kind/subjects when the user picked them in this app; a
    /// guest-requested apply names itself from the staged metas (--pending).
    private func applyStagedAndRestart(kind: RestartNoticeKind = .guestRequest,
                                       subjects: [String]? = nil,
                                       onPhase: ((String) -> Void)? = nil,
                                       onProgress: ((InstallProgressSnapshot) -> Void)? = nil,
                                       completion: ((HelperResult) -> Void)? = nil) {
        DispatchQueue.global(qos: .userInitiated).async { [weak self] in
            guard let self else { return }
            let rows = subjects != nil ? [] : self.pendingInstalls()
            let names = subjects ?? self.subjectNames(rows)
            DispatchQueue.main.async { [weak self] in
                guard let self else { return }
                // Before-notice for the guest-requested path only: the host
                // asked paths were confirmed (or announced) by their caller.
                if !names.isEmpty && kind.notifiesBeforeRunning {
                    self.onRestartNotice?(RestartNotice(kind: kind, subjects: names, phase: .before))
                    self.onStatus?("Finishing \(names.joined(separator: ", "))…")
                }
                self.restartNoticeState = .restarting
                self.pendingNoticeLine = nil
                self.onStateChanged?()
                self.stop()
                let token = self.sessionToken
                self.onStatus?("Installing staged items…")
                onPhase?("applying")
                DispatchQueue.global(qos: .userInitiated).async { [weak self] in
                    guard let self else { return }
                    let res = self.runInstallCtlWithProgress(["--apply", self.diskPath], onProgress: onProgress)
                    DispatchQueue.main.async { [weak self] in
                        guard let self else { return }
                        // Change game or another stop cancelled this restart:
                        // leave the guest stopped. The staged apply still ran.
                        if !self.isCurrentSession(token) {
                            self.restartNoticeState = .idle
                            self.onStateChanged?()
                            completion?(res)
                            return
                        }
                        onPhase?("restarting")
                        self.start()
                        if res.ok {
                            self.restartNoticeState = .running
                            if !names.isEmpty {
                                self.onRestartNotice?(RestartNotice(kind: kind, subjects: names, phase: .done))
                            }
                        } else {
                            self.restartNoticeState = names.isEmpty ? .running : .needsRestart
                            if !names.isEmpty {
                                self.pendingNoticeLine = RestartNotice(kind: kind, subjects: names,
                                                                       phase: .before).pendingLine()
                            }
                        }
                        self.onStateChanged?()
                        completion?(res)
                    }
                }
            }
        }
    }

    /// Staged actions as (id, kind, action, name) rows from --pending: reads
    /// only the staging folder, so it names a pending restart offline.
    func pendingInstalls() -> [(id: String, kind: String, action: String, name: String)] {
        let res = runDriveCtlSync(["--pending"], helper: "vpod-install-ctl")
        return res.message.split(separator: "\n").compactMap { line in
            let col = line.split(separator: "\t", omittingEmptySubsequences: false).map(String.init)
            guard col.count >= 3, !col[0].isEmpty else { return nil }
            return (col[0], col[1], col[2], col.count > 3 ? col[3] : "")
        }
    }

    /// Catalog names for a notice, falling back to ids the meta predates.
    private func subjectNames(_ rows: [(id: String, kind: String, action: String, name: String)]) -> [String] {
        rows.map { $0.name.isEmpty ? $0.id : $0.name }
    }

    /// Get More catalog rows: kind, id, name, version, bytes, state.
    /// `forceRefresh` re-fetches the remote catalog first, so newly listed
    /// titles appear without waiting for the cache TTL.
    func fetchCatalog(forceRefresh: Bool = false,
                      completion: @escaping ([[String]]) -> Void) {
        DispatchQueue.global(qos: .userInitiated).async { [weak self] in
            guard let self else { return }
            if forceRefresh {
                _ = self.runDriveCtlSync(["--update-all"], helper: "vpod-install-ctl")
            }
            let res = self.runDriveCtlSync(["--list", "all"], helper: "vpod-install-ctl")
            let rows = res.message.split(separator: "\n")
                .map { $0.split(separator: "\t", omittingEmptySubsequences: false).map(String.init) }
                .filter { $0.count == 6 }
            DispatchQueue.main.async { completion(rows) }
        }
    }

    /// Download or mark one catalog item while the guest keeps running, then
    /// apply it with the guest stopped and restart. A failed download leaves
    /// the guest alone. `subjects` carries the catalog names for the notice.
    func changeCatalogItem(kind: String, id: String, remove: Bool, subjects: [String]? = nil,
                           onPhase: ((String) -> Void)? = nil,
                           onProgress: ((InstallProgressSnapshot) -> Void)? = nil,
                           completion: @escaping (HelperResult) -> Void) {
        let noticeKind = RestartNoticeKind(catalogKind: kind, remove: remove)
        DispatchQueue.main.async { onPhase?("staging") }
        DispatchQueue.global(qos: .userInitiated).async { [weak self] in
            guard let self else { return }
            let res = remove
                ? self.runDriveCtlSync(["--remove", kind, id], helper: "vpod-install-ctl")
                : self.runInstallCtlWithProgress(["--stage", kind, id], onProgress: onProgress)
            DispatchQueue.main.async {
                if res.ok {
                    self.applyStagedAndRestart(kind: noticeKind, subjects: subjects,
                                               onPhase: onPhase, onProgress: onProgress,
                                               completion: completion)
                } else { completion(res) }
            }
        }
    }

    /// Stop the guest, write a validated .ics calendar to the drive with
    /// vpod-drive-ctl, then start the guest again. `name` nil keeps the
    /// picked file's name (import); otherwise writes Calendars/<name> (sync).
    func saveCalendar(icsPath: String, name: String?, completion: @escaping (HelperResult) -> Void) {
        DispatchQueue.main.async { [weak self] in
            guard let self else { return }
            guard !self.isDriveMounted else {
                completion(HelperResult(ok: false,
                                        message: "Close the Open Drive first, then try the calendar again.",
                                        json: [:]))
                return
            }
            let wasRunning = self.isRunning
            if wasRunning { self.stop() }
            let disk = self.diskPath
            self.onStatus?("Writing the calendar…")
            DispatchQueue.global(qos: .userInitiated).async { [weak self] in
                guard let self else { return }
                let args = name != nil
                    ? ["calendar-sync", icsPath, disk]
                    : ["calendar-import", icsPath, disk]
                let res = self.runDriveCtlSync(args)
                DispatchQueue.main.async { [weak self] in
                    guard let self else { return }
                    if wasRunning { self.start() }
                    completion(res)
                }
            }
        }
    }

    /// Check a local zip or .ipg game bundle before asking: returns the
    /// bundle's kind, id and name, or nil with the reason it was refused.
    func inspectLocalGame(path: String, completion: @escaping ([String]?, String?) -> Void) {
        DispatchQueue.global(qos: .userInitiated).async { [weak self] in
            guard let self else { return }
            let res = self.runDriveCtlSync(["--inspect-file", path], helper: "vpod-install-ctl")
            DispatchQueue.main.async {
                let cols = res.message.split(separator: "\n").first?
                    .split(separator: "\t", omittingEmptySubsequences: false).map(String.init) ?? []
                if res.ok, cols.count >= 4, cols[0] == "ok" {
                    completion([cols[1], cols[2], cols[3]], nil)
                } else {
                    completion(nil, res.message.replacingOccurrences(of: "error\t", with: ""))
                }
            }
        }
    }

    /// Stage a local zip or .ipg game bundle, apply it with the guest
    /// stopped and restart, under the restart-notice contract.
    func installLocalGame(path: String, kind: String, name: String,
                          onPhase: ((String) -> Void)? = nil,
                          onProgress: ((InstallProgressSnapshot) -> Void)? = nil,
                          completion: @escaping (HelperResult) -> Void) {
        let noticeKind = RestartNoticeKind(catalogKind: kind, remove: false)
        DispatchQueue.main.async { onPhase?("staging") }
        DispatchQueue.global(qos: .userInitiated).async { [weak self] in
            guard let self else { return }
            let res = self.runInstallCtlWithProgress(["--install-file", path], onProgress: onProgress)
            DispatchQueue.main.async {
                if res.ok {
                    self.applyStagedAndRestart(kind: noticeKind, subjects: [name],
                                               onPhase: onPhase, onProgress: onProgress,
                                               completion: completion)
                } else { completion(res) }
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

    /// The track path the runner wrote for its last FRAMEOUT_EVENT_TRACK.
    private static func readNowPlayingPath(_ tmp: String) -> String {
        guard let text = try? String(contentsOfFile: tmp + "nowplaying", encoding: .utf8) else { return "" }
        return text.split(separator: "\n", maxSplits: 1).first.map(String.init)?
            .trimmingCharacters(in: .whitespacesAndNewlines) ?? ""
    }

    /// Drive the guest's volume from the host slider (0...1). The runner sends
    /// the Mikey inline-remote volume keys (V/N) and the guest's own reported
    /// level closes the loop, so the slider never runs ahead of the guest.
    func setGuestVolume(percent: Double) {
        volumeTargetPercent = max(0, min(1, percent))
        volumeStallTicks = 0
        volumeLastStepCb = guestVolumeCb
        startVolumeTimer()
        stepGuestVolume()
    }

    private func startVolumeTimer() {
        guard volumeTimer == nil else { return }
        let t = DispatchSource.makeTimerSource(queue: .main)
        t.schedule(deadline: .now() + 0.04, repeating: 0.04)
        t.setEventHandler { [weak self] in self?.stepGuestVolume() }
        t.resume()
        volumeTimer = t
    }

    private func stopVolumeTimer() {
        volumeTimer?.cancel()
        volumeTimer = nil
    }

    /// One closed-loop step: press the Mikey volume key the guest's reported
    /// level calls for, at most one press per 40 ms. Stops at the target or
    /// when the guest stops responding (its volume limit caps the level).
    private func stepGuestVolume() {
        guard let target = volumeTargetPercent else { stopVolumeTimer(); return }
        guard isRunning, !isHoldOn else { return }
        if guestVolumeCb != volumeLastStepCb {
            volumeLastStepCb = guestVolumeCb
            volumeStallTicks = 0
        }
        let step = GuestVolume.step(fromCb: guestVolumeCb, toPercent: target)
        switch step {
        case .none:
            stopVolumeTimer()
        case .up, .down:
            if volumeStallTicks >= 15 { stopVolumeTimer(); return }
            volumeStallTicks += 1
            sendRaw(step == .up ? "Vv" : "Nn")
        }
    }

    /// A transport command from Now Playing / media keys. Active app: Click
    /// Wheel buttons; background: the Mikey inline-remote signal for
    /// play/pause. Routing table: docs/MEDIA-INTEGRATION.md.
    @discardableResult
    func handleMediaCommand(_ command: MediaCommand, active: Bool) -> Bool {
        guard isRunning, !isHoldOn else { return false }
        switch MediaKeys.action(for: command, active: active, playing: guestPlaying) {
        case .none:
            return true
        case .raw(let bytes):
            sendRaw(bytes)
            return true
        case .press(let bytes, let delay):
            press(bytes, releaseDelay: delay)
            return true
        }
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
        stopDriveWatcher()
        stopGamingWatcher()
        battery.detach()
        microphone?.stop()
        microphone = nil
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
        stopVolumeTimer()
        volumeTargetPercent = nil
        guestPlaying = false
        audio.flush()
        // Callers edit the drive or quit right after this, so wait until the
        // runner has written its disk back. Three seconds bounds a hung guest.
        if let proc, proc.isRunning {
            proc.terminate()
            let deadline = Date().addingTimeInterval(3)
            while proc.isRunning && Date() < deadline { usleep(10_000) }
            if proc.isRunning { kill(proc.processIdentifier, SIGKILL) }
        }
        try? lh?.close()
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
    /// `files` carries an Add To Library pick: an explicit list of songs,
    /// copied into iPod_Control/Music the iTunes way by the same helper.
    func syncFolders(music: String?, videos: String?, photos: String?,
                     files: [String]? = nil, completion: @escaping (HelperResult) -> Void) {
        let wasRunning = isRunning
        if wasRunning {
            onRestartNotice?(RestartNotice(kind: .librarySync, subjects: [], phase: .before))
            restartNoticeState = .restarting
            onStateChanged?()
        }
        stop()
        onStatus?(files != nil ? "Adding to the library…" : "Syncing library to iTunesDB…")
        var args = ["sync", diskPath]
        if let m = music, !m.isEmpty { args += ["--music", m] }
        if let v = videos, !v.isEmpty { args += ["--videos", v] }
        if let p = photos, !p.isEmpty { args += ["--photos", p] }
        var pickedList: String?
        if let files, !files.isEmpty {
            let list = dataDir + "/add-to-library.txt"
            try? files.joined(separator: "\n").write(toFile: list, atomically: true, encoding: .utf8)
            args += ["--filelist", list]
            pickedList = list
        }
        runDriveCtl(args) { [weak self] res in
            guard let self else { return }
            if let pickedList { try? FileManager.default.removeItem(atPath: pickedList) }
            completion(res)
            if wasRunning && !self.isDriveMounted {
                self.start()
                if res.ok {
                    self.restartNoticeState = .running
                    self.onRestartNotice?(RestartNotice(kind: .librarySync, subjects: [], phase: .done))
                }
            } else if !wasRunning {
                self.restartNoticeState = .idle
            }
            self.onStateChanged?()
        }
    }

    /// Add To Library (Drive popover + Device menu): the user picks songs or
    /// folders; the same flow stops the guest, copies the files into
    /// iPod_Control/Music the iTunes way, rebuilds the signed iTunesDB and
    /// brings the guest back under the library-sync notice.
    func addToLibrary(_ paths: [String], completion: @escaping (HelperResult) -> Void) {
        syncFolders(music: nil, videos: nil, photos: nil, files: paths, completion: completion)
    }

    /// Trigger RepriseOS or Rockbox update from the GUI and resume cleanly.
    /// `label` is the user-facing name for the notice ("RepriseOS", "Rockbox").
    func updateFirmware(target: String, label: String? = nil, completion: @escaping (HelperResult) -> Void) {
        let display = label ?? target
        let wasRunning = isRunning
        if wasRunning {
            onRestartNotice?(RestartNotice(kind: .firmwareUpdate, subjects: [display], phase: .before))
            restartNoticeState = .restarting
            onStateChanged?()
        }
        stop()
        onStatus?("Updating \(target)…")
        runDriveCtl(["update", target, diskPath]) { [weak self] res in
            guard let self else { return }
            completion(res)
            if wasRunning && !self.isDriveMounted {
                self.start()
                if res.ok {
                    self.restartNoticeState = .running
                    self.onRestartNotice?(RestartNotice(kind: .firmwareUpdate, subjects: [display], phase: .done))
                }
            } else if !wasRunning {
                self.restartNoticeState = .idle
            }
            self.onStateChanged?()
        }
    }
}
