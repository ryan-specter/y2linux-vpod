// VideoDecoder.swift: VideoToolbox movie decoder for the macOS host.
//
// The runner's video service (firmware/runner/video.c) hands a movie to a
// helper process named by PODIUM_VIDEO with the contract firmware/poc/podium-video.c
// defines:
//
//   podium-video <movie> <frame-fifo> [meta-file] [start-ms] [origin-ms] [rgb|yuv]
//
// The helper writes 16-byte headers (magic, width, height, sequence, pts-ms)
// followed by 320x240 pixels to the named pipe: "IPV2" planar YUV420 (tight
// Y, then U, then V) in yuv mode for the Classic guest's own video plane, or
// "IPV1" RGB565 little-endian in rgb mode. Before the first frame it writes
// duration_ms, width, height and audio_rate to the meta file. Frames are paced
// against the runner's CLOCK_MONOTONIC origin (the moment the picture at
// start-ms is due), and SIGSTOP/SIGCONT pause and resume the helper.
//
// This file implements that contract with AVFoundation's demuxer and
// VideoToolbox's hardware decode path (AVAssetReaderTrackOutput decodes to
// NV12 in the video range, vImage scales the planes to the panel), so the Mac
// host plays movies with no FFmpeg helper binary. It deliberately does not
// decode audio: the Classic guest decodes the movie's AAC track itself.

import AVFoundation
import Accelerate
import CoreMedia
import CoreVideo
import Foundation

/// Pixel layout the runner asks for in argv[6].
enum VideoOutputMode: String {
    case rgb
    case yuv
}

/// The 320x240 panel geometry and IPV1/IPV2 framing the runner's video.c reads.
enum VideoPanel {
    static let width = 320
    static let height = 240
    static let headerBytes = 16
    /// "IPV1": RGB565 little-endian pixels.
    static let magicRGB565: UInt32 = 0x3156_5049
    /// "IPV2": planar YUV420, tight Y/U/V.
    static let magicYUV420: UInt32 = 0x3256_5049
    static let yuvPayloadBytes = width * height * 3 / 2
    static let rgbPayloadBytes = width * height * 2
}

/// Movie facts the helper publishes for the runner (video.c read_meta()).
struct VideoClipInfo {
    var durationMs: Int = 0
    var audioRate: Int = 0
    var frameRate: Double = 15
    var sourceWidth: Int = 0
    var sourceHeight: Int = 0
}

/// Why a movie could not be opened for decoding.
enum VideoDecoderError: Error, CustomStringConvertible {
    case noVideoTrack(String)
    case readerFailed(String)

    var description: String {
        switch self {
        case .noVideoTrack(let path): return "\(path) has no video stream"
        case .readerFailed(let why): return "video reader failed: \(why)"
        }
    }
}

/// One movie being decoded: AVAssetReader demuxes the video track, VideoToolbox
/// decodes each access unit to NV12, and every picture is scaled and converted
/// to the panel's 320x240 layout (planar YUV420 or RGB565LE).
final class VideoToolboxMovie {
    let url: URL
    let mode: VideoOutputMode
    let info: VideoClipInfo

    private let reader: AVAssetReader
    private let output: AVAssetReaderTrackOutput
    private let frameDurationMs: Double
    private var seq = 0

    /// Scaled panel planes (Y 320x240, Cb/Cr 160x120) reused for every frame.
    private var yScaled = [UInt8](repeating: 0, count: VideoPanel.width * VideoPanel.height)
    private var uScaled = [UInt8](repeating: 0, count: (VideoPanel.width / 2) * (VideoPanel.height / 2))
    private var vScaled = [UInt8](repeating: 0, count: (VideoPanel.width / 2) * (VideoPanel.height / 2))
    /// De-interleaved source chroma planes, grown to the decoder's size.
    private var cbFull = [UInt8]()
    private var crFull = [UInt8]()

