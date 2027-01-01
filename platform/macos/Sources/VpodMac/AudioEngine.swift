// CoreAudioPCMPlayer: low-latency native macOS AudioQueue sink for the runner's
// raw S16_LE stereo PCM output (AUDIO_OUT=- on stdout).
//
// Inputs: raw interleaved 16-bit signed little-endian stereo PCM chunks pushed
// from RunnerBridge's stdout reader, dynamic sample rate changes from IPE1
// FRAMEOUT_EVENT_AUDIO_RATE (8000..96000 Hz), and quiet host volume (default 0.25).
// Outputs: audible CoreAudio playback on the Mac's default audio output route,
// plus non-blocking ring-buffer stats so the guest CPU never stalls on audio.

import AudioToolbox
import Foundation

/// Thread-safe lock-protected S16_LE stereo PCM ring buffer feeding an AudioQueue.
final class CoreAudioPCMPlayer {
    private let lock = NSLock()
    private var ring: [UInt8]
    private let capacity: Int
    private var readPos = 0
    private var writePos = 0
    private var buffered = 0

    private var queue: AudioQueueRef?
    private var buffers: [AudioQueueBufferRef] = []
    private let bufferCount = 4
    private let framesPerBuffer = 1536 // ~35 ms at 44.1 kHz; 139 ms queue cushion

    private(set) var sampleRate: Double = 44100.0
    private(set) var volume: Float = 0.25 // Quiet default for desktop listening
    private(set) var isMuted: Bool = false
    private(set) var totalBytesReceived: UInt64 = 0
    private(set) var nonSilentBytesReceived: UInt64 = 0
    private(set) var isPlayingAudio: Bool = false
    private var lastNonSilentTime: TimeInterval = 0
    private(set) var underruns = 0      // times the ring ran dry during playback
    private var priming = true          // hold output until a cushion has built up
    private var primingSince: TimeInterval = 0
    private var carry = Data()          // bytes of a frame split across two pipe reads

    var onStateChange: ((Double, Bool) -> Void)?

    init(initialVolume: Float = 0.25) {
        // ~1.5 s ring buffer at 44.1 kHz stereo S16_LE; power-of-two aligned to 4-byte frames.
        capacity = 262_144
        ring = [UInt8](repeating: 0, count: capacity)
        volume = max(0, min(1, initialVolume))
        setupQueue(rate: 44100.0)
    }

    deinit {
        teardownQueue()
    }

    /// Enqueue raw S16_LE stereo PCM bytes from the runner's stdout pipe.
    /// Keeps a split frame for the next read and drops oldest bytes on overflow
    /// so the guest never blocks or loses frame alignment.
    func enqueue(_ chunk: Data) {
        var data = chunk
        if !carry.isEmpty { data = carry + chunk }
        let count = data.count & ~3
        carry = Data(data.suffix(data.count - count))
        guard count > 0 else { return }

        var nonSilent = false
        data.withUnsafeBytes { raw in
            let samples = raw.bindMemory(to: Int16.self)
            let n = count / 2
            var i = 0
            while i < n {
                if samples[i] != 0 {
                    nonSilent = true
                    break
                }
                i += 4
            }
        }

        var notify: (Double, Bool)? = nil
        lock.lock()
        totalBytesReceived &+= UInt64(count)
        let now = Date().timeIntervalSinceReferenceDate
        if nonSilent {
            nonSilentBytesReceived &+= UInt64(count)
            lastNonSilentTime = now
            if !isPlayingAudio {
                isPlayingAudio = true
                notify = (sampleRate, true)
            }
        } else if isPlayingAudio && (now - lastNonSilentTime) > 1.2 {
            isPlayingAudio = false
            notify = (sampleRate, false)
        }

        // Keep latency bounded while giving transient host stalls room to recover.
        let maxLatencyBytes = Int(sampleRate) * 4 / 2
        if buffered + count > maxLatencyBytes {
            let drop = ((buffered + count) - maxLatencyBytes) & ~3
            let actualDrop = min(drop, buffered)
            readPos = (readPos + actualDrop) % capacity
            buffered -= actualDrop
        }

        data.withUnsafeBytes { raw in
            guard let base = raw.baseAddress?.assumingMemoryBound(to: UInt8.self) else { return }
            var offset = 0
            var remaining = count
            while remaining > 0 {
                let spaceToEnd = capacity - writePos
                let chunk = min(remaining, spaceToEnd)
                ring.withUnsafeMutableBytes { dst in
                    _ = memcpy(dst.baseAddress!.advanced(by: writePos), base.advanced(by: offset), chunk)
                }
                writePos = (writePos + chunk) % capacity
                offset += chunk
                remaining -= chunk
            }
            buffered = min(capacity, buffered + count)
        }
        lock.unlock()

        if let n = notify {
            DispatchQueue.main.async { [weak self] in self?.onStateChange?(n.0, n.1) }
        }
    }

    /// Reconfigure CoreAudio output dynamically when guest switches I2S sample rate.
    func setSampleRate(_ newRate: Double) {
        let clamped = max(8000.0, min(96000.0, newRate))
        lock.lock()
        let unchanged = abs(clamped - sampleRate) < 1.0
        lock.unlock()
        if unchanged { return }

        teardownQueue()
        lock.lock()
        sampleRate = clamped
        readPos = 0
        writePos = 0
        buffered = 0
        priming = true
        primingSince = 0
        let playing = isPlayingAudio
        lock.unlock()
        setupQueue(rate: clamped)
        DispatchQueue.main.async { [weak self] in self?.onStateChange?(clamped, playing) }
    }

