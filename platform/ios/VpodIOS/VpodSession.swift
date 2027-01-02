// One running guest inside the app: drive setup, the in-process runner,
// frame and event delivery, and PCM playback. Callbacks arrive on the main
// thread. The drive is always the app's own folder, because the runner's
// folder drive may rewrite or delete files in it.

#if canImport(UIKit) && os(iOS)
import Foundation
import AVFoundation
import CoreAudio
import Accelerate
import CoreGraphics

extension VpodGuestSystem {
    var title: String {
        switch self {
        case .repriseOS: return "iPod Classic"
        case .rockbox: return "Rockbox"
        case .osos: return "iPod Classic"
        case .podbox: return "PodBox"
        case .rockpod: return "RockPod"
        }
    }
}

final class VpodSession {
    var onFrame: ((CGImage) -> Void)?
    var onEvent: ((UInt16, UInt32) -> Void)?
    var onStatus: ((String) -> Void)?
    var onStopped: ((_ reset: Bool) -> Void)?

    let bundled = Bundle.main.bundleURL.appendingPathComponent("firmware")
    private let docs = FileManager.default.urls(for: .documentDirectory, in: .userDomainMask)[0]
    var drive: URL { docs.appendingPathComponent("Drive") }
    /// Tracks wait here until the guest is stopped; vdisk owns the drive while it runs.
    var pending: URL { docs.appendingPathComponent("Import") }
    /// Firmware the owner added through Files or the picker.
    var userFirmware: URL { docs.appendingPathComponent("Firmware") }

    /// True when the drive holds real content beyond the folders vPod seeds.
    var driveHasContent: Bool { VpodStorage.driveHasContent(drive) }

    /// Empty vPod's own drive files, then report on the main thread (nil error,
    /// or a sentence). Stops a running guest first, because the guest owns the
    /// drive while it runs; files outside the drive are never touched.
    func startFresh(_ done: @escaping (String?) -> Void) {
        work.async { [self] in
            guard stopRunner() else {
                DispatchQueue.main.async { done("The previous guest is still stopping. Try again in a moment.") }
                return
            }
            running = false
            do {
                _ = try VpodStorage.startFresh(drive)
                DispatchQueue.main.async {
                    self.onStopped?(false)
                    done(nil)
                }
            } catch {
                DispatchQueue.main.async { done("Could not start fresh: \(error.localizedDescription)") }
            }
        }
    }

    private let work = DispatchQueue(label: "vpod.session")
    private let lock = NSLock()
    private var latest: CGImage?
    private var generation = 0
    private var pumping = false
    private let audio = VpodAudio()
    /// True when init found Documents/Drive missing and made it again —
    /// the Drive folder was deleted in Files. The app shows one alert about
    /// it after onboarding would have run (never on a fresh install).
    var driveRecreated = false

    /// True while the Drive folder exists. A deletion in Files while the
    /// guest runs leaves it writing into air; the app checks this.
    var drivePresent: Bool { FileManager.default.fileExists(atPath: drive.path) }

    private(set) var running = false

    var muted: Bool {
        get { audio.muted }
        set { audio.muted = newValue }
    }

    init() {
        driveRecreated = !FileManager.default.fileExists(atPath: drive.path)
        for d in [drive, pending, userFirmware] {
            try? FileManager.default.createDirectory(at: d, withIntermediateDirectories: true)
        }
    }

    func firmware(_ name: String) -> URL? {
        [userFirmware, bundled].map { $0.appendingPathComponent(name) }
            .first { FileManager.default.fileExists(atPath: $0.path) }
    }

    /// The Classic firmware partition, which carries the fonts.
    private func partition(in dir: URL) -> URL? {
        let names = (try? FileManager.default.contentsOfDirectory(atPath: dir.path)) ?? []
        return names.first { $0.hasPrefix("Firmware-") || $0 == "classic-rsrc.img" }.map { dir.appendingPathComponent($0) }
    }

    private var lastStep = 0.0
    private var liftPending = false
    private var liftID = 0