    /// Open `url` for decoding. `startMs` starts the reader at that film time
    /// (AVAssetReader seeks to the sync sample before it and drops earlier
    /// pictures); 0 plays from the start.
    init(url: URL, mode: VideoOutputMode, startMs: Int = 0) throws {
        self.url = url
        self.mode = mode
        let asset = AVURLAsset(url: url)
        guard let track = asset.tracks(withMediaType: .video).first else {
            throw VideoDecoderError.noVideoTrack(url.path)
        }
        var clip = VideoClipInfo()
        let durationSeconds = CMTimeGetSeconds(asset.duration)
        if durationSeconds.isFinite && durationSeconds > 0 {
            clip.durationMs = Int((durationSeconds * 1000).rounded())
        }
        clip.sourceWidth = Int(track.naturalSize.width.rounded())
        clip.sourceHeight = Int(track.naturalSize.height.rounded())
        let nominal = Double(track.nominalFrameRate)
        // The C helper's DEFAULT_FRAME_US (66667 us) is 15 fps when the file
        // names no frame rate; cap at 240 fps like its av_guess_frame_rate bound.
        clip.frameRate = nominal > 0 ? min(nominal, 240) : 15
        if let audioTrack = asset.tracks(withMediaType: .audio).first {
            for case let fd as CMAudioFormatDescription in audioTrack.formatDescriptions {
                if let asbd = CMAudioFormatDescriptionGetStreamBasicDescription(fd)?.pointee {
                    clip.audioRate = Int(asbd.mSampleRate.rounded())
                    break
                }
            }
        }
        self.info = clip
        self.frameDurationMs = 1000.0 / clip.frameRate

        let reader = try AVAssetReader(asset: asset)
        // NV12 in the video range is what VideoToolbox decodes to natively; the
        // planes are passed through (yuv) or converted with BT.601/709 below.
        let settings: [String: Any] = [
            kCVPixelBufferPixelFormatTypeKey as String: kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange,
        ]
        let output = AVAssetReaderTrackOutput(track: track, outputSettings: settings)
        output.alwaysCopiesSampleData = false
        guard reader.canAdd(output) else {
            throw VideoDecoderError.readerFailed("cannot add the video output")
        }
        reader.add(output)
        if startMs > 0 {
            reader.timeRange = CMTimeRange(
                start: CMTime(value: CMTimeValue(startMs), timescale: 1000),
                duration: .positiveInfinity)
        }
        guard reader.startReading() else {
            throw VideoDecoderError.readerFailed(reader.error?.localizedDescription ?? "startReading")
        }
        self.reader = reader
        self.output = output
    }

    deinit {
        reader.cancelReading()
    }

    /// Decode the next picture into `out` (VideoPanel payload bytes in the
    /// requested layout) and return its presentation time in milliseconds, or
    /// nil at the end of the film. Frames the decoder cannot convert are
    /// skipped, matching the C helper's drop of unusable pictures.
    func decodeNext(into out: inout [UInt8]) -> Int? {
        let need = mode == .yuv ? VideoPanel.yuvPayloadBytes : VideoPanel.rgbPayloadBytes
        if out.count != need { out = [UInt8](repeating: 0, count: need) }
        while true {
            guard let sample = output.copyNextSampleBuffer() else { return nil }
            guard let image = CMSampleBufferGetImageBuffer(sample) else { continue }
            let pts = CMSampleBufferGetOutputPresentationTimeStamp(sample)
            let ms: Int
            if pts.isValid && !pts.isIndefinite && pts.seconds.isFinite {
                ms = Int((pts.seconds * 1000).rounded())
            } else {
                ms = Int((Double(seq) * frameDurationMs).rounded())
            }
            seq += 1
            guard convert(image: image, into: &out) else { continue }
            return ms
        }
    }

