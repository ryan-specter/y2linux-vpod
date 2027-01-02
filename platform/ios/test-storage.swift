// Host check of VpodStorage: content detection and a fresh start that empties
// only the drive folder. Run with test-storage.sh on a computer; no simulator
// or device needed.
import Foundation

func check(_ ok: Bool, _ what: String) {
    guard ok else { print("FAIL: \(what)"); exit(1) }
}

let root = URL(fileURLWithPath: CommandLine.arguments[1], isDirectory: true)
let drive = root.appendingPathComponent("Drive", isDirectory: true)
let fm = FileManager.default
try fm.createDirectory(at: drive, withIntermediateDirectories: true)

// A bare drive has no content; media and a library do.
check(!VpodStorage.driveHasContent(drive), "bare drive has no content")
let music = drive.appendingPathComponent("Music", isDirectory: true)
try fm.createDirectory(at: music, withIntermediateDirectories: true)
try "x".write(to: music.appendingPathComponent("a.mp3"), atomically: true, encoding: .utf8)
check(VpodStorage.driveHasContent(drive), "media counts as content")
try fm.removeItem(at: music)
let itunes = drive.appendingPathComponent("iPod_Control/iTunes", isDirectory: true)
try fm.createDirectory(at: itunes, withIntermediateDirectories: true)
try "db".write(to: itunes.appendingPathComponent("iTunesDB"), atomically: true, encoding: .utf8)
check(VpodStorage.driveHasContent(drive), "library counts as content")

// Beside the drive: the app's own folders that a fresh start must survive.
let pending = root.appendingPathComponent("Import", isDirectory: true)
try fm.createDirectory(at: pending, withIntermediateDirectories: true)
try "wait".write(to: pending.appendingPathComponent("b.mp3"), atomically: true, encoding: .utf8)

// Rockbox/fork folders are backed up under .vpod-store/backups/<stamp>/ with
// backup.json and survive startFresh.
let rb = drive.appendingPathComponent(".rockbox", isDirectory: true)
try fm.createDirectory(at: rb, withIntermediateDirectories: true)
try "theme=dark\n".write(to: rb.appendingPathComponent("config.cfg"), atomically: true, encoding: .utf8)
let backupDir = try VpodStorage.backupRockboxForks(drive)
check(backupDir != nil, "fork backup created")
let metaURL = backupDir!.appendingPathComponent("backup.json")
check(fm.fileExists(atPath: metaURL.path), "backup.json written")
let metaObj = try JSONSerialization.jsonObject(with: Data(contentsOf: metaURL)) as? [String: Any]
check((metaObj?["fork"] as? [String]) == [".rockbox"] && (metaObj?["files"] as? Int) == 1,
      "backup.json records fork and file count")
let removed = try VpodStorage.startFresh(drive)
check(removed >= 1, "fresh removed the drive contents (\(removed))")
check(!VpodStorage.driveHasContent(drive), "drive is fresh")
check(fm.fileExists(atPath: pending.appendingPathComponent("b.mp3").path),
      "files outside the drive survive")
check(fm.fileExists(atPath: metaURL.path),
      "fork backups survive startFresh")
check(try VpodStorage.startFresh(drive) == 0, "fresh on a bare drive removes nothing")

// Drive-loss fail-soft: the Drive folder deleted in Files, then the app's
// recreate sequence — the folder comes back empty and never holds ghosts.
try fm.removeItem(at: drive)
check(!fm.fileExists(atPath: drive.path), "deleted drive is gone")
try fm.createDirectory(at: drive, withIntermediateDirectories: true)
check(fm.fileExists(atPath: drive.path), "recreated drive is there")
check(!VpodStorage.driveHasContent(drive), "recreated drive has no content")
check(try VpodStorage.startFresh(drive) == 0, "fresh on the recreated drive removes nothing")

print("ios-storage: PASS (content detection; fresh empties only the drive)")
