// test-host-mic: self-test harness for HostMicrophone (no XCTest on this Mac).
//
//   test-host-mic synthetic <fifo>          feed 48 kHz sine buffers, check S16_LE 44.1 kHz stereo output
//   test-host-mic live <fifo> <seconds>     capture the Mac microphone, report bytes and level
//   test-host-mic feed <fifo> <seconds>     capture the Mac microphone and keep the FIFO open
//   test-host-mic writer <fifo> <seconds>   feed the tone into a FIFO someone else owns and reads (test-mic-path.c)
//
// The harness creates the FIFO, holds its read end open (as the runner does)
// and checks the PCM the runner would receive: byte alignment, frame count
// after the 48 kHz -> 44.1 kHz conversion, and peak/RMS level.

import AVFoundation
import Foundation

func fail(_ message: String) -> Never {
    FileHandle.standardError.write(Data("test-host-mic: FAIL: \(message)\n".utf8))
    exit(1)
}

func readAvailable(_ fd: Int32) -> [UInt8] {
    var out = [UInt8]()
    var chunk = [UInt8](repeating: 0, count: 1 << 16)
    while true {
        let n = read(fd, &chunk, chunk.count)
        if n > 0 {
            out.append(contentsOf: chunk[0..<n])
        } else if n < 0 && errno == EINTR {
            continue
        } else {
            break
        }
    }
    return out
}

func stats(_ bytes: [UInt8]) -> (frames: Int, peak: Int, rms: Double) {
    let count = bytes.count / 2
    var peak = 0
    var sum = 0.0
    bytes.withUnsafeBytes { raw in
        let samples = raw.bindMemory(to: Int16.self)
        for i in 0..<count {
            let v = Int(samples[i])
            if abs(v) > peak { peak = abs(v) }
            sum += Double(v) * Double(v)
        }
    }
    return (count / 2, peak, count > 0 ? (sum / Double(count)).squareRoot() : 0)
}

let args = Array(CommandLine.arguments.dropFirst())
guard args.count >= 2 else {
    FileHandle.standardError.write(Data("usage: test-host-mic synthetic|live|feed|writer <fifo> [seconds]\n".utf8))
    exit(2)
}
let mode = args[0]
let fifo = args[1]
let seconds = args.count > 2 ? (Double(args[2]) ?? 2.0) : 2.0

if mode == "writer" {
    // test-mic-path.c is the runner side here: it owns the FIFO and its read
    // end. Feed the 440 Hz tone through HostMicrophone at the microphone's
    // real rate (the tap's buffer size: 1024 frames by default, or 4800 frames
    // every 100 ms as AVAudioEngine delivers on this Mac). The phase runs
    // across buffers (a restart at every buffer is a click and a pitch error)
    // and the pace is deadline-based so a late wake-up catches up instead of
    // stretching the stream, as the hardware tap does.
    let tapFrames = args.count > 3 ? (Int(args[3]) ?? 1024) : 1024
    let mic = HostMicrophone(fifoPath: fifo, checkUsageDescription: false)
    guard let format = AVAudioFormat(commonFormat: .pcmFormatFloat32, sampleRate: 48000, channels: 1, interleaved: false),
          let buffer = AVAudioPCMBuffer(pcmFormat: format, frameCapacity: AVAudioFrameCount(tapFrames)) else {
        fail("cannot build the synthetic buffer")
    }
    guard mic.configureConverter(from: format) else { fail("cannot build the 48 kHz -> 44.1 kHz converter") }
    mic.startWriter()
    buffer.frameLength = AVAudioFrameCount(tapFrames)
    let samples = buffer.floatChannelData![0]
    let buffers = max(1, Int(seconds * 48000.0 / Double(tapFrames)))
    let start = Date()
    for b in 0..<buffers {
        for i in 0..<tapFrames {
            let n = Double(b * tapFrames + i)
            samples[i] = 0.5 * sinf(2.0 * .pi * 440.0 * Float(n) / 48000.0)
        }
        let target = start.addingTimeInterval(Double(b) * Double(tapFrames) / 48000.0)
        let wait = target.timeIntervalSinceNow
        if wait > 0 { usleep(useconds_t(wait * 1_000_000.0)) }
        mic.process(buffer)
    }
    print("writer: fed \(buffers) buffers, bytes written \(mic.bytesWritten)")
    exit(mic.bytesWritten > 0 ? 0 : 1)
}