    /// Scale the decoder's NV12 picture to 320x240 and write it in `out` as
    /// planar YUV420 (yuv mode) or RGB565LE (rgb mode). Returns false when the
    /// pixel buffer is not a two-plane 4:2:0 buffer this decoder can read.
    private func convert(image: CVPixelBuffer, into out: inout [UInt8]) -> Bool {
        let format = CVPixelBufferGetPixelFormatType(image)
        let fullRange = format == kCVPixelFormatType_420YpCbCr8BiPlanarFullRange
        guard format == kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange || fullRange,
              CVPixelBufferIsPlanar(image), CVPixelBufferGetPlaneCount(image) >= 2 else {
            return false
        }
        CVPixelBufferLockBaseAddress(image, .readOnly)
        defer { CVPixelBufferUnlockBaseAddress(image, .readOnly) }
        guard let yBase = CVPixelBufferGetBaseAddressOfPlane(image, 0),
              let cBase = CVPixelBufferGetBaseAddressOfPlane(image, 1) else { return false }
        let sw = CVPixelBufferGetWidth(image)
        let sh = CVPixelBufferGetHeight(image)
        let cw = CVPixelBufferGetWidthOfPlane(image, 1)
        let ch = CVPixelBufferGetHeightOfPlane(image, 1)
        let yRow = CVPixelBufferGetBytesPerRowOfPlane(image, 0)
        let cRow = CVPixelBufferGetBytesPerRowOfPlane(image, 1)
        guard sw > 0, sh > 0, cw > 0, ch > 0 else { return false }
        let w = VideoPanel.width
        let h = VideoPanel.height
        let hw = w / 2
        let hh = h / 2

        // 1. Luma: scale the decoder's Y plane to the 320x240 panel.
        scalePlane(yBase.assumingMemoryBound(to: UInt8.self), srcW: sw, srcH: sh, srcRow: yRow,
                   dst: &yScaled, dstW: w, dstH: h, dstRow: w)

        // 2. Chroma: NV12 stores CbCr pairs interleaved; split them into the
        //    two planar buffers the panel layout needs, then scale to 160x120.
        if cbFull.count < cw * ch { cbFull = [UInt8](repeating: 0, count: cw * ch) }
        if crFull.count < cw * ch { crFull = [UInt8](repeating: 0, count: cw * ch) }
        let c = cBase.assumingMemoryBound(to: UInt8.self)
        cbFull.withUnsafeMutableBufferPointer { u in
            crFull.withUnsafeMutableBufferPointer { v in
                guard let up = u.baseAddress, let vp = v.baseAddress else { return }
                for row in 0..<ch {
                    let src = c + row * cRow
                    let du = up + row * cw
                    let dv = vp + row * cw
                    for col in 0..<cw {
                        du[col] = src[col * 2]
                        dv[col] = src[col * 2 + 1]
                    }
                }
            }
        }
        cbFull.withUnsafeBufferPointer { u in
            guard let p = u.baseAddress else { return }
            scalePlane(p, srcW: cw, srcH: ch, srcRow: cw, dst: &uScaled, dstW: hw, dstH: hh, dstRow: hw)
        }
        crFull.withUnsafeBufferPointer { v in
            guard let p = v.baseAddress else { return }
            scalePlane(p, srcW: cw, srcH: ch, srcRow: cw, dst: &vScaled, dstW: hw, dstH: hh, dstRow: hw)
        }

        switch mode {
        case .yuv:
            // Tight planar Y, then U, then V: the order the Classic sink
            // (s5l8702_video_write_yuv) reads and writes into the guest plane.
            let yBytes = w * h
            let uvBytes = hw * hh
            out.withUnsafeMutableBufferPointer { dst in
                guard let base = dst.baseAddress else { return }
                yScaled.withUnsafeBufferPointer { src in
                    base.update(from: src.baseAddress!, count: yBytes)
                }
                uScaled.withUnsafeBufferPointer { src in
                    base.advanced(by: yBytes).update(from: src.baseAddress!, count: uvBytes)
                }
                vScaled.withUnsafeBufferPointer { src in
                    base.advanced(by: yBytes + uvBytes).update(from: src.baseAddress!, count: uvBytes)
                }
            }
        case .rgb:
            // The runner's RGB565 sink is BT.601 limited range (video_yuv.h);
            // HD sources use BT.709 like the decoder's own matrix.
            let bt709 = info.sourceHeight > 576
            convertRGB565(fullRange: fullRange, bt709: bt709, into: &out)
        }
        return true
    }

