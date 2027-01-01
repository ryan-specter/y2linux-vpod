import Foundation
import AppKit
import ImageIO
func fp(_ pid: pid_t) -> Int {
    var ri = rusage_info_v2()
    _ = withUnsafeMutablePointer(to: &ri) { $0.withMemoryRebound(to: rusage_info_t?.self, capacity: 1) { proc_pid_rusage(pid, RUSAGE_INFO_V2, $0) } }
    return Int(ri.ri_phys_footprint >> 10)
}
func run(_ s: Double) { let e = Date().addingTimeInterval(s); while Date() < e { autoreleasepool { RunLoop.main.run(until: Date().addingTimeInterval(0.05)) } } }
let a = CommandLine.arguments
let b = RunnerBridge()
var last: CGImage?
b.onFrame = { last = $0 }
b.onStatus = { print("status", $0) }
b.start()
while b.frameCount == 0 { run(0.2) }
run(12)
for k in a[2].split(separator: ",") {
    switch k {
    case "e": b.sendRaw("e"); run(0.8)
    case "q": b.sendRaw("q"); run(0.8)
    case "S": b.press("\n", releaseDelay: 0.07); run(1.5)
    case "P": b.press("P", releaseDelay: 0.085); run(1.5)
    case "M": b.press("M", releaseDelay: 0.085); run(1.5)
    default: run(1)
    }
}
var kids = [pid_t](repeating: 0, count: 16)
proc_listchildpids(getpid(), &kids, 64)
let r = kids[0]
for i in 0...8 {
    print(String(format: "%@ t=%3ds bridge=%.1fMB runner=%.1fMB pcm=%dKB loud=%dKB frames=%d", a[1], i*15, Double(fp(getpid()))/1024, Double(fp(r))/1024, Int(b.audio.totalBytesReceived/1024), Int(b.audio.nonSilentBytesReceived/1024), Int(b.frameCount)))
    fflush(stdout)
    if i < 8 { run(15) }
}
if let img = last, let d = CGImageDestinationCreateWithURL(URL(fileURLWithPath: "/tmp/gmac/mem-\(a[1]).png") as CFURL, "public.png" as CFString, 1, nil) { CGImageDestinationAddImage(d, img, nil); CGImageDestinationFinalize(d) }
b.stop()