unlink(fifo)
guard mkfifo(fifo, 0o600) == 0 else { fail("cannot create \(fifo): \(String(cString: strerror(errno)))") }
let rfd = open(fifo, O_RDONLY | O_NONBLOCK)
guard rfd >= 0 else { fail("cannot open \(fifo) for reading") }
defer {
    close(rfd)
    unlink(fifo)
}

let mic = HostMicrophone(fifoPath: fifo, checkUsageDescription: false)

if mode == "synthetic" {
    // 48 kHz mono float32 tap buffer, the built-in microphone's format:
    // 440 Hz at half scale. 20 buffers = 20480 input frames -> 18816 output.
    guard let format = AVAudioFormat(commonFormat: .pcmFormatFloat32, sampleRate: 48000, channels: 1, interleaved: false),
          let buffer = AVAudioPCMBuffer(pcmFormat: format, frameCapacity: 1024) else {
        fail("cannot build the synthetic buffer")
    }
    guard mic.configureConverter(from: format) else { fail("cannot build the 48 kHz -> 44.1 kHz converter") }
    buffer.frameLength = 1024
    let samples = buffer.floatChannelData![0]
    for i in 0..<1024 {
        samples[i] = 0.5 * sinf(2.0 * .pi * 440.0 * Float(i) / 48000.0)
    }
    // Drain between buffers like the runner does: the pipe holds only a few
    // converted buffers, and a full pipe drops the newest chunk by design.
    var bytes = [UInt8]()
    for _ in 0..<20 {
        mic.process(buffer)
        usleep(5_000)
        bytes.append(contentsOf: readAvailable(rfd))
    }
    usleep(50_000)
    bytes.append(contentsOf: readAvailable(rfd))
    guard bytes.count > 0 else { fail("no PCM reached the FIFO") }
    guard bytes.count % 4 == 0 else { fail("PCM is not whole S16 stereo frames (\(bytes.count) bytes)") }
    let s = stats(bytes)
    let expected = 20.0 * 1024.0 * 44100.0 / 48000.0
    print("synthetic: frames \(s.frames) (expected ~\(Int(expected))) peak \(s.peak) rms \(String(format: "%.0f", s.rms))")
    guard Double(s.frames) > expected * 0.95 && Double(s.frames) < expected * 1.05 else {
        fail("converted frame count \(s.frames) is off from \(Int(expected))")
    }
    guard s.peak > 8000 && s.peak < 20000 else { fail("peak \(s.peak) is not a half-scale sine") }
    guard s.rms > 6000 && s.rms < 16000 else { fail("rms \(String(format: "%.0f", s.rms)) is not a half-scale sine") }
    print("test-host-mic: synthetic ok")
    exit(0)
}

// Live capture: wait for the engine, collect for `seconds`, report the level.
mic.start()
let deadline = Date().addingTimeInterval(6.0)
while Date() < deadline {
    if mic.state == .running || mic.state == .denied {
        break
    }
    if case .unavailable = mic.state { break }
    RunLoop.current.run(until: Date().addingTimeInterval(0.05))
}
if mic.state == .denied {
    print("live: denied")
    exit(3)
}
if case .unavailable(let why) = mic.state {
    print("live: unavailable (\(why))")
    exit(3)
}
guard mic.state == .running else { fail("microphone did not start (state \(mic.state))") }
var bytes = [UInt8]()
let end = Date().addingTimeInterval(seconds)
while Date() < end {
    RunLoop.current.run(until: Date().addingTimeInterval(0.05))
    bytes.append(contentsOf: readAvailable(rfd))
}
let written = mic.bytesWritten
mic.stop()
let s = stats(bytes)
print("live: state running, bytes written \(written), received \(bytes.count) (\(s.frames) frames), peak \(s.peak), rms \(String(format: "%.0f", s.rms))")
if mode == "feed" {
    // The runner-side check reads the stream while we capture; exit only on level.
    guard bytes.count > 0 && bytes.count % 4 == 0 else { fail("PCM is not whole S16 stereo frames (\(bytes.count) bytes)") }
    exit(0)
}
guard bytes.count > 0, bytes.count % 4 == 0 else { fail("PCM is not whole S16 stereo frames (\(bytes.count) bytes)") }
guard s.peak > 0 else { fail("the captured stream is digital silence") }
print("test-host-mic: live ok")
exit(0)