    /// Scale one 8-bit plane to the destination size with vImage, or copy rows
    /// when the sizes match (the common 320x240 case needs no filter).
    private func scalePlane(_ src: UnsafePointer<UInt8>, srcW: Int, srcH: Int, srcRow: Int,
                            dst: inout [UInt8], dstW: Int, dstH: Int, dstRow: Int) {
        dst.withUnsafeMutableBufferPointer { d in
            guard let dp = d.baseAddress, d.count >= dstRow * dstH else { return }
            if srcW == dstW && srcH == dstH {
                if srcRow == dstW {
                    memcpy(dp, src, dstW * dstH)
                } else {
                    for row in 0..<dstH {
                        memcpy(dp + row * dstRow, src + row * srcRow, dstW)
                    }
                }
                return
            }
            var s = vImage_Buffer(data: UnsafeMutableRawPointer(mutating: src),
                                  height: vImagePixelCount(srcH),
                                  width: vImagePixelCount(srcW),
                                  rowBytes: srcRow)
            var db = vImage_Buffer(data: dp,
                                   height: vImagePixelCount(dstH),
                                   width: vImagePixelCount(dstW),
                                   rowBytes: dstRow)
            _ = vImageScale_Planar8(&s, &db, nil, vImage_Flags(kvImageNoFlags))
        }
    }

    /// Convert the scaled 320x240 YUV planes to RGB565 little-endian using
    /// BT.601 (SD) or BT.709 (HD) coefficients, limited range unless the
    /// decoder handed back a full-range buffer.
    private func convertRGB565(fullRange: Bool, bt709: Bool, into out: inout [UInt8]) {
        let w = VideoPanel.width
        let h = VideoPanel.height
        let hw = w / 2
        let kr = bt709 ? 1.5748 : 1.402
        let kgu = bt709 ? -0.1873 : -0.344136
        let kgv = bt709 ? -0.4681 : -0.714136
        let kb = bt709 ? 1.8556 : 1.772
        let yScale = fullRange ? 1.0 : 1.164383
        let yOff = fullRange ? 0.0 : -16.0
        yScaled.withUnsafeBufferPointer { yp in
            uScaled.withUnsafeBufferPointer { up in
                vScaled.withUnsafeBufferPointer { vp in
                    out.withUnsafeMutableBufferPointer { dst in
                        guard let yBase = yp.baseAddress, let uBase = up.baseAddress,
                              let vBase = vp.baseAddress, let d = dst.baseAddress else { return }
                        var o = 0
                        for row in 0..<h {
                            let yRow = yBase + row * w
                            let cRow = (row >> 1) * hw
                            for col in 0..<w {
                                let yv = (Double(yRow[col]) + yOff) * yScale
                                let u = Double(uBase[cRow + (col >> 1)]) - 128.0
                                let v = Double(vBase[cRow + (col >> 1)]) - 128.0
                                let r = Self.clamp8(yv + kr * v) >> 3
                                let g = Self.clamp8(yv + kgu * u + kgv * v) >> 2
                                let b = Self.clamp8(yv + kb * u) >> 3
                                let px = UInt16((r << 11) | (g << 5) | b)
                                d[o] = UInt8(px & 0xff)
                                d[o + 1] = UInt8(px >> 8)
                                o += 2
                            }
                        }
                    }
                }
            }
        }
    }

    private static func clamp8(_ value: Double) -> Int {
        let i = Int(value.rounded())
        return i < 0 ? 0 : (i > 255 ? 255 : i)
    }
}

/// Frame pacing against the runner's clock, mirroring podium-video.c: the
/// picture for film time `ms` is due at `zeroUs + ms * 1000` on the host's
/// monotonic clock, where `zeroUs` is anchored at the runner's start/seek
/// origin. A picture more than `latePaintUs` late is decoded but not painted:
/// the helper catches up at decode speed instead of painting stale pictures
/// that the runner would drop or hold (video.c take_frame accepts only the
/// window from 400 ms behind to 120 ms ahead of the guest's audio clock).
/// A decoder slower than the film still paints one picture per `stallUs` so
/// the screen never freezes on a busy host.
struct VideoPacer {
    /// Pictures later than this are skipped (decoded only) while catching up.
    static let latePaintUs: Int64 = 120_000
    /// With nothing painted for this long, paint one late picture anyway.
    static let stallUs: Int64 = 500_000
    /// A write longer than this means the runner is holding frames back, so
    /// its clock is behind ours: follow it. macOS FIFOs hold only 8 KiB and
    /// the runner polls them every 8 ms, so one 115 KiB picture legitimately
    /// takes ~100 ms through the pipe; that is throughput, not a hold, and
    /// must not move the clock (the helper drops frames to stay on time).
    static let slowWriteUs: Int64 = 250_000

