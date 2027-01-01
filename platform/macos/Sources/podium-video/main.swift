// podium-video: the macOS host movie decoder the runner's video service
// spawns (PODIUM_VIDEO). It implements the same command-line contract as
// firmware/poc/podium-video.c using VideoToolbox; Sources/VpodMac/VideoDecoder.swift
// holds the decoder, the IPV1/IPV2 framing and the frame pacing.
//
//   podium-video <movie> <frame-fifo> [meta-file] [start-ms] [origin-ms] [rgb|yuv]

import Foundation

let argv = Array(CommandLine.arguments.dropFirst())
guard argv.count >= 2 else {
    FileHandle.standardError.write(Data("usage: podium-video <movie> <frame-fifo> [meta-file] [start-ms] [origin-ms] [rgb|yuv]\n".utf8))
    exit(2)
}
let movie = argv[0]
let fifo = argv[1]
let meta: String? = argv.count > 2 && !argv[2].isEmpty ? argv[2] : nil
let startMs = max(0, argv.count > 3 ? (Int(argv[3]) ?? 0) : 0)
let originMs = max(0, argv.count > 4 ? (Int64(argv[4]) ?? 0) : 0)
let mode: VideoOutputMode = argv.count > 5 && argv[5] == "yuv" ? .yuv : .rgb

// Opening the pipe for writing waits for the runner's read end, as in the C
// helper: the runner creates the FIFO and opens it before forking us.
let out = open(fifo, O_WRONLY)
guard out >= 0 else {
    FileHandle.standardError.write(Data("podium-video: cannot open \(fifo)\n".utf8))
    exit(1)
}
let status = PodiumVideo.run(movie: movie, fifoFd: out, meta: meta, startMs: startMs,
                             originMs: originMs, mode: mode)
close(out)
if status != 0 {
    FileHandle.standardError.write(Data("podium-video: \(movie) did not decode\n".utf8))
}
exit(status)
