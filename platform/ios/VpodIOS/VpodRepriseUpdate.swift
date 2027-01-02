// VpodRepriseUpdate.swift: self-update for the RepriseOS release bundle and
// extensions on iOS. The RepriseOS project publishes `repriseos-classic.zip`
// plus `SHA256SUMS` on its latest GitHub release. The bundle carries an OS
// recipe and data blob that build the new `reprise.bin` on this device with
// the shared in-process assembler (vpod_ios_assemble), plus optional core
// extension blobs for older releases. Installed extensions with a newer
// catalog version are refreshed from the vPod repository and RepriseOS
// catalog. Store builds refuse online updates and keep manual firmware/game
// import only.

#if canImport(UIKit) && os(iOS)
import Foundation

enum VpodRepriseUpdater {
    static let api = "https://api.github.com/repos/RepriseOS/repriseos/releases/latest"
    static let allowedHosts: Set<String> = [
        "api.github.com", "github.com", "objects.githubusercontent.com",
        "codeload.github.com", "raw.githubusercontent.com",
        "release-assets.githubusercontent.com",
    ]
    static let excluded: Set<String> = ["battery-percentage"]
    static let maxDownload = 128 << 20
    static let maxBlob = 32 << 20

    static func update(drive: URL, firmwareDir: URL, osos: URL?,
                       onProgress: ((VpodInstallProgressSnapshot) -> Void)? = nil) throws -> String {
        #if VPOD_STORE_BUILD
        throw GetMoreError("Online updates are off in this build. Use Developer > Install Firmware Files to add firmware.")
        #else
        _ = try? VpodStorage.backupRockboxForks(drive)
        let releaseData = try fetch(api, timeout: 30)
        guard let release = try JSONSerialization.jsonObject(with: releaseData) as? [String: Any],
              let tag = release["tag_name"] as? String, !tag.isEmpty,
              let assets = release["assets"] as? [[String: Any]] else {
            throw GetMoreError("The RepriseOS release information could not be read.")
        }
        var urls: [String: String] = [:]
        for a in assets {
            if let name = a["name"] as? String, let url = a["browser_download_url"] as? String {
                urls[name] = url
            }
        }
        guard let zipURL = urls["repriseos-classic.zip"], let sumsURL = urls["SHA256SUMS"] else {
            throw GetMoreError("The latest RepriseOS release has no extension bundle.")
        }
        let zipData = try fetch(zipURL, timeout: 120, onProgress: onProgress)
        guard zipData.count <= maxDownload else { throw GetMoreError("The RepriseOS bundle is too large.") }
        let sumsText = String(decoding: try fetch(sumsURL, timeout: 30), as: UTF8.self)
        var sums: [String: String] = [:]
        for line in sumsText.split(whereSeparator: { $0 == "\n" || $0 == "\r" }) {
            let parts = line.split(whereSeparator: { $0 == " " || $0 == "\t" }).map(String.init)
            if parts.count == 2, parts[0].count == 64 {
                sums[parts[1]] = parts[0].lowercased()
            }
        }
        if let want = sums["repriseos-classic.zip"], GetMoreInstaller.sha256Hex(zipData) != want {
            throw GetMoreError("The RepriseOS bundle does not match SHA256SUMS.")
        }
        let archive = try ZipArchive(data: zipData)
        let byName = Dictionary(uniqueKeysWithValues: archive.entries.map { ($0.name, $0) })
        guard let manifestEntry = byName["manifest.json"],
              let manifestObj = try JSONSerialization.jsonObject(with: archive.data(for: manifestEntry)) as? [String: Any] else {
            throw GetMoreError("The RepriseOS bundle has no readable manifest.json.")
        }
        let components = manifestObj["components"] as? [String: Any] ?? [:]
        let fm = FileManager.default

        // Every content-addressed blob must match its own name before any of
        // them is used. On a release with a newer manifest shape this still
        // rejects a corrupt download instead of trusting it.
        for e in archive.entries where e.name.hasSuffix(".blob") {
            let digest = String(e.name.dropLast(5)).lowercased()
            guard digest.count == 64, digest.allSatisfy({ $0.isHexDigit }) else { continue }
            let data = try archive.data(for: e)
            guard data.count <= maxBlob, GetMoreInstaller.sha256Hex(data) == digest else {
                throw GetMoreError("The RepriseOS bundle file \(e.name) failed its checksum.")
            }
            if let listed = sums[e.name], listed.lowercased() != digest {
                throw GetMoreError("The RepriseOS bundle file \(e.name) does not match SHA256SUMS.")
            }
        }

        func blob(_ sha: String, label: String) throws -> Data {
            let digest = sha.lowercased()
            guard digest.count == 64, let entry = byName[digest + ".blob"] else {
                throw GetMoreError("The RepriseOS bundle is missing \(label).")
            }
            let data = try archive.data(for: entry)
            guard data.count <= maxBlob, GetMoreInstaller.sha256Hex(data) == digest else {
                throw GetMoreError("The RepriseOS \(label) failed its checksum.")
            }
            return data
        }

        // 1. Update the installed extension set when the release names one.
        // Newer RepriseOS releases (schema 2) carry no core extension blobs;
        // their recipe/body carries the core, so an empty set is not an error.
        var core = 0
        let extDir = drive.appendingPathComponent("Reprise/Extensions")
        let removedDir = drive.appendingPathComponent("Reprise/Extensions.removed")
        try fm.createDirectory(at: extDir, withIntermediateDirectories: true)
        if let exts = components["extensions"] as? [String: Any],
           let files = exts["files"] as? [String: String], !files.isEmpty {
            for (key, sha) in files {
                let id = key.replacingOccurrences(of: "_", with: "-")
                guard !excluded.contains(id), !id.isEmpty, id.count <= 63,
                      id.range(of: "^[A-Za-z0-9_-]+$", options: .regularExpression) != nil,
                      sha.count == 64 else { continue }
                let data = try blob(sha, label: "extension \(id)")
                let target = extDir.appendingPathComponent(id + ".rvx")
                try data.write(to: target, options: .atomic)
                try? fm.removeItem(at: removedDir.appendingPathComponent(id + ".rvx"))
                core += 1
            }
        }

        // 2. Build and install the RepriseOS body from the release's OS recipe.
        // A release may also (or instead) ship a direct `reprise.bin` asset.
        try fm.createDirectory(at: firmwareDir, withIntermediateDirectories: true)
        var bodyUpdated = false
        var bodyNote = ""
        let ososFiles = (components["osos"] as? [String: Any])?["files"] as? [String: String]
        if let recipeSha = ososFiles?["recipe"], let dataSha = ososFiles?["data"] {
            guard let ososURL = osos, fm.fileExists(atPath: ososURL.path) else {
                throw GetMoreError("The iPod Classic 2.0.5 OS image is needed to assemble this RepriseOS release.")
            }
            let recipe = try blob(recipeSha, label: "OS recipe")
            let data = try blob(dataSha, label: "OS data")
            let tmp = fm.temporaryDirectory.appendingPathComponent("vpod-assemble-\(UUID().uuidString)")
            try fm.createDirectory(at: tmp, withIntermediateDirectories: true)
            defer { try? fm.removeItem(at: tmp) }
            let recipePath = tmp.appendingPathComponent("recipe.json")
            let dataPath = tmp.appendingPathComponent("data.bin")
            let outPath = tmp.appendingPathComponent("reprise.bin")
            try recipe.write(to: recipePath, options: .atomic)
            try data.write(to: dataPath, options: .atomic)
            let rc = recipePath.path.withCString { r in
                dataPath.path.withCString { d in
                    ososURL.path.withCString { o in
                        outPath.path.withCString { p in
                            vpod_ios_assemble(r, d, o, p)
                        }
                    }
                }
            }
            guard rc == 0, let body = try? Data(contentsOf: outPath),
                  body.count > 0x800, body.prefix(7) == Data("87021.0".utf8) else {
                throw GetMoreError("Could not assemble this RepriseOS release from its OS recipe.")
            }
            let target = firmwareDir.appendingPathComponent("reprise.bin")
            if fm.fileExists(atPath: target.path) {
                let backup = firmwareDir.appendingPathComponent("reprise.bin.bak")
                try? fm.removeItem(at: backup)
                try? fm.copyItem(at: target, to: backup)
            }
            try body.write(to: target, options: .atomic)
            bodyUpdated = true
            bodyNote = ", OS body updated"
        } else if let bodyURL = urls["reprise.bin"] {
            let body = try fetch(bodyURL, timeout: 120, onProgress: onProgress)
            let want = sums["reprise.bin"] ?? ""
            guard body.count > 64, want.count != 64 || GetMoreInstaller.sha256Hex(body) == want else {
                throw GetMoreError("The RepriseOS body failed its checksum.")
            }
            let target = firmwareDir.appendingPathComponent("reprise.bin")
            if fm.fileExists(atPath: target.path) {
                let backup = firmwareDir.appendingPathComponent("reprise.bin.bak")
                try? fm.removeItem(at: backup)
                try? fm.copyItem(at: target, to: backup)
            }
            try body.write(to: target, options: .atomic)
            bodyUpdated = true
            bodyNote = ", body updated"
        } else {
            bodyNote = ", body unchanged (release has no OS recipe)"
        }

        // 3. Record the release marker on the drive and in the firmware folder.
        let driveMarker = drive.appendingPathComponent("Reprise/reprise-version")
        try fm.createDirectory(at: driveMarker.deletingLastPathComponent(), withIntermediateDirectories: true)
        try (tag + "\n").write(to: driveMarker, atomically: true, encoding: .utf8)
        try? (tag + "\n").write(to: firmwareDir.appendingPathComponent("RepriseOS.version"),
                                atomically: true, encoding: .utf8)

        // 4. Refresh installed extensions that have a newer catalog version
        // from the vPod repository and the RepriseOS catalog.
        var extras = 0
        var failed: [String] = []
        let catalog = GetMoreCatalog.load(drive: drive)
        let installed = catalog.filter { $0.kind == "extension" && $0.state == "update" }
        for item in installed {
            do {
                guard let match = catalog.first(where: { $0.kind == "extension" && $0.id == item.id }) else { continue }
                try GetMoreInstaller.install(match, all: catalog, drive: drive)
                extras += 1
            } catch {
                failed.append(item.name)
            }
        }
        let tail = failed.isEmpty ? "" : " Could not update: " + failed.joined(separator: ", ") + "."
        var summary: [String] = []
        if bodyUpdated { summary.append("OS body") }
        if core > 0 { summary.append("\(core) core extension\(core == 1 ? "" : "s")") }
        if extras > 0 { summary.append("\(extras) extension update\(extras == 1 ? "" : "s")") }
        if summary.isEmpty { summary.append(bodyNote.isEmpty ? "release checked" : String(bodyNote.dropFirst(2))) }
        return "RepriseOS \(tag): updated " + summary.joined(separator: ", ") + "." + tail
        #endif
    }

    private static func fetch(_ urlString: String, timeout: TimeInterval,
                              onProgress: ((VpodInstallProgressSnapshot) -> Void)? = nil) throws -> Data {
        guard let url = URL(string: urlString), let host = url.host?.lowercased(),
              allowedHosts.contains(host) else {
            throw GetMoreError("No trusted download address.")
        }
        var req = URLRequest(url: url)
        req.timeoutInterval = timeout
        req.setValue("vPod-iOS/1.0", forHTTPHeaderField: "User-Agent")
        let (fetched, status) = VpodStreamingDownload.fetch(request: req, maxBytes: maxDownload,
                                                            timeout: timeout, onProgress: onProgress)
        guard status >= 200, status < 300, let data = fetched else {
            throw GetMoreError("Download failed. Check the network connection.")
        }
        return data
    }
}

#endif
