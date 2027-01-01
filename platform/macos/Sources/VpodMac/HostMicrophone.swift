// HostMicrophone.swift: the Mac's own microphone as the guest's capture input.
//
// The runner's accessory layer (firmware/runner/acc.c) presents a voice
// recorder accessory to the Classic guest while $PODIUM_ACCESSORY_DIR/mic says
// "on", and reads raw S16_LE stereo 44100 Hz PCM from the file or FIFO named
// by PODIUM_MIC_CAPTURE. This module captures the Mac's default input device
// with AVAudioEngine, converts every tap buffer to that exact format (mono or
// stereo, any device rate, float or integer) with AVAudioConverter and writes
// it to the FIFO. The guest's own I2S RX FIFO then carries those frames to
// Voice Memos, so a recording made in the emulator is what the Mac hears, not
// silence.
//
// Deliberately not done here: no input-device picker, no mixing of several
// devices, and no capture when the app bundle has no
// NSMicrophoneUsageDescription (macOS terminates the process on the permission
// request without it) or when microphone access is denied.

import AVFoundation
import AudioToolbox
import Foundation

/// Host microphone capture feeding the runner's PODIUM_MIC_CAPTURE FIFO.
final class HostMicrophone {
    /// The capture format the guest's I2S RX FIFO expects (acc.h): signed
    /// 16-bit little-endian stereo at 44100 Hz.
    static let sampleRate: Double = 44100
    static let channels: AVAudioChannelCount = 2

    /// Capture state for the host UI and the runner's accessory state file.
    enum State: Equatable {
        case off
        case starting
        case running
        case denied
        case unavailable(String)

        /// True while the guest should be offered the microphone accessory.
        var isCapturing: Bool {
            if case .running = self { return true }
            return false
        }
    }

    private(set) var state: State = .off
    /// Called on the main queue whenever `state` changes.
    var onStateChange: ((State) -> Void)?

    /// The FIFO the runner reads (PODIUM_MIC_CAPTURE).
    let fifoPath: String
    /// Require the bundle's NSMicrophoneUsageDescription before touching the
    /// microphone; only the self-test harness turns this off.
    private let checkUsageDescription: Bool

    private var engine: AVAudioEngine?
    private var converter: AVAudioConverter?
    private var targetFormat: AVAudioFormat?
    private let lock = NSLock()
    private var fifoFd: Int32 = -1
    private var lastOpenAttempt: TimeInterval = 0
    private var pending: [UInt8] = []
    /// Unwritten PCM is capped so a stalled runner never grows host memory.
    private let pendingLimit = 1 << 16
    /// Bytes handed to the FIFO since start (self-test and status telemetry).
    private(set) var bytesWritten: UInt64 = 0
    /// The tap delivers ~100 ms buffers (4800 frames at 48 kHz = 17640 bytes
    /// after conversion), but a macOS FIFO holds only 8 KiB. Writing only
    /// from the tap callback therefore pushed 8 KiB per 100 ms into the pipe
    /// while the guest's capture DMA consumes 17640 bytes per 100 ms: the
    /// pipe ran dry, the runner repeated its last frame and recordings came
    /// out stretched and glitchy. This thread keeps the pipe fed as soon as
    /// the runner drains it, so the tap's cadence no longer limits capture.
    private var writerThread: Thread?
    private var writerRunning = false

    /// Create a capture into `fifoPath` (the runner's PODIUM_MIC_CAPTURE).
    init(fifoPath: String, checkUsageDescription: Bool = true) {
        self.fifoPath = fifoPath
        self.checkUsageDescription = checkUsageDescription
    }

    deinit {
        stop()
    }

    /// Start capturing the Mac's microphone into the FIFO. Asks macOS for
    /// microphone access the first time; the outcome arrives through `state`
    /// and `onStateChange`.
    func start() {
        if state == .running || state == .starting { return }
        if checkUsageDescription {
            let usage = Bundle.main.object(forInfoDictionaryKey: "NSMicrophoneUsageDescription") as? String
            if usage?.isEmpty != false {
                setState(.unavailable("app bundle has no NSMicrophoneUsageDescription"))
                return
            }
        }
        switch AVCaptureDevice.authorizationStatus(for: .audio) {
        case .authorized:
            beginCapture()
        case .notDetermined:
            setState(.starting)
            AVCaptureDevice.requestAccess(for: .audio) { [weak self] granted in
                DispatchQueue.main.async {
                    guard let self else { return }
                    if granted { self.beginCapture() } else { self.setState(.denied) }
                }
            }
        case .denied, .restricted:
            setState(.denied)
        @unknown default:
            setState(.denied)
        }
    }

    /// Stop capturing, remove the tap and close the FIFO writer.
    func stop() {
        if let engine {
            engine.inputNode.removeTap(onBus: 0)
            engine.stop()
        }
        engine = nil
        converter = nil
        targetFormat = nil
        lock.lock()
        writerRunning = false
        writerThread = nil
        if fifoFd >= 0 {
            close(fifoFd)
            fifoFd = -1
        }
        pending.removeAll()
        lock.unlock()
        if state != .off { setState(.off) }
    }

    private func setState(_ new: State) {
        DispatchQueue.main.async { [weak self] in
            guard let self else { return }
            self.state = new
            self.onStateChange?(new)
        }
    }