    /// Main thread only. A lift that follows a wheel step within about 50 ms
    /// made RepriseOS drop that step, so such a lift waits. Any later key
    /// sends the waiting lift first and keeps the order.
    func send(_ bytes: [UInt8]) {
        guard running, !bytes.isEmpty else { return }
        flushLift()
        let now = ProcessInfo.processInfo.systemUptime
        let wait = 0.06 - (now - lastStep)
        if bytes == [VpodKeyByte.touchLift] && wait > 0 {
            liftPending = true
            liftID += 1
            let id = liftID
            DispatchQueue.main.asyncAfter(deadline: .now() + wait) { [weak self] in
                if self?.liftID == id { self?.flushLift() }
            }
            return
        }
        if bytes[0] == UInt8(ascii: "@") { lastStep = now }
        _ = vpod_ios_send_keys(bytes, bytes.count)
    }

    private func flushLift() {
        guard liftPending else { return }
        liftPending = false
        _ = vpod_ios_send_keys([VpodKeyByte.touchLift], 1)
    }

    /// Stop any running guest, import waiting tracks and boot `system`.
    /// With `repriseos` off, iPod Classic boots the stock firmware instead of
    /// the RepriseOS body (the app's RepriseOS toggle); forks are unaffected.
    private var gamingSeq = 0

    func gamingState() -> VpodGamingState {
        let tmp = NSTemporaryDirectory() + "vpod"
        return VpodGamingCommand.readState(from: tmp) ?? .empty
    }

    @discardableResult
    func sendGamingCommand(_ verb: String, _ arg: String = "") -> Int {
        let tmp = NSTemporaryDirectory() + "vpod"
        gamingSeq = VpodGamingCommand.send(verb, arg, to: tmp, seq: gamingSeq)
        return gamingSeq
    }

    func start(_ system: VpodGuestSystem, mode: VpodEmulationMode, repriseos: Bool = true,
               gamingExtras: Bool = false, gamingGame: String = "") {
        running = false
        liftPending = false
        generation += 1
        let gen = generation
        let bodyName = (system == .repriseOS && !repriseos) ? "osos.bin" : system.rawValue
        guard let body = firmware(bodyName) else {
            onStatus?("\(system.title) is not installed.\nAdd \(bodyName) in Controls.")
            return
        }
        onStatus?("Starting \(system.title)…")
        work.async { [self] in
            guard stopRunner() else { status("The previous guest is still stopping. Try Restart.", gen); return }
            let dir = body.deletingLastPathComponent()
            let fm = FileManager.default
            if dir == userFirmware { // user firmware still needs the bundled seed and extensions
                for f in ["Preferences.seed", "extensions", ".rockbox"] where !fm.fileExists(atPath: dir.appendingPathComponent(f).path) {
                    try? fm.copyItem(at: bundled.appendingPathComponent(f), to: dir.appendingPathComponent(f))
                }
            }
            if let waiting = try? fm.contentsOfDirectory(atPath: pending.path), !waiting.isEmpty {
                status("Importing music…", gen)
                if vpod_ios_import_tracks(drive.path, pending.path) == 0 {
                    for f in waiting { try? fm.removeItem(at: pending.appendingPathComponent(f)) }
                } else {
                    status("Music import failed. The files stay in the Import folder.", gen)
                    sleep(2)
                }
                status("Starting \(system.title)…", gen)
            }
            guard vpod_ios_prepare_drive(dir.path, drive.path, bodyName) == 0 else {
                status("Could not prepare the vPod drive.", gen); return
            }
            Self.preinstallGames(drive: drive, bundle: dir)
            let part = system.isProprietaryApple ? (partition(in: userFirmware) ?? partition(in: bundled)) : nil
            let tmp = NSTemporaryDirectory() + "vpod"
            let gamingDir = docs.appendingPathComponent("GamingStates").path
            let gamingTag = gamingGame.isEmpty ? system.rawValue : gamingGame
            let strings = [body.path, drive.path, part?.path ?? "", tmp, mode.rawValue, gamingDir, gamingTag].map { strdup($0)! }
            defer { strings.forEach { free($0) } }
            var cfg = vpod_ios_config_t(body_path: strings[0], drive_path: strings[1], firmware_part_path: strings[2],
                                        tmp_dir: strings[3], emu_mode: strings[4], is_folder_drive: 1,
                                        jit_entitled: VpodJitProbe.available ? 1 : 0,
                                        gaming_extras: gamingExtras ? 1 : 0,
                                        gaming_dir: strings[5], gaming_game: strings[6])
            guard vpod_ios_start(&cfg) == 0 else { status("\(system.title) could not start.", gen); return }
            lock.lock(); pumping = true; lock.unlock()
            let done = DispatchSemaphore(value: 0)
            pumpDone = done
            let t = Thread { [self] in pump(gen); done.signal() }
            t.name = "vpod.frames"
            t.qualityOfService = .userInteractive
            t.start()
            DispatchQueue.main.async { if gen == self.generation { self.running = true } }
        }
    }

