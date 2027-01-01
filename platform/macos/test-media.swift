// test-media.swift: checks the media-integration logic (NowPlaying.swift)
// without booting a guest or touching MediaPlayer: guest volume mapping and
// closed-loop stepping, media-key routing (active -> Click Wheel buttons,
// background -> Mikey inline-remote signal), TrackMetadata JSON, and the
// Now Playing model incl. the vPod fallback. The helper itself (iTunesDB +
// ArtworkDB) runs in test-media.sh.

import Foundation

var failures = 0
func check(_ cond: Bool, _ what: String) {
    if cond { print("ok   \(what)") } else { print("FAIL \(what)"); failures += 1 }
}
func near(_ a: Double, _ b: Double, _ tol: Double = 0.002) -> Bool { abs(a - b) <= tol }

// 1. Guest volume: cB attenuation -> slider percent (linear guest level 0...256).
check(near(GuestVolume.percent(leftCb: 0), 1.0), "0 cB is full volume (100%)")
check(near(GuestVolume.percent(leftCb: 602), 0.5), "-6 dB (602 cB) is half the guest level (50%)")
check(near(GuestVolume.percent(leftCb: 2000), 0.1), "-20 dB (2000 cB) is 10%")
check(near(GuestVolume.percent(leftCb: 6000), 0.001), "-60 dB is 0.1%")
check(GuestVolume.percent(leftCb: 0xffff) == 0, "mute (0xffff) is 0%")
check(GuestVolume.level(leftCb: 0) == 256, "0 cB is level 256")
check(GuestVolume.level(leftCb: 602) == 128, "602 cB is level 128")
check(GuestVolume.level(leftCb: 0xffff) == 0, "mute is level 0")
check(GuestVolume.targetLevel(percent: 0.5) == 128, "50% slider is level 128")
check(GuestVolume.targetLevel(percent: 1.0) == 256, "100% slider is level 256")
check(GuestVolume.targetLevel(percent: 0) == 0, "0% slider is level 0")

// 2. Closed-loop stepping: two guest levels per volume-key press, stop within one.
check(GuestVolume.step(fromCb: 0, toPercent: 0.5) == .down, "full guest to 50% steps down")
check(GuestVolume.step(fromCb: 602, toPercent: 0.5) == .none, "level 128 already at 50%")
check(GuestVolume.step(fromCb: 0xffff, toPercent: 0.1) == .up, "muted guest steps up toward 10%")
check(GuestVolume.step(fromCb: 0, toPercent: 1.0) == .none, "full guest at 100% does not press")
let down = GuestVolume.presses(fromCb: 0, toPercent: 0.5)
check(down.up == 0 && down.down == 64, "100% -> 50% is 64 down presses (128 levels / 2)")
let up = GuestVolume.presses(fromCb: 602, toPercent: 1.0)
check(up.up == 64 && up.down == 0, "50% -> 100% is 64 up presses")
check(GuestVolume.keyBytes(up: true) == Array("Vv".utf8), "volume up is the Mikey V press+release pair")
check(GuestVolume.keyBytes(up: false) == Array("Nn".utf8), "volume down is the Mikey N press+release pair")

// 3. Media-key routing: active -> wheel buttons, background -> Mikey signal.
check(MediaKeys.route(active: true) == .wheel, "active app routes to the wheel")
check(MediaKeys.route(active: false) == .mikey, "background app routes to Mikey")
check(MediaKeys.action(for: .playPause, active: true, playing: true) == .press("P", releaseDelay: 0.085),
      "active play/pause is the wheel Play button")
check(MediaKeys.action(for: .playPause, active: false, playing: true) == .raw("K"),
      "background play/pause is the Mikey center click")
check(MediaKeys.action(for: .play, active: true, playing: false) == .press("P", releaseDelay: 0.085),
      "play while paused sends play")
check(MediaKeys.action(for: .play, active: true, playing: true) == .none,
      "play while already playing sends nothing")
check(MediaKeys.action(for: .pause, active: false, playing: true) == .raw("K"),
      "pause while playing sends the Mikey click in the background")
check(MediaKeys.action(for: .pause, active: true, playing: false) == .none,
      "pause while paused sends nothing")
check(MediaKeys.action(for: .next, active: true, playing: true) == .press("F", releaseDelay: 0.085),
      "next is the wheel Next button")
check(MediaKeys.action(for: .next, active: false, playing: true) == .press("F", releaseDelay: 0.085),
      "next stays the wheel Next button in the background (Mikey has no next channel)")
check(MediaKeys.action(for: .previous, active: false, playing: true) == .press("B", releaseDelay: 0.085),
      "previous is the wheel Previous button")

// 4. TrackMetadata JSON from vpod-media-ctl.
let json = """
{"ok": true, "title": "Midnight Drive", "artist": "vPod Acoustic", "album": "Classic Sessions",
 "genre": "Rock", "duration_ms": 215000, "track_path": "iPod_Control/Music/F08/VPABC.mp3",
 "artwork_id": 5, "artwork": "/tmp/cover.png"}
"""
if let meta = TrackMetadata.parse(Data(json.utf8)) {
    check(meta.ok && meta.title == "Midnight Drive" && meta.artist == "vPod Acoustic", "metadata title/artist parse")
    check(meta.album == "Classic Sessions" && meta.durationMs == 215000, "metadata album/duration parse")
    check(meta.trackPath == "iPod_Control/Music/F08/VPABC.mp3" && meta.artworkPath == "/tmp/cover.png",
          "metadata track path and artwork parse")
} else {
    check(false, "metadata JSON parses")
}
if let miss = TrackMetadata.parse(Data("{\"ok\": false, \"error\": \"track not in iTunesDB\"}".utf8)) {
    check(!miss.ok && miss.title.isEmpty, "a missing track parses as not-ok with empty fields")
} else {
    check(false, "a missing-track JSON parses")
}
check(TrackMetadata.parse(Data("not json".utf8)) == nil, "garbage is not metadata")

// 5. Now Playing model: metadata, fallback, publish rules.
var model = NowPlayingModel()
check(!model.shouldPublish, "nothing to publish before the guest plays or a track is known")
check(model.title == "vPod", "fallback title is vPod")
model.setPlaying(true)
check(model.shouldPublish && model.title == "vPod" && model.artist == "vPod Play",
      "playing without metadata reads as vPod / vPod Play")
var withTrack = NowPlayingModel()
withTrack.setTrack(TrackMetadata.parse(Data(json.utf8)))
withTrack.setPlaying(true)
check(withTrack.title == "Midnight Drive" && withTrack.artist == "vPod Acoustic" &&
      withTrack.album == "Classic Sessions" && withTrack.duration == 215.0,
      "metadata replaces the fallback")
check(withTrack.artworkPath == "/tmp/cover.png", "artwork path is carried")
var paused = withTrack
paused.setPlaying(false)
check(paused.shouldPublish, "a known track stays published while paused")
check(withTrack.differsVisibly(from: paused), "play state change is a visible difference")
var same = withTrack
check(!withTrack.differsVisibly(from: same), "an identical model is not a repaint")
var empty = withTrack
empty.setTrack(nil)
check(empty.title == "vPod", "clearing the track falls back to vPod")

print(failures == 0 ? "test-media: PASS" : "test-media: FAIL \(failures)")
exit(failures == 0 ? 0 : 1)