    /// Install the tap on the default input device and start the engine.
    private func beginCapture() {
        let engine = AVAudioEngine()
        let input = engine.inputNode
        let format = input.inputFormat(forBus: 0)
        guard format.channelCount > 0, format.sampleRate > 0 else {
            setState(.unavailable("no audio input device"))
            return
        }
        guard configureConverter(from: format) else {
            setState(.unavailable("cannot convert the input format"))
            return
        }
        self.engine = engine
        input.installTap(onBus: 0, bufferSize: 4096, format: format) { [weak self] buffer, _ in
            self?.process(buffer)
        }
        engine.prepare()
        do {
            try engine.start()
        } catch {
            input.removeTap(onBus: 0)
            self.engine = nil
            self.converter = nil
            self.targetFormat = nil
            setState(.unavailable("audio engine: \(error.localizedDescription)"))
            return
        }
        setState(.running)
        startWriter()
    }

    /// Run the FIFO writer thread that drains `pending` as the runner reads.
    /// Internal so the self-test harness can exercise the same path as
    /// `beginCapture()` without an input device.
    func startWriter() {
        lock.lock()
        if !writerRunning {
            writerRunning = true
            let thread = Thread { [weak self] in self?.writerLoop() }
            thread.name = "HostMicrophoneWriter"
            thread.qualityOfService = .userInteractive
            writerThread = thread
            thread.start()
        }
        lock.unlock()
    }

    /// Drain `pending` into the FIFO, waiting for the pipe to have room
    /// between writes. Exits when `stop()` clears `writerRunning`.
    private func writerLoop() {
        while true {
            lock.lock()
            let running = writerRunning
            if !running {
                lock.unlock()
                return
            }
            let hasPending = !pending.isEmpty
            if hasPending { drainPending() }
            let fd = fifoFd
            let left = !pending.isEmpty
            lock.unlock()
            if fd >= 0 && left {
                var pfd = pollfd(fd: fd, events: Int16(POLLOUT), revents: 0)
                _ = poll(&pfd, 1, 20)
            } else {
                usleep(hasPending ? 1_000 : 5_000)
            }
        }
    }

    /// Build the converter from an input format to the guest's capture format
    /// (S16_LE stereo 44.1 kHz). Internal so the self-test harness can
    /// exercise the conversion without an input device.
    func configureConverter(from format: AVAudioFormat) -> Bool {
        guard let target = AVAudioFormat(commonFormat: .pcmFormatInt16,
                                         sampleRate: HostMicrophone.sampleRate,
                                         channels: HostMicrophone.channels,
                                         interleaved: true),
              let converter = AVAudioConverter(from: format, to: target) else { return false }
        self.targetFormat = target
        self.converter = converter
        return true
    }

    /// Convert one tap buffer to S16_LE stereo 44.1 kHz and write it to the
    /// FIFO. Called on the audio tap queue; internal so the self-test harness
    /// can feed synthetic buffers without a microphone.
    func process(_ buffer: AVAudioPCMBuffer) {
        guard let converter, let target = targetFormat, buffer.frameLength > 0 else { return }
        let ratio = target.sampleRate / buffer.format.sampleRate
        let capacity = AVAudioFrameCount(Double(buffer.frameLength) * ratio) + 64
        guard let out = AVAudioPCMBuffer(pcmFormat: target, frameCapacity: capacity) else { return }
        var consumed = false
        var error: NSError?
        let status = converter.convert(to: out, error: &error) { _, outStatus in
            if consumed {
                outStatus.pointee = .noDataNow
                return nil
            }
            consumed = true
            outStatus.pointee = .haveData
            return buffer
        }
        guard status != .error, out.frameLength > 0 else { return }
        let list = out.mutableAudioBufferList
        guard let first = list.pointee.mBuffers.mData, list.pointee.mBuffers.mDataByteSize > 0 else { return }
        let count = Int(list.pointee.mBuffers.mDataByteSize)
        lock.lock()
        first.withMemoryRebound(to: UInt8.self, capacity: count) { src in
            pending.append(contentsOf: UnsafeBufferPointer(start: src, count: count))
        }
        if pending.count > pendingLimit {
            // The runner is not draining: keep the newest whole frames only.
            let drop = (pending.count - pendingLimit) & ~3
            pending.removeFirst(drop)
        }
        drainPending()
        lock.unlock()
    }

    /// Write as much pending PCM to the FIFO as it takes without blocking.
    /// A full pipe drops the chunk (acc.c repeats its last frame on an
    /// underrun, which is kinder to the guest than stalling the tap). A
    /// closed pipe (the runner left its capture screen) reopens later.
    /// Caller holds `lock`.
    private func drainPending() {
        if fifoFd < 0 {
            let now = Date().timeIntervalSinceReferenceDate
            if now - lastOpenAttempt < 0.1 { return }
            lastOpenAttempt = now
            let fd = open(fifoPath, O_WRONLY | O_NONBLOCK)
            guard fd >= 0 else { return }
            fifoFd = fd
        }
        var offset = 0
        while offset < pending.count {
            let n = pending.withUnsafeBytes { raw -> Int in
                guard let base = raw.baseAddress else { return -1 }
                return write(fifoFd, base.advanced(by: offset), pending.count - offset)
            }
            if n > 0 {
                offset += n
                bytesWritten &+= UInt64(n)
                continue
            }
            if n < 0 && errno == EINTR { continue }
            if n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK) { break }
            // EPIPE or another error: the reader went away; close and retry later.
            close(fifoFd)
            fifoFd = -1
            offset = pending.count
            break
        }
        if offset > 0 { pending.removeFirst(offset) }
    }
}