    /// Apple-owned click-wheel titles never stay on a store build's drive.
    private static let appleOwnedGames: Set<String> = [
        "vortex", "vortex demo", "ipod quiz", "iquiz", "klondike", "reversi",
        "chinese checkers", "texas hold'em", "texas holdem",
    ]

    private static var storeBuild: Bool {
        #if VPOD_STORE_BUILD
        return true
        #else
        return false
        #endif
    }

    /// Install the preinstalled RepriseOS homebrew games (docs/BUNDLING.md) on
    /// the drive once: the bundle's games-reprise set (2048 and the rest). A
    /// store build ships Freedoom in place of Doom, renames an older Doom
    /// manifest and removes Apple-owned titles; a game already on the drive is
    /// left alone so a newer copy the owner installed stays.
    private static func preinstallGames(drive: URL, bundle: URL) {
        let fm = FileManager.default
        let store = storeBuild
        let candidates = [bundle.appendingPathComponent("games-reprise"),
                          Bundle.main.bundleURL.appendingPathComponent("firmware/games-reprise")]
        guard let staged = candidates.first(where: { fm.fileExists(atPath: $0.path) }),
              let names = try? fm.contentsOfDirectory(atPath: staged.path) else { return }
        for name in names.sorted() where name.hasSuffix(".zip") {
            guard let data = try? Data(contentsOf: staged.appendingPathComponent(name)),
                  let archive = try? ZipArchive(data: data) else { continue }
            var folders: [String: [ZipEntry]] = [:]
            for e in archive.entries where !e.name.hasSuffix("/") {
                let rel = e.name.replacingOccurrences(of: "\\", with: "/")
                let parts = rel.split(separator: "/").map(String.init)
                guard parts.count >= 4, parts[0] == "Reprise", parts[1] == "Games" || parts[1] == "Apps" else { continue }
                folders["Reprise/\(parts[1])/\(parts[2])", default: []].append(e)
            }
            for (destPath, entries) in folders {
                let dest = drive.appendingPathComponent(destPath)
                let manifest = dest.appendingPathComponent("Manifest.plist")
                if fm.fileExists(atPath: manifest.path) {
                    if store { renameDoomManifest(manifest) }
                    continue
                }
                try? fm.createDirectory(at: dest, withIntermediateDirectories: true)
                for e in entries {
                    let rel = e.name.replacingOccurrences(of: "\\", with: "/")
                    guard rel.hasPrefix(destPath + "/") else { continue }
                    let inner = String(rel.dropFirst(destPath.count + 1))
                    let target = dest.appendingPathComponent(inner)
                    guard let body = try? archive.data(for: e) else { continue }
                    try? fm.createDirectory(at: target.deletingLastPathComponent(), withIntermediateDirectories: true)
                    try? body.write(to: target, options: .atomic)
                }
            }
        }
        if store {
            renameDoomManifests(in: drive)
            purgeAppleGames(in: drive)
        }
    }

    /// Rewrite a Doom manifest Name to Freedoom (store builds ship Freedoom).
    private static func renameDoomManifest(_ manifest: URL) {
        guard let data = try? Data(contentsOf: manifest),
              var text = String(data: data, encoding: .utf8),
              text.contains("<string>Doom</string>") else { return }
        text = text.replacingOccurrences(of: "<string>Doom</string>", with: "<string>Freedoom</string>")
        try? Data(text.utf8).write(to: manifest, options: .atomic)
    }

    private static func renameDoomManifests(in drive: URL) {
        for group in ["Games", "Apps"] {
            let base = drive.appendingPathComponent("Reprise/\(group)")
            let folders = (try? FileManager.default.contentsOfDirectory(atPath: base.path)) ?? []
            for f in folders {
                renameDoomManifest(base.appendingPathComponent(f).appendingPathComponent("Manifest.plist"))
            }
        }
    }

    private static func purgeAppleGames(in drive: URL) {
        let fm = FileManager.default
        for group in ["Games", "Apps"] {
            let base = drive.appendingPathComponent("Reprise/\(group)")
            let folders = (try? fm.contentsOfDirectory(atPath: base.path)) ?? []
            for f in folders where appleOwnedGames.contains(f.lowercased()) {
                try? fm.removeItem(at: base.appendingPathComponent(f))
            }
        }
    }