    var zeroUs: Int64
    var paintedUs: Int64 = 0

    /// The host's monotonic clock in microseconds, the same clock the
    /// runner's now_ms() reads on macOS.
    static func monotonicUs() -> Int64 {
        var ts = timespec()
        clock_gettime(CLOCK_MONOTONIC, &ts)
        return Int64(ts.tv_sec) * 1_000_000 + Int64(ts.tv_nsec) / 1000
    }

    /// Wait until the picture at `ms` (after the start) is due. Returns false
    /// when the picture should only be decoded (more than `latePaintUs` late,
    /// or ahead of schedule). `shouldStop` ends the wait on
    /// SIGTERM; `takeResume` clears the debt a pause (SIGSTOP/SIGCONT)
    /// accumulated so resuming does not dump frames.
    mutating func wait(ms: Int64, shouldStop: () -> Bool, takeResume: () -> Bool) -> Bool {
        while true {
            let now = VideoPacer.monotonicUs()
            var due = zeroUs + ms * 1000
            if takeResume() {
                zeroUs += now - due
                due = now
            }
            if shouldStop() { return false }
            if now >= due {
                if now - due <= VideoPacer.latePaintUs { return true }
                return now - paintedUs >= VideoPacer.stallUs
            }
            let remain = due - now
            usleep(useconds_t(min(remain, 20_000)))
        }
    }

    /// The picture went out after `fromUs`. A long write means the runner is
    /// holding pictures back, so its clock is behind ours: follow it.
    mutating func sent(fromUs: Int64) {
        paintedUs = VideoPacer.monotonicUs()
        if paintedUs - fromUs > VideoPacer.slowWriteUs { zeroUs += paintedUs - fromUs }
    }
}

/// Signal flags for the helper's main loop. SIGSTOP cannot be caught (the
/// kernel stops the process); SIGCONT sets `continued` so the pacer can
/// forgive the paused interval, exactly like podium-video.c's g_continued.
private var podiumStop: Int32 = 0
private var podiumContinued: Int32 = 0
private func podiumOnTerm(_ sig: Int32) { podiumStop = 1 }
private func podiumOnCont(_ sig: Int32) { podiumContinued = 1 }

/// The podium-video helper itself: parses the runner's arguments, decodes the
/// movie and streams framed pictures into the runner's named pipe.
enum PodiumVideo {
    static func put16(_ buf: inout [UInt8], _ at: Int, _ value: UInt16) {
        buf[at] = UInt8(value & 0xff)
        buf[at + 1] = UInt8((value >> 8) & 0xff)
    }

    static func put32(_ buf: inout [UInt8], _ at: Int, _ value: UInt32) {
        buf[at] = UInt8(value & 0xff)
        buf[at + 1] = UInt8((value >> 8) & 0xff)
        buf[at + 2] = UInt8((value >> 16) & 0xff)
        buf[at + 3] = UInt8((value >> 24) & 0xff)
    }

    /// Write every byte or report failure; a closed pipe (the runner stopped
    /// the movie) is not an error to retry.
    static func writeAll(fd: Int32, _ bytes: UnsafeRawPointer, _ count: Int) -> Bool {
        var offset = 0
        while offset < count {
            let n = write(fd, bytes.advanced(by: offset), count - offset)
            if n < 0 {
                if errno == EINTR { continue }
                return false
            }
            if n == 0 { return false }
            offset += n
        }
        return true
    }