    /// Set quiet host volume gain in [0.0, 1.0].
    func setVolume(_ value: Float) {
        lock.lock()
        volume = max(0.0, min(1.0, value))
        lock.unlock()
    }

    /// Toggle host mute without disturbing the guest's own volume state.
    func setMuted(_ muted: Bool) {
        lock.lock()
        isMuted = muted
        lock.unlock()
    }

    /// Clear buffered samples (used when restarting or pausing guest).
    func flush() {
        lock.lock()
        readPos = 0
        writePos = 0
        buffered = 0
        priming = true
        primingSince = 0
        isPlayingAudio = false
        lock.unlock()
        DispatchQueue.main.async { [weak self] in
            guard let self else { return }
            self.onStateChange?(self.sampleRate, false)
        }
    }

    private func setupQueue(rate: Double) {
        var fmt = AudioStreamBasicDescription(
            mSampleRate: rate,
            mFormatID: kAudioFormatLinearPCM,
            mFormatFlags: kLinearPCMFormatFlagIsSignedInteger | kLinearPCMFormatFlagIsPacked,
            mBytesPerPacket: 4,
            mFramesPerPacket: 1,
            mBytesPerFrame: 4,
            mChannelsPerFrame: 2,
            mBitsPerChannel: 16,
            mReserved: 0
        )

        var q: AudioQueueRef?
        let selfPtr = Unmanaged.passUnretained(self).toOpaque()
        let status = AudioQueueNewOutput(
            &fmt,
            coreAudioOutputCallback,
            selfPtr,
            nil,
            nil,
            0,
            &q
        )
        guard status == noErr, let audioQueue = q else {
            return
        }
        queue = audioQueue
        buffers.removeAll()
        let byteSize = UInt32(framesPerBuffer * 4)
        for _ in 0..<bufferCount {
            var bufRef: AudioQueueBufferRef?
            if AudioQueueAllocateBuffer(audioQueue, byteSize, &bufRef) == noErr, let b = bufRef {
                b.pointee.mAudioDataByteSize = byteSize
                memset(b.pointee.mAudioData, 0, Int(byteSize))
                buffers.append(b)
                AudioQueueEnqueueBuffer(audioQueue, b, 0, nil)
            }
        }
        AudioQueueStart(audioQueue, nil)
    }

    private func teardownQueue() {
        guard let q = queue else { return }
        AudioQueueStop(q, true)
        AudioQueueDispose(q, true)
        queue = nil
        buffers.removeAll()
    }

    fileprivate func fillBuffer(_ buffer: AudioQueueBufferRef) {
        let want = framesPerBuffer * 4
        let dst = buffer.pointee.mAudioData.assumingMemoryBound(to: UInt8.self)

        lock.lock()
        // The runner delivers PCM in bursts at real-time pace. Start with 120 ms
        // in hand, or after 150 ms so a lone click still sounds.
        if priming && buffered > 0 {
            let now = Date().timeIntervalSinceReferenceDate
            if primingSince == 0 { primingSince = now }
            if buffered >= Int(sampleRate * 0.12) * 4 || now - primingSince > 0.15 {
                priming = false
                primingSince = 0
            }
        }
        let available = priming ? 0 : min(want, buffered) & ~3
        var copied = 0
        while copied < available {
            let chunk = min(available - copied, capacity - readPos)
            ring.withUnsafeBytes { src in
                _ = memcpy(dst.advanced(by: copied), src.baseAddress!.advanced(by: readPos), chunk)
            }
            readPos = (readPos + chunk) % capacity
            copied += chunk
        }
        buffered -= copied
        if !priming && copied < want {
            priming = true
            if isPlayingAudio { underruns += 1 }
        }
        let gain: Float = isMuted ? 0.0 : volume
        lock.unlock()

        if copied < want {
            memset(dst.advanced(by: copied), 0, want - copied)
        }

        // Apply quiet host volume curve (quadratic perceptual taper for fine low-end control).
        if copied > 0 && gain < 0.999 {
            let effective = gain * gain
            let samples = buffer.pointee.mAudioData.assumingMemoryBound(to: Int16.self)
            let sampleCount = copied / 2
            if effective <= 0.0001 {
                memset(dst, 0, copied)
            } else {
                for i in 0..<sampleCount {
                    let scaled = Float(samples[i]) * effective
                    samples[i] = Int16(max(-32768, min(32767, Int(scaled))))
                }
            }
        }

        buffer.pointee.mAudioDataByteSize = UInt32(want)
        if let q = queue {
            AudioQueueEnqueueBuffer(q, buffer, 0, nil)
        }
    }
}

private func coreAudioOutputCallback(
    userData: UnsafeMutableRawPointer?,
    queue: AudioQueueRef,
    buffer: AudioQueueBufferRef
) {
    guard let userData else { return }
    let player = Unmanaged<CoreAudioPCMPlayer>.fromOpaque(userData).takeUnretainedValue()
    player.fillBuffer(buffer)
}