    /// Stop the guest so a host install (Get More) can write the drive; the
    /// caller starts it again with start(...) when the files are in place.
    func stopForInstall(_ done: @escaping (Bool) -> Void) {
        work.async { [self] in
            let ok = stopRunner()
            if ok { running = false }
            DispatchQueue.main.async { done(ok) }
        }
    }

    private var pumpDone: DispatchSemaphore?

    private func status(_ s: String, _ gen: Int) {
        DispatchQueue.main.async { if gen == self.generation { self.onStatus?(s) } }
    }

    /// Runs on `work`. The pump must be gone before the bridge closes its pipes.
    private func stopRunner() -> Bool {
        lock.lock(); pumping = false; latest = nil; lock.unlock()
        pumpDone?.wait()
        pumpDone = nil
        let rc = vpod_ios_stop()
        audio.flush()
        return rc != -1 || vpod_ios_is_running() == 0
    }

    /// Drain frames, events and PCM. The bridge keeps only the newest frame.
    private func pump(_ gen: Int) {
        var frame = [UInt8](repeating: 0, count: Int(VPOD_IOS_FRAME_BYTES))
        var pcm = [UInt8](repeating: 0, count: 16384)
        var w: UInt16 = 0, h: UInt16 = 0, seq: UInt32 = 0
        var ev = vpod_ios_event_t(kind: 0, value: 0)
        var idle = 0
        audio.setRate(44100) // every run starts there
        while true {
            lock.lock(); let go = pumping; lock.unlock()
            if !go { return }
            let n = vpod_ios_read_pcm(&pcm, pcm.count)
            if n > 0 { audio.push(pcm, n) }
            switch vpod_ios_poll_frame(&frame, frame.count, &w, &h, &seq, &ev) {
            case 1:
                idle = 0
                // This thread never returns to a run loop that would drain a pool.
                autoreleasepool { if let img = Self.image(&frame, Int(w), Int(h)) { deliver(img, gen) } }
            case 2:
                idle = 0
                let (k, v) = (ev.kind, ev.value)
                if k == 5 { audio.setRate(Double(v)) }
                DispatchQueue.main.async { if gen == self.generation { self.onEvent?(k, v) } }
            default:
                idle += 1
                if idle % 100 == 0 && vpod_ios_is_running() == 0 {
                    work.async { [self] in
                        let rc = vpod_ios_stop()
                        DispatchQueue.main.async {
                            guard gen == self.generation else { return }
                            self.running = false
                            self.onStopped?(rc == 75) // 75: the guest asked for a reset
                        }
                    }
                    return
                }
                usleep(4000)
            }
        }
    }

    /// Keep only the newest frame so a busy main thread never builds lag.
    private func deliver(_ img: CGImage, _ gen: Int) {
        lock.lock()
        let scheduled = latest != nil
        latest = img
        lock.unlock()
        if scheduled { return }
        DispatchQueue.main.async {
            self.lock.lock(); let img = self.latest; self.latest = nil; self.lock.unlock()
            if gen == self.generation, let img = img { self.onFrame?(img) }
        }
    }

    private static let space = CGColorSpaceCreateDeviceRGB()

    static func image(_ px: inout [UInt8], _ w: Int, _ h: Int) -> CGImage? {
        var rgba = Data(count: w * h * 4)
        px.withUnsafeMutableBytes { s in
            rgba.withUnsafeMutableBytes { d in
                var src = vImage_Buffer(data: s.baseAddress, height: vImagePixelCount(h), width: vImagePixelCount(w), rowBytes: w * 2)
                var dst = vImage_Buffer(data: d.baseAddress, height: vImagePixelCount(h), width: vImagePixelCount(w), rowBytes: w * 4)
                vImageConvert_RGB565toRGBA8888(255, &src, &dst, vImage_Flags(kvImageNoFlags))
            }
        }
        guard let provider = CGDataProvider(data: rgba as CFData) else { return nil }
        return CGImage(width: w, height: h, bitsPerComponent: 8, bitsPerPixel: 32, bytesPerRow: w * 4, space: space,
                       bitmapInfo: CGBitmapInfo(rawValue: CGImageAlphaInfo.noneSkipLast.rawValue),
                       provider: provider, decode: nil, shouldInterpolate: false, intent: .defaultIntent)
    }