    /// Write the movie facts the runner reads before the first frame.
    static func writeMeta(path: String, info: VideoClipInfo) {
        let text = "duration_ms=\(info.durationMs)\nwidth=\(VideoPanel.width)\nheight=\(VideoPanel.height)\naudio_rate=\(info.audioRate)\n"
        let fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0o666)
        guard fd >= 0 else { return }
        _ = text.withCString { writeAll(fd: fd, $0, strlen($0)) }
        close(fd)
    }

    private static func log(_ line: String) {
        FileHandle.standardError.write((line + "\n").data(using: .utf8) ?? Data())
    }

    private static func stopRequested() -> Bool { podiumStop != 0 }

    private static func takeResume() -> Bool {
        if podiumContinued == 0 { return false }
        podiumContinued = 0
        return true
    }

    /// Decode `movie` from `startMs` to the end, writing IPV1/IPV2 frames to
    /// `fifoFd` on the runner's clock (`originMs` is the CLOCK_MONOTONIC
    /// millisecond at which the picture at start-ms is due, 0 for now).
    /// Returns 0 at end of film or SIGTERM, 1 on a decode or write failure.
    static func run(movie: String, fifoFd: Int32, meta: String?, startMs: Int,
                    originMs: Int64, mode: VideoOutputMode) -> Int32 {
        podiumStop = 0
        podiumContinued = 0
        signal(SIGTERM, podiumOnTerm)
        signal(SIGINT, podiumOnTerm)
        signal(SIGCONT, podiumOnCont)
        signal(SIGPIPE, SIG_IGN)

        let decoder: VideoToolboxMovie
        do {
            decoder = try VideoToolboxMovie(url: URL(fileURLWithPath: movie), mode: mode, startMs: startMs)
        } catch {
            log("podium-video: \(error)")
            return 1
        }
        let info = decoder.info
        if let meta { writeMeta(path: meta, info: info) }
        log(String(format: "podium-video: %@: videotoolbox %dx%d, duration %d ms, %.2f fps, audio %d Hz, start %d ms",
                   movie, info.sourceWidth, info.sourceHeight, info.durationMs,
                   info.frameRate, info.audioRate, startMs))

        let originUs = (originMs > 0 ? originMs : VideoPacer.monotonicUs() / 1000) * 1000
        var pacer = VideoPacer(zeroUs: originUs)
        var seq: UInt32 = 0
        var payload = [UInt8](repeating: 0, count: mode == .yuv ? VideoPanel.yuvPayloadBytes : VideoPanel.rgbPayloadBytes)
        while !stopRequested() {
            guard let ms = decoder.decodeNext(into: &payload) else { break }
            seq &+= 1
            // The runner's seek can leave a picture just before the target;
            // the C helper drops anything more than 2 ms early.
            if startMs > 0 && ms < startMs - 2 { continue }
            if !pacer.wait(ms: Int64(ms - startMs), shouldStop: stopRequested, takeResume: takeResume) {
                continue
            }
            // Measured after the wait: only a slow write (the runner holding
            // pictures back) moves the deadline, never the pacing sleep itself.
            let fromUs = VideoPacer.monotonicUs()
            var header = [UInt8](repeating: 0, count: VideoPanel.headerBytes)
            put32(&header, 0, mode == .yuv ? VideoPanel.magicYUV420 : VideoPanel.magicRGB565)
            put16(&header, 4, UInt16(VideoPanel.width))
            put16(&header, 6, UInt16(VideoPanel.height))
            put32(&header, 8, seq)
            put32(&header, 12, UInt32(truncatingIfNeeded: ms))
            let wrote = header.withUnsafeBytes { raw -> Bool in
                guard let base = raw.baseAddress else { return false }
                return writeAll(fd: fifoFd, base, header.count)
            }
            if !wrote { return 1 }
            let wrotePayload = payload.withUnsafeBytes { raw -> Bool in
                guard let base = raw.baseAddress else { return false }
                return writeAll(fd: fifoFd, base, payload.count)
            }
            if !wrotePayload { return 1 }
            pacer.sent(fromUs: fromUs)
        }
        return 0
    }
}