    /// Copy picked audio into the Import folder. Endings are lowered because
    /// the Classic stalls at 0:00 on tracks indexed with ".MP3".
    func stage(_ urls: [URL]) -> Int {
        var n = 0
        for u in urls {
            let scoped = u.startAccessingSecurityScopedResource()
            defer { if scoped { u.stopAccessingSecurityScopedResource() } }
            let files = (try? u.resourceValues(forKeys: [.isDirectoryKey]))?.isDirectory == true
                ? (FileManager.default.enumerator(at: u, includingPropertiesForKeys: nil)?.allObjects as? [URL] ?? []) : [u]
            for f in files {
                let ext = f.pathExtension.lowercased()
                guard ["mp3", "m4a", "m4b", "wav", "m4v", "mp4"].contains(ext) else { continue }
                let dst = pending.appendingPathComponent(f.deletingPathExtension().lastPathComponent + "." + ext)
                try? FileManager.default.removeItem(at: dst)
                if (try? FileManager.default.copyItem(at: f, to: dst)) != nil { n += 1 }
            }
        }
        return n
    }
}

/// Plays the runner's S16LE stereo PCM. The runner has already applied the
/// guest volume. The engine starts with the first samples.
final class VpodAudio {
    private let lock = NSLock()
    private let cap = 48000 * 4 // one second at 48 kHz
    private let ring: UnsafeMutablePointer<UInt8>
    private var rd = 0, count = 0
    private var carry: [UInt8] = []
    private var primed = false
    private var engine: AVAudioEngine?
    private var rate = 44100.0
    var muted = false { didSet { engine?.mainMixerNode.outputVolume = gain } }
    private var gain: Float {
        #if targetEnvironment(simulator)
        return muted ? 0 : 0.25 // the simulator plays through the Mac's speakers
        #else
        return muted ? 0 : 1
        #endif
    }

    init() { ring = .allocate(capacity: cap) }

    func setRate(_ r: Double) {
        guard r >= 8000, r <= 96000, r != rate else { return }
        engine?.stop()
        engine = nil
        rate = r
        flush()
    }

    func flush() {
        lock.lock(); rd = 0; count = 0; primed = false; lock.unlock()
        carry = []
    }

    func push(_ bytes: [UInt8], _ n: Int) {
        if engine == nil { build() } else if let e = engine, !e.isRunning { try? e.start() } // after an interruption
        var data = carry + bytes[0..<n]
        let whole = data.count & ~3
        carry = Array(data[whole...])
        data.removeLast(data.count - whole)
        lock.lock(); defer { lock.unlock() }
        let limit = Int(rate) * 2 & ~3 // half a second of latency at most
        if count + whole > limit {
            let drop = min(count, count + whole - limit)
            rd = (rd + drop) % cap
            count -= drop
        }
        data.withUnsafeBytes { src in
            var off = 0
            while off < whole {
                let wr = (rd + count) % cap
                let k = min(whole - off, cap - wr)
                memcpy(ring + wr, src.baseAddress! + off, k)
                count += k
                off += k
            }
        }
    }

    private func build() {
        let e = AVAudioEngine()
        guard let fmt = AVAudioFormat(standardFormatWithSampleRate: rate, channels: 2) else { return }
        let cushion = Int(rate * 0.08) * 4 // 80 ms before playback starts
        let node = AVAudioSourceNode(format: fmt) { [unowned self] _, _, frames, abl in
            let bufs = UnsafeMutableAudioBufferListPointer(abl)
            let l = bufs[0].mData!.assumingMemoryBound(to: Float.self)
            let r = bufs[1].mData!.assumingMemoryBound(to: Float.self)
            self.lock.lock(); defer { self.lock.unlock() }
            if !self.primed && self.count >= cushion { self.primed = true }
            for i in 0..<Int(frames) {
                if self.primed && self.count >= 4 {
                    let s = UnsafeRawPointer(self.ring + self.rd).assumingMemoryBound(to: Int16.self)
                    l[i] = Float(s[0]) / 32768
                    r[i] = Float(s[1]) / 32768
                    self.rd = (self.rd + 4) % self.cap
                    self.count -= 4
                } else {
                    self.primed = false
                    l[i] = 0; r[i] = 0
                }
            }
            return noErr
        }
        e.attach(node)
        e.connect(node, to: e.mainMixerNode, format: fmt)
        e.mainMixerNode.outputVolume = gain
        try? e.start()
        engine = e
    }
}
#endif
