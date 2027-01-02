// VpodGetMore.swift: the host Get More menu for iOS.
//
// The same catalog groups as the Mac and Android hosts: Games, Apps and
// Extensions, from the same catalogs (RepriseOS extensions and homebrew, the
// vPod extension packages, and the click-wheel games TSV). Games is ONE
// combined list of RepriseOS homebrew and click-wheel archive games sorted by
// name, and always ends with Install from File… for a local unencrypted zip
// or .ipg bundle (the fallback when the catalog cannot be reached). A store
// build lists RepriseOS homebrew games only. Y2-only and host-provided
// extensions are hidden.
//
// Installs follow the restart-notice contract (docs/GUEST-RESTART-NOTICES.md):
// the ask names the item before anything changes, the guest stops, the item
// is downloaded, checked and written to the drive, and the guest starts again
// with a done notice.

import UIKit
import CryptoKit
import UniformTypeIdentifiers
import zlib

final class GetMoreItem {
    let kind: String
    let id: String
    let name: String
    let version: String
    let author: String
    let summary: String
    let bytes: Int
    let url: String
    let sha256: String
    let requires: [String]
    var installed: Bool = false
    var state: String = "-"

    init(kind: String, id: String, name: String, version: String, author: String,
         summary: String, bytes: Int, url: String, sha256: String, requires: [String]) {
        self.kind = kind
        self.id = id
        self.name = name
        self.version = version
        self.author = author
        self.summary = summary
        self.bytes = bytes
        self.url = url
        self.sha256 = sha256
        self.requires = requires
    }

    var isFolderItem: Bool { kind == "game" || kind == "app" || kind == "clickwheel" }
    var groupFolder: String { kind == "app" ? "Apps" : "Games" }
}

struct GetMoreError: LocalizedError {
    let message: String
    init(_ m: String) { message = m }
    var errorDescription: String? { message }
}

enum GetMoreCatalog {
    /// Store builds present the Doom package as Freedoom (docs/BUNDLING.md).
    static func storeDisplayName(_ name: String) -> String {
        #if VPOD_STORE_BUILD
        return name.caseInsensitiveCompare("Doom") == .orderedSame ? "Freedoom" : name
        #else
        return name
        #endif
    }

    static let allKinds: [(String, String)] = [
        ("game", "Games"), ("app", "Apps"), ("extension", "Extensions"),
    ]
    /// A store build lists RepriseOS homebrew games only: click-wheel games
    /// and everything else install from a file.
    static var homebrewOnly: Bool {
        #if VPOD_STORE_BUILD
        return true
        #else
        return false
        #endif
    }
    static var kinds: [(String, String)] {
        homebrewOnly ? [("game", "Games")] : allKinds
    }

    /// One combined games list (RepriseOS homebrew + click-wheel archive)
    /// sorted by name; the other groups list their own kind.
    static func rows(_ items: [GetMoreItem], kind: String) -> [GetMoreItem] {
        let matching = items.filter {
            kind == "game" ? ($0.kind == "game" || $0.kind == "clickwheel") : $0.kind == kind
        }
        return matching.sorted { $0.name.localizedCaseInsensitiveCompare($1.name) == .orderedAscending }
    }
    /// Y2-only and host-provided extensions, hidden on this host.
    static let excluded: Set<String> = [
        "wifi", "bluetooth", "y2-radio", "y2-tvout", "usb-sync-charge", "youtube-music",
        "power-off", "reprise-update", "ext-diag", "extension-manager", "voice-memos",
        "usb-debug", "iap-auth-bypass", "battery-percentage",
    ]
    static let extBase = "https://raw.githubusercontent.com/RepriseOS/extensions/catalog/"
    static let extCatalog = extBase + "catalog-v2.json"
    static let hbCatalog = "https://raw.githubusercontent.com/RepriseOS/homebrew/catalog/catalog-v1.json"
    static let ownBase = "https://raw.githubusercontent.com/ryan-specter/y2linux-vpod/main/repriseOS-extensions/packages/"
    static let ownCatalog = ownBase + "catalog-v1.json"
    static let gamesRepo = "https://raw.githubusercontent.com/ryan-specter/y2linux-vpod/main"
    static let clickwheelCatalog = gamesRepo + "/firmware/poc/games/catalog-clickwheel.tsv"

    static func title(_ kind: String?) -> String {
        guard let kind else { return "Get More" }
        return kinds.first(where: { $0.0 == kind })?.1 ?? kind
    }

    private static func fetchData(_ url: String, timeout: TimeInterval = 20) -> Data? {
        guard let u = URL(string: url) else { return nil }
        var req = URLRequest(url: u)
        req.timeoutInterval = timeout
        req.setValue("vPod-iOS/1.0", forHTTPHeaderField: "User-Agent")
        let sem = DispatchSemaphore(value: 0)
        var out: Data?
        URLSession.shared.dataTask(with: req) { data, resp, _ in
            if let http = resp as? HTTPURLResponse, http.statusCode >= 200, http.statusCode < 300 {
                out = data
            }
            sem.signal()
        }.resume()
        _ = sem.wait(timeout: .now() + timeout + 10)
        return out
    }

    private static func fetchJSON(_ url: String) -> Any? {
        guard let d = fetchData(url) else { return nil }
        return try? JSONSerialization.jsonObject(with: d)
    }

    private static func joinUrl(_ base: String, _ url: String) -> String {
        if url.isEmpty { return "" }
        if url.hasPrefix("http") { return url }
        if base.hasSuffix("/") { return base + url }
        if let slash = base.lastIndex(of: "/") { return String(base[..<slash]) + "/" + url }
        return url
    }

    private static func safeId(_ id: String) -> Bool {
        !id.isEmpty && id.count <= 63 && id.range(of: "^[A-Za-z0-9_-]+$", options: .regularExpression) != nil
    }

    /// Load every catalog source; one failing source does not hide the rest.
    static func load(drive: URL) -> [GetMoreItem] {
        var items: [GetMoreItem] = []
        let homebrewOnly = Self.homebrewOnly
        if !homebrewOnly,
           let root = fetchJSON(extCatalog) as? [String: Any],
           let exts = root["extensions"] as? [[String: Any]] {
            for e in exts {
                guard let id = e["id"] as? String, safeId(id), !excluded.contains(id) else { continue }
                let name = (e["name"] as? String) ?? id
                let desc = (e["description"] as? String) ?? ""
                let rels = (e["releases"] as? [[String: Any]]) ?? []
                for r in rels {
                    if (r["prerelease"] as? Bool) == true { continue }
                    guard (r["firmware_id"] as? String) == "660eb6ff",
                          let pkg = r["package"] as? [String: Any],
                          let url = pkg["url"] as? String,
                          let sha = pkg["sha256"] as? String, sha.count == 64 else { continue }
                    let needs = ((r["requires"] as? [Any]) ?? []).compactMap { $0 as? String }
                    items.append(GetMoreItem(kind: "extension", id: id, name: name,
                                             version: (r["version"] as? String) ?? "",
                                             author: (e["author"] as? String) ?? "Community",
                                             summary: desc, bytes: (pkg["size"] as? NSNumber)?.intValue ?? 0,
                                             url: joinUrl(extBase, url), sha256: sha.lowercased(), requires: needs))
                    break
                }
            }
        }
        if let root = fetchJSON(hbCatalog) as? [String: Any],
           let entries = root["entries"] as? [[String: Any]] {
            for e in entries {
                guard let id = e["id"] as? String, safeId(id) else { continue }
                var kind = ((e["kind"] as? String) ?? "game").lowercased()
                if kind == "homebrew-game" { kind = "game" }
                guard kind == "game" || kind == "app" else { continue }
                if homebrewOnly && kind != "game" { continue }
                guard let pkg = e["package"] as? [String: Any],
                      let url = pkg["url"] as? String, url.hasPrefix("https://") else { continue }
                let sha = ((pkg["sha256"] as? String) ?? "").lowercased()
                items.append(GetMoreItem(kind: kind, id: id, name: storeDisplayName((e["name"] as? String) ?? id),
                                         version: (e["version"] as? String) ?? "1.0",
                                         author: "Community", summary: (e["description"] as? String) ?? "",
                                         bytes: (pkg["size"] as? NSNumber)?.intValue ?? 0,
                                         url: url, sha256: sha, requires: ["homebrew"]))
            }
        }
        if !homebrewOnly,
           let root = fetchJSON(ownCatalog) as? [String: Any],
           let exts = root["extensions"] as? [[String: Any]] {
            for e in exts {
                guard let id = e["id"] as? String, safeId(id), !excluded.contains(id) else { continue }
                let rels = (e["releases"] as? [[String: Any]]) ?? []
                for r in rels {
                    if (r["prerelease"] as? Bool) == true { continue }
                    guard let pkg = r["package"] as? [String: Any],
                          let url = pkg["url"] as? String else { continue }
                    let sha = ((pkg["sha256"] as? String) ?? "").lowercased()
                    let needs = ((r["requires"] as? [Any]) ?? []).compactMap { $0 as? String }
                    items.append(GetMoreItem(kind: "extension", id: id, name: (e["name"] as? String) ?? id,
                                             version: (r["version"] as? String) ?? "",
                                             author: (e["author"] as? String) ?? "Ryan Specter",
                                             summary: (e["description"] as? String) ?? "",
                                             bytes: (pkg["size"] as? NSNumber)?.intValue ?? 0,
                                             url: joinUrl(ownBase, url), sha256: sha, requires: needs))
                    break
                }
            }
        }
        if !homebrewOnly, let d = fetchData(clickwheelCatalog), let text = String(data: d, encoding: .utf8) {
            for line in text.split(whereSeparator: { $0 == "\n" || $0 == "\r" }) {
                let parts = line.split(separator: "\t", omittingEmptySubsequences: false).map(String.init)
                guard parts.count >= 9, parts[0] == "clickwheel" else { continue }
                let id = parts[1].trimmingCharacters(in: .whitespaces)
                let file = parts[4].trimmingCharacters(in: .whitespaces)
                let sha = parts[5].trimmingCharacters(in: .whitespaces).lowercased()
                guard safeId(id), !file.isEmpty, sha.count == 64 else { continue }
                let encoded = file.addingPercentEncoding(withAllowedCharacters: .urlPathAllowed) ?? file
                let rel = "games/clickwheel-games/" + encoded
                items.append(GetMoreItem(kind: "clickwheel", id: id,
                                         name: parts[2].isEmpty ? id : parts[2],
                                         version: parts[3].isEmpty ? "1.0" : parts[3],
                                         author: parts[7].isEmpty ? "iTunes Store" : parts[7],
                                         summary: "A click-wheel game from the iTunes Store. You play it with the wheel and the buttons.",
                                         bytes: Int(parts[6]) ?? 0, url: gamesRepo + "/" + rel,
                                         sha256: sha, requires: ["homebrew"]))
            }
        }
        let details = GetMoreInstaller.installedDetails(drive)
        var seen = Set<String>()
        var unique: [GetMoreItem] = []
        for it in items where seen.insert(it.kind + ":" + it.id).inserted {
            let key = it.id.lowercased()
            if let info = details[key] {
                it.installed = true
                if it.kind == "extension" {
                    if !it.sha256.isEmpty, let have = info.sha, have != it.sha256 { it.state = "update" } else { it.state = "installed" }
                } else if it.kind == "game" || it.kind == "app" {
                    if let v = info.version, !v.isEmpty, !it.version.isEmpty, v != it.version { it.state = "update" } else { it.state = "installed" }
                } else {
                    it.state = "installed"
                }
            }
            unique.append(it)
        }
        return unique
    }
}

// MARK: - Minimal ZIP reader (stored and deflate entries)

struct ZipEntry {
    let name: String
    let method: Int
    let compressedSize: Int
    let uncompressedSize: Int
    let localOffset: Int
    let externalAttrs: UInt32
}

final class ZipArchive {
    private let data: Data
    let entries: [ZipEntry]

    init(data: Data) throws {
        self.data = data
        guard data.count >= 22 else { throw GetMoreError("That file is not a zip or .ipg game bundle.") }
        let bytes = [UInt8](data)
        var eocd = -1
        var i = bytes.count - 22
        let lower = max(0, bytes.count - 65557)
        while i >= lower {
            if bytes[i] == 0x50 && bytes[i + 1] == 0x4b && bytes[i + 2] == 0x05 && bytes[i + 3] == 0x06 {
                eocd = i
                break
            }
            i -= 1
        }
        guard eocd >= 0 else { throw GetMoreError("That file is not a zip or .ipg game bundle.") }
        func u16(_ o: Int) -> Int { Int(bytes[o]) | (Int(bytes[o + 1]) << 8) }
        func u32(_ o: Int) -> Int { Int(bytes[o]) | (Int(bytes[o + 1]) << 8) | (Int(bytes[o + 2]) << 16) | (Int(bytes[o + 3]) << 24) }
        let count = u16(eocd + 10)
        var p = u32(eocd + 16)
        guard count <= 4096, p >= 0, p + 46 <= bytes.count else { throw GetMoreError("That file is not a zip or .ipg game bundle.") }
        var list: [ZipEntry] = []
        for _ in 0..<count {
            guard p + 46 <= bytes.count, bytes[p] == 0x50, bytes[p + 1] == 0x4b,
                  bytes[p + 2] == 0x01, bytes[p + 3] == 0x02 else {
                throw GetMoreError("That file is not a zip or .ipg game bundle.")
            }
            let method = u16(p + 10)
            let comp = u32(p + 20)
            let uncomp = u32(p + 24)
            let nameLen = u16(p + 28)
            let extraLen = u16(p + 30)
            let commentLen = u16(p + 32)
            let attrs = UInt32(truncatingIfNeeded: u32(p + 38))
            let local = u32(p + 42)
            guard p + 46 + nameLen <= bytes.count else { throw GetMoreError("That file is not a zip or .ipg game bundle.") }
            let name = String(decoding: bytes[(p + 46)..<(p + 46 + nameLen)], as: UTF8.self)
            list.append(ZipEntry(name: name, method: method, compressedSize: comp,
                                 uncompressedSize: uncomp, localOffset: local, externalAttrs: attrs))
            p += 46 + nameLen + extraLen + commentLen
        }
        self.entries = list
    }

    func data(for entry: ZipEntry) throws -> Data {
        let bytes = [UInt8](data)
        let o = entry.localOffset
        guard o >= 0, o + 30 <= bytes.count, bytes[o] == 0x50, bytes[o + 1] == 0x4b,
              bytes[o + 2] == 0x03, bytes[o + 3] == 0x04 else {
            throw GetMoreError("That file is not a zip or .ipg game bundle.")
        }
        let nameLen = Int(bytes[o + 26]) | (Int(bytes[o + 27]) << 8)
        let extraLen = Int(bytes[o + 28]) | (Int(bytes[o + 29]) << 8)
        let start = o + 30 + nameLen + extraLen
        guard start >= 0, start + entry.compressedSize <= bytes.count else {
            throw GetMoreError("That file is not a zip or .ipg game bundle.")
        }
        let raw = Data(bytes[start..<(start + entry.compressedSize)])
        if entry.method == 0 { return raw }
        guard entry.method == 8 else { throw GetMoreError("That package uses an unsupported compression.") }
        return try Self.inflate(raw, expected: entry.uncompressedSize)
    }

    private static func inflate(_ input: Data, expected: Int) throws -> Data {
        var strm = z_stream()
        let rc = inflateInit2_(&strm, -15, zlibVersion(), Int32(MemoryLayout<z_stream>.size))
        guard rc == Z_OK else { throw GetMoreError("That package could not be unpacked.") }
        defer { inflateEnd(&strm) }
        var output = Data()
        let chunk = 65536
        var buf = [UInt8](repeating: 0, count: chunk)
        var ended = false
        let ok: Bool = input.withUnsafeBytes { (src: UnsafeRawBufferPointer) -> Bool in
            guard let base = src.bindMemory(to: UInt8.self).baseAddress else { return false }
            strm.next_in = UnsafeMutablePointer(mutating: base)
            strm.avail_in = uInt(input.count)
            while true {
                let produced: Int = buf.withUnsafeMutableBytes { dst in
                    strm.next_out = dst.bindMemory(to: UInt8.self).baseAddress
                    strm.avail_out = uInt(chunk)
                    let r = zlib.inflate(&strm, Z_NO_FLUSH)
                    if r == Z_STREAM_END { ended = true }
                    if r != Z_OK && r != Z_STREAM_END { return -1 }
                    return chunk - Int(strm.avail_out)
                }
                if produced < 0 { return false }
                if produced > 0 { output.append(contentsOf: buf[0..<produced]) }
                if output.count > 256 << 20 { return false }
                if ended { break }
                if strm.avail_in == 0 && produced < chunk { break }
            }
            return true
        }
        guard ok else { throw GetMoreError("That package could not be unpacked.") }
        if expected > 0 && output.count != expected { throw GetMoreError("That package is damaged.") }
        return output
    }
}

// MARK: - Apple XML plist parse / clean / write

indirect enum PValue {
    case string(String)
    case bool(Bool)
    case int(Int)
    case data(String)
    case array([PValue])
    case dict([(String, PValue)])
}

final class PlistParser: NSObject, XMLParserDelegate {
    private enum Container {
        case dict([(String, PValue)], String?)
        case array([PValue])
    }
    private var stack: [Container] = []
    private var root: PValue?
    private var text = ""

    static func parse(_ data: Data) -> PValue? {
        let p = PlistParser()
        let parser = XMLParser(data: data)
        parser.delegate = p
        guard parser.parse() else { return nil }
        return p.root
    }

    private func push(_ v: PValue) {
        guard let last = stack.popLast() else { root = v; return }
        switch last {
        case .dict(let pairs, let key):
            stack.append(.dict(pairs + [(key ?? "", v)], nil))
        case .array(let items):
            stack.append(.array(items + [v]))
        }
    }

    func parser(_ parser: XMLParser, didStartElement name: String, namespaceURI: String?,
                qualifiedName qName: String?, attributes: [String: String] = [:]) {
        text = ""
        switch name {
        case "dict": stack.append(.dict([], nil))
        case "array": stack.append(.array([]))
        case "true": push(.bool(true))
        case "false": push(.bool(false))
        default: break
        }
    }

    func parser(_ parser: XMLParser, foundCharacters string: String) { text += string }

    func parser(_ parser: XMLParser, didEndElement name: String, namespaceURI: String?, qualifiedName qName: String?) {
        switch name {
        case "key":
            if let last = stack.popLast(), case .dict(let pairs, _) = last {
                stack.append(.dict(pairs, text.trimmingCharacters(in: .whitespacesAndNewlines)))
            }
        case "string":
            push(.string(text))
        case "integer":
            push(.int(Int(text.trimmingCharacters(in: .whitespacesAndNewlines)) ?? 0))
        case "data":
            push(.data(text))
        case "date":
            push(.string(text))
        case "dict", "array":
            if let last = stack.popLast() {
                switch last {
                case .dict(let pairs, _): push(.dict(pairs))
                case .array(let items): push(.array(items))
                }
            }
        default: break
        }
        text = ""
    }
}

func plistString(_ value: PValue) -> String {
    var out = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n<plist version=\"1.0\">\n"
    func esc(_ s: String) -> String {
        s.replacingOccurrences(of: "&", with: "&amp;").replacingOccurrences(of: "<", with: "&lt;")
            .replacingOccurrences(of: ">", with: "&gt;")
    }
    func emit(_ v: PValue, _ indent: String) {
        switch v {
        case .string(let s): out += "\(indent)<string>\(esc(s))</string>\n"
        case .bool(let b): out += "\(indent)<\(b ? "true" : "false")/>\n"
        case .int(let n): out += "\(indent)<integer>\(n)</integer>\n"
        case .data(let d): out += "\(indent)<data>\(d)</data>\n"
        case .array(let items):
            out += "\(indent)<array>\n"
            for i in items { emit(i, indent + "\t") }
            out += "\(indent)</array>\n"
        case .dict(let pairs):
            out += "\(indent)<dict>\n"
            for (k, v) in pairs {
                out += "\(indent)\t<key>\(esc(k))</key>\n"
                emit(v, indent + "\t")
            }
            out += "\(indent)</dict>\n"
        }
    }
    emit(value, "")
    out += "</plist>\n"
    return out
}

// MARK: - Installer

enum GetMoreInstaller {
    static let maxZip = 128 << 20
    static let maxExpanded = 256 << 20
    static let manifestKeys: Set<String> = [
        "BuildID", "BuildIdentifier", "DRM", "DRMLevel", "Digest", "ExecutablePath", "Files",
        "GUID", "HeapSize", "LaunchingArtwork", "LocalizedNames", "Name", "Path", "PlatformID",
        "PlatformVersion", "Platforms", "Size", "UserDataPath", "Verify", "Version",
    ]
    static let encryptedMessage = "That game is encrypted. Only unencrypted zip and .ipg bundles can be installed from a file."

    struct LocalBundle {
        let kind: String
        let id: String
        let name: String
        let version: String
    }

    static func installedDetails(_ drive: URL) -> [String: (sha: String?, version: String?)] {
        var out: [String: (sha: String?, version: String?)] = [:]
        let fm = FileManager.default
        let extDir = drive.appendingPathComponent("Reprise/Extensions")
        if let files = try? fm.contentsOfDirectory(atPath: extDir.path) {
            for f in files where f.lowercased().hasSuffix(".rvx") {
                let id = String(f.dropLast(4)).lowercased()
                let data = (try? Data(contentsOf: extDir.appendingPathComponent(f))) ?? Data()
                out[id] = (sha256Hex(data), nil)
            }
        }
        for group in ["Games", "Apps"] {
            let dir = drive.appendingPathComponent("Reprise").appendingPathComponent(group)
            guard let dirs = try? fm.contentsOfDirectory(atPath: dir.path) else { continue }
            for d in dirs {
                let manifest = dir.appendingPathComponent(d).appendingPathComponent("Manifest.plist")
                var version: String?
                if let data = try? Data(contentsOf: manifest), let v = PlistParser.parse(data),
                   case .dict(let pairs) = v {
                    for (k, val) in pairs where k == "Version" {
                        if case .string(let s) = val { version = s.trimmingCharacters(in: .whitespacesAndNewlines) }
                    }
                }
                out[d.lowercased()] = (nil, version)
            }
        }
        return out
    }

    static func sha256Hex(_ data: Data) -> String {
        SHA256.hash(data: data).map { String(format: "%02x", $0) }.joined()
    }

    private static func safeMember(_ raw: String) -> Bool {
        let n = raw.replacingOccurrences(of: "\\", with: "/")
        if n.hasPrefix("/") || n.contains(":") { return false }
        for part in n.split(separator: "/", omittingEmptySubsequences: false) {
            if part.isEmpty || part == "." || part == ".." { return false }
            if part.hasSuffix(" ") || part.hasSuffix(".") { return false }
            for ch in part.unicodeScalars {
                if ch.value < 32 || ch.value == 127 || "\\:*?\"<>|".unicodeScalars.contains(ch) { return false }
            }
            let stem = String(part.split(separator: ".", maxSplits: 1, omittingEmptySubsequences: false).first ?? "").uppercased()
            if ["CON", "NUL", "PRN", "AUX"].contains(stem) { return false }
            if stem.count == 4 && (stem.hasPrefix("COM") || stem.hasPrefix("LPT")), let last = stem.last, last.isNumber { return false }
        }
        return true
    }

    private static func validGameId(_ id: String) -> Bool {
        guard let first = id.first, id.count <= 32, first.isLowercase || first.isNumber else { return false }
        return id.allSatisfy { $0.isLowercase || $0.isNumber || $0 == "-" || $0 == "_" }
    }

    private static func dictValue(_ pairs: [(String, PValue)], _ key: String) -> PValue? {
        pairs.first(where: { $0.0 == key })?.1
    }

    private static func dictString(_ pairs: [(String, PValue)], _ key: String) -> String {
        switch dictValue(pairs, key) {
        case .string(let s)?: return s.trimmingCharacters(in: .whitespacesAndNewlines)
        case .int(let n)?: return String(n)
        default: return ""
        }
    }

    private static func manifestName(_ pairs: [(String, PValue)]) -> String {
        for key in ["Name", "name", "CFBundleDisplayName", "CFBundleName"] {
            let v = dictString(pairs, key)
            if !v.isEmpty { return v }
        }
        return ""
    }

    private static func safeIdFrom(_ text: String) -> String {
        let allowed = Set("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._-")
        let s = String(text.map { allowed.contains($0) ? $0 : "_" })
        if s.isEmpty || s == "." || s == ".." || s.count > 48 { return "" }
        return s
    }

    private static func validatedFiles(_ data: Data) throws -> (ZipArchive, [ZipEntry], [String: Int]) {
        guard data.count <= maxZip else { throw GetMoreError("That file is larger than 128 MB.") }
        let archive = try ZipArchive(data: data)
        var files: [String: Int] = [:]
        var seen = Set<String>()
        var expanded = 0
        for e in archive.entries {
            var raw = e.name.replacingOccurrences(of: "\\", with: "/")
            let isDir = raw.hasSuffix("/")
            if isDir { raw.removeLast() }
            if raw.isEmpty { continue }
            if archive.entries.count > 4096 { throw GetMoreError("That file has too many files inside it.") }
            if !safeMember(raw) { throw GetMoreError("That file has an unsafe path inside it.") }
            expanded += e.uncompressedSize
            if expanded > maxExpanded { throw GetMoreError("That file unpacks to more than 256 MB.") }
            let low = raw.lowercased()
            if !seen.insert(low).inserted { throw GetMoreError("That file holds two files with the same name.") }
            let base = low.split(separator: "/").last.map(String.init) ?? low
            if base.hasSuffix(".sinf") || base == "manifest.plist.p7b" { throw GetMoreError(encryptedMessage) }
            if !isDir { files[raw] = e.uncompressedSize }
        }
        return (archive, archive.entries, files)
    }

    /// Check a local zip or .ipg game bundle the way the RepriseOS homebrew
    /// installer accepts a package; returns what it holds.
    static func inspectLocalFile(_ url: URL) throws -> LocalBundle {
        let data = try Data(contentsOf: url)
        return try inspectLocalData(data, filename: url.lastPathComponent)
    }

    /// If an outer zip holds no Manifest.plist and contains exactly one nested
    /// game .zip (ignoring __MACOSX metadata), return that inner zip's bytes.
    static func unwrapNestedZipIfNeeded(_ data: Data) throws -> Data {
        guard data.count <= maxZip else { throw GetMoreError("That file is larger than 128 MB.") }
        let archive = try ZipArchive(data: data)
        var hasManifest = false
        var nested: [ZipEntry] = []
        for e in archive.entries {
            let rel = e.name.replacingOccurrences(of: "\\", with: "/")
            if rel.hasSuffix("/") { continue }
            let parts = rel.split(separator: "/").map(String.init)
            if parts.contains("__MACOSX") { continue }
            let base = (parts.last ?? rel).lowercased()
            if base == "manifest.plist" { hasManifest = true; break }
            if base.hasSuffix(".zip") && safeMember(rel) && e.uncompressedSize <= maxZip {
                nested.append(e)
            }
        }
        if !hasManifest && nested.count == 1 {
            let inner = try archive.data(for: nested[0])
            guard inner.count <= maxZip else { throw GetMoreError("That file is larger than 128 MB.") }
            return inner
        }
        return data
    }

    private static func inspectLocalData(_ data: Data, filename: String) throws -> LocalBundle {
        let payload = try unwrapNestedZipIfNeeded(data)
        let (archive, entries, files) = try validatedFiles(payload)
        let byName = Dictionary(uniqueKeysWithValues: entries.map { ($0.name.replacingOccurrences(of: "\\", with: "/"), $0) })
        // RepriseOS homebrew package: one folder under Reprise/Games or Reprise/Apps.
        var roots = Set<String>()
        var packageShape = true
        for f in files.keys {
            let parts = f.split(separator: "/", omittingEmptySubsequences: false).map(String.init)
            if parts.count < 3 || parts[0] != "Reprise" || !(parts[1] == "Games" || parts[1] == "Apps") {
                packageShape = false
                break
            }
            roots.insert(parts[1] + "/" + parts[2])
        }
        if packageShape, roots.count == 1, let root = roots.first {
            let bits = root.split(separator: "/").map(String.init)
            let group = bits[0], id = bits[1]
            guard validGameId(id) else { throw GetMoreError("That package's name is not a valid game id.") }
            let manifestRel = "Reprise/\(group)/\(id)/Manifest.plist"
            guard let me = byName[manifestRel] else { throw GetMoreError("That package has no Manifest.plist.") }
            let mdata = try archive.data(for: me)
            guard let parsed = PlistParser.parse(mdata), case .dict(let pairs) = parsed else {
                throw GetMoreError("That game's Manifest.plist cannot be read.")
            }
            if case .bool(true)? = dictValue(pairs, "DRM") { throw GetMoreError(encryptedMessage) }
            let guid = dictString(pairs, "GUID")
            let version = dictString(pairs, "Version")
            guard let filesValue = dictValue(pairs, "Files"), case .array(let listed) = filesValue,
                  guid == id, !version.isEmpty else {
                throw GetMoreError("That package does not match its Manifest.plist.")
            }
            let prefix = "Reprise/\(group)/\(id)/"
            var actual: [String: Int] = [:]
            for (f, size) in files where f != manifestRel {
                actual[String(f.dropFirst(prefix.count)).lowercased()] = size
            }
            var want: [String: Int] = [:]
            for l in listed {
                guard case .dict(let fp) = l else { throw GetMoreError("That package does not match its Manifest.plist.") }
                let p = dictString(fp, "Path")
                guard !p.isEmpty, safeMember(p) else { throw GetMoreError("That package does not match its Manifest.plist.") }
                var size = 0
                if case .int(let n)? = dictValue(fp, "Size") { size = n }
                else if case .string(let s)? = dictValue(fp, "Size") { size = Int(s.trimmingCharacters(in: .whitespaces)) ?? 0 }
                want[p.lowercased()] = size
            }
            guard actual == want else { throw GetMoreError("That package does not match its Manifest.plist.") }
            let kind = group == "Games" ? "game" : "app"
            let name = manifestName(pairs)
            return LocalBundle(kind: kind, id: id, name: name.isEmpty ? id : name, version: version)
        }
        // Unencrypted click-wheel bundle: Manifest.plist at the root or in one folder.
        var manifestRel: String?
        for f in files.keys {
            let base = f.split(separator: "/").last.map(String.init) ?? f
            if base.lowercased() == "manifest.plist" {
                if manifestRel == nil || f.count < manifestRel!.count { manifestRel = f }
            }
        }
        guard let manifestRel else { throw GetMoreError("No Manifest.plist found. That file is not a game bundle.") }
        var bundle = ""
        if let slash = manifestRel.lastIndex(of: "/") { bundle = String(manifestRel[..<slash]) }
        if bundle.contains("/") { throw GetMoreError("That file is not a game bundle.") }
        if !bundle.isEmpty {
            for f in files.keys where !f.hasPrefix(bundle + "/") { throw GetMoreError("That file is not a game bundle.") }
        }
        guard let me = byName[manifestRel], let parsed = PlistParser.parse(try archive.data(for: me)),
              case .dict(let pairs) = parsed else {
            throw GetMoreError("That game's Manifest.plist cannot be read.")
        }
        if case .bool(true)? = dictValue(pairs, "DRM") { throw GetMoreError(encryptedMessage) }
        var classic: [(String, PValue)]?
        if let pv = dictValue(pairs, "Platforms"), case .array(let arr) = pv {
            for p in arr {
                if case .dict(let dp) = p, dictString(dp, "PlatformID") == "3" { classic = dp; break }
            }
        } else if dictString(pairs, "PlatformID") == "3" {
            classic = pairs
        }
        var exe = classic.map { dictString($0, "ExecutablePath") } ?? ""
        if exe.isEmpty { exe = dictString(pairs, "ExecutablePath") }
        guard classic != nil, !exe.isEmpty else { throw GetMoreError("That game bundle has no iPod classic executable.") }
        let exeRel = bundle.isEmpty ? exe : bundle + "/" + exe
        guard files[exeRel] != nil else { throw GetMoreError("That game bundle is missing its executable.") }
        var id = safeIdFrom(dictString(pairs, "GUID"))
        if id.isEmpty {
            let stem = (filename as NSString).deletingPathExtension
            id = safeIdFrom(stem)
            if id.isEmpty { id = "game" }
        }
        let name = manifestName(pairs)
        let version = dictString(pairs, "Version")
        return LocalBundle(kind: "clickwheel", id: id, name: name.isEmpty ? filename : name,
                           version: version.isEmpty ? "1.0" : version)
    }

    private static func cleanManifest(_ pairs: [(String, PValue)]) throws -> [(String, PValue)] {
        func keep(_ v: PValue) -> PValue {
            switch v {
            case .dict(let ps):
                var out: [(String, PValue)] = []
                for (k, val) in ps where manifestKeys.contains(k) {
                    if (k == "DRM" || k == "Verify"), case .bool = val {
                        out.append((k, .bool(false)))
                    } else {
                        out.append((k, keep(val)))
                    }
                }
                return .dict(out)
            case .array(let items):
                return .array(items.map { keep($0) })
            default:
                return v
            }
        }
        guard case .dict(let cleaned) = keep(.dict(pairs)) else { return pairs }
        var classic = dictString(cleaned, "PlatformID") == "3"
        if !classic, let pv = dictValue(cleaned, "Platforms"), case .array(let arr) = pv {
            for p in arr {
                if case .dict(let dp) = p, dictString(dp, "PlatformID") == "3" { classic = true; break }
            }
        }
        guard classic else { throw GetMoreError("no iPod classic (platform 3) executable") }
        return cleaned
    }

    private static func writeFile(_ url: URL, _ data: Data) throws {
        let fm = FileManager.default
        try fm.createDirectory(at: url.deletingLastPathComponent(), withIntermediateDirectories: true)
        try data.write(to: url, options: .atomic)
    }

    private static func writeTree(_ archive: ZipArchive, entries: [ZipEntry], to dest: URL,
                                  skip: (String) -> Bool) throws {
        let fm = FileManager.default
        if fm.fileExists(atPath: dest.path) { try fm.removeItem(at: dest) }
        try fm.createDirectory(at: dest, withIntermediateDirectories: true)
        for e in entries {
            let rel = e.name.replacingOccurrences(of: "\\", with: "/")
            if rel.hasSuffix("/") { continue }
            if skip(rel) { continue }
            let target = dest.appendingPathComponent(rel)
            try writeFile(target, try archive.data(for: e))
        }
    }

    private static func writeHomebrew(_ archive: ZipArchive, entries: [ZipEntry], kind: String,
                                      id: String, drive: URL) throws {
        let group = kind == "app" ? "Apps" : "Games"
        let prefix = "Reprise/\(group)/\(id)/"
        let dest = drive.appendingPathComponent("Reprise").appendingPathComponent(group).appendingPathComponent(id)
        let fm = FileManager.default
        if fm.fileExists(atPath: dest.path) { try fm.removeItem(at: dest) }
        try fm.createDirectory(at: dest, withIntermediateDirectories: true)
        for e in entries {
            let rel = e.name.replacingOccurrences(of: "\\", with: "/")
            guard rel.hasPrefix(prefix), !rel.hasSuffix("/") else { continue }
            let inner = String(rel.dropFirst(prefix.count))
            try writeFile(dest.appendingPathComponent(inner), try archive.data(for: e))
        }
    }

    private static func writeClickwheel(_ archive: ZipArchive, entries: [ZipEntry], id: String, drive: URL) throws {
        var manifestRel: String?
        for e in entries where !e.name.hasSuffix("/") {
            let base = e.name.split(separator: "/").last.map(String.init) ?? e.name
            if base.lowercased() == "manifest.plist" {
                if manifestRel == nil || e.name.count < manifestRel!.count { manifestRel = e.name }
            }
        }
        guard let manifestRel else { throw GetMoreError("No Manifest.plist found. That file is not a game bundle.") }
        var bundle = ""
        if let slash = manifestRel.lastIndex(of: "/") { bundle = String(manifestRel[..<slash]) }
        guard let me = entries.first(where: { $0.name == manifestRel }),
              let parsed = PlistParser.parse(try archive.data(for: me)), case .dict(let pairs) = parsed else {
            throw GetMoreError("That game's Manifest.plist cannot be read.")
        }
        let cleaned = try cleanManifest(pairs)
        let dest = drive.appendingPathComponent("Reprise/Games").appendingPathComponent(id)
        let fm = FileManager.default
        if fm.fileExists(atPath: dest.path) { try fm.removeItem(at: dest) }
        try fm.createDirectory(at: dest, withIntermediateDirectories: true)
        let prefix = bundle.isEmpty ? "" : bundle + "/"
        for e in entries {
            let rel = e.name.replacingOccurrences(of: "\\", with: "/")
            if rel.hasSuffix("/") || rel == manifestRel { continue }
            if !prefix.isEmpty && !rel.hasPrefix(prefix) { continue }
            let inner = prefix.isEmpty ? rel : String(rel.dropFirst(prefix.count))
            let base = inner.split(separator: "/").last.map(String.init) ?? inner
            if base.hasSuffix(".sinf") || base == "Manifest.plist.p7b" || base.hasPrefix("._") || base == ".DS_Store" { continue }
            try writeFile(dest.appendingPathComponent(inner), try archive.data(for: e))
        }
        try writeFile(dest.appendingPathComponent("Manifest.plist"), Data(plistString(.dict(cleaned)).utf8))
    }

    private static func download(_ url: String, sha256: String, timeout: TimeInterval = 120,
                                 onProgress: ((VpodInstallProgressSnapshot) -> Void)? = nil) throws -> Data {
        guard let u = URL(string: url) else { throw GetMoreError("No download address.") }
        var req = URLRequest(url: u)
        req.timeoutInterval = timeout
        req.setValue("vPod-iOS/1.0", forHTTPHeaderField: "User-Agent")
        let (fetched, status) = VpodStreamingDownload.fetch(request: req, maxBytes: maxZip,
                                                            timeout: timeout, onProgress: onProgress)
        guard status >= 200, status < 300, let data = fetched else {
            throw GetMoreError("Download failed. Check the network connection.")
        }
        if !sha256.isEmpty && sha256Hex(data) != sha256 { throw GetMoreError("The download does not match its catalog checksum.") }
        return data
    }

    static func install(_ item: GetMoreItem, all: [GetMoreItem], drive: URL,
                        onProgress: ((VpodInstallProgressSnapshot) -> Void)? = nil) throws {
        var seen = Set<String>()
        _ = try? VpodStorage.backupRockboxForks(drive)
        try install(item, all: all, drive: drive, seen: &seen, onProgress: onProgress)
    }

    private static func install(_ item: GetMoreItem, all: [GetMoreItem], drive: URL, seen: inout Set<String>,
                                onProgress: ((VpodInstallProgressSnapshot) -> Void)? = nil) throws {
        guard seen.insert(item.kind + ":" + item.id).inserted else { return }
        let details = installedDetails(drive)
        for need in item.requires {
            if details[need.lowercased()] != nil { continue }
            if let dep = all.first(where: { $0.kind == "extension" && $0.id == need })
                ?? all.first(where: { $0.kind == "game" && $0.id == need })
                ?? all.first(where: { $0.kind == "app" && $0.id == need }) {
                try install(dep, all: all, drive: drive, seen: &seen, onProgress: onProgress)
            } else if need != "homebrew" {
                throw GetMoreError("\(item.name) needs \(need).")
            }
        }
        let data = try download(item.url, sha256: item.sha256, onProgress: onProgress)
        onProgress?(VpodInstallProgressSnapshot(percent: 80, phase: "INSTALLING",
                                                bytesDone: Int64(data.count), bytesTotal: Int64(data.count), etaSeconds: 0))
        try installData(data, kind: item.kind, id: item.id, drive: drive)
        onProgress?(VpodInstallProgressSnapshot(percent: 100, phase: "DONE",
                                                bytesDone: Int64(data.count), bytesTotal: Int64(data.count), etaSeconds: 0))
    }

    static func installLocalFile(_ url: URL, drive: URL) throws -> LocalBundle {
        let data = try Data(contentsOf: url)
        let bundle = try inspectLocalData(data, filename: url.lastPathComponent)
        _ = try? VpodStorage.backupRockboxForks(drive)
        try installData(data, kind: bundle.kind, id: bundle.id, drive: drive)
        return bundle
    }

    private static func installData(_ data: Data, kind: String, id: String, drive: URL) throws {
        if kind == "extension" {
            let ext = drive.appendingPathComponent("Reprise/Extensions")
            try writeFile(ext.appendingPathComponent(id + ".rvx"), data)
            let removed = drive.appendingPathComponent("Reprise/Extensions.removed").appendingPathComponent(id + ".rvx")
            try? FileManager.default.removeItem(at: removed)
            return
        }
        let payload = try unwrapNestedZipIfNeeded(data)
        let (archive, entries, _) = try validatedFiles(payload)
        if kind == "clickwheel" {
            try writeClickwheel(archive, entries: entries, id: id, drive: drive)
        } else {
            try writeHomebrew(archive, entries: entries, kind: kind, id: id, drive: drive)
        }
    }

    static func remove(_ item: GetMoreItem, drive: URL) throws {
        let fm = FileManager.default
        if item.kind == "extension" {
            let src = drive.appendingPathComponent("Reprise/Extensions/\(item.id).rvx")
            let dir = drive.appendingPathComponent("Reprise/Extensions.removed")
            if fm.fileExists(atPath: src.path) {
                try fm.createDirectory(at: dir, withIntermediateDirectories: true)
                let dst = dir.appendingPathComponent("\(item.id).rvx")
                if fm.fileExists(atPath: dst.path) { try fm.removeItem(at: dst) }
                try fm.moveItem(at: src, to: dst)
            }
            return
        }
        let dest = drive.appendingPathComponent("Reprise").appendingPathComponent(item.groupFolder).appendingPathComponent(item.id)
        if fm.fileExists(atPath: dest.path) { try fm.removeItem(at: dest) }
    }
}

// MARK: - UI

final class GetMoreListController: UITableViewController {
    private let items: [GetMoreItem]
    private let kind: String?
    var onPick: ((GetMoreItem) -> Void)?
    var onInstallFile: (() -> Void)?

    init(items: [GetMoreItem], kind: String?) {
        self.items = items
        self.kind = kind
        super.init(style: .insetGrouped)
    }

    required init?(coder: NSCoder) { fatalError() }

    private var rows: [GetMoreItem] {
        guard let kind else { return [] }
        return GetMoreCatalog.rows(items, kind: kind)
    }

    private var showsInstallFile: Bool { kind == "game" }

    override func viewDidLoad() {
        super.viewDidLoad()
        title = GetMoreCatalog.title(kind)
        tableView.register(UITableViewCell.self, forCellReuseIdentifier: "cell")
        if kind == nil {
            navigationItem.rightBarButtonItem = UIBarButtonItem(barButtonSystemItem: .close, target: self, action: #selector(close))
        }
    }

    @objc private func close() { dismiss(animated: true) }

    override func tableView(_ tableView: UITableView, numberOfRowsInSection section: Int) -> Int {
        if kind == nil { return GetMoreCatalog.kinds.count }
        return rows.count + (showsInstallFile ? 1 : 0)
    }

    override func tableView(_ tableView: UITableView, titleForHeaderInSection section: Int) -> String? {
        if kind == nil { return "Choose a catalog group" }
        if rows.isEmpty && !showsInstallFile { return "Nothing in this group yet" }
        if rows.isEmpty && showsInstallFile {
            return "The catalog could not be reached — check the network connection. Install from File… still works."
        }
        return nil
    }

    override func tableView(_ tableView: UITableView, cellForRowAt indexPath: IndexPath) -> UITableViewCell {
        let cell = tableView.dequeueReusableCell(withIdentifier: "cell", for: indexPath)
        var content = cell.defaultContentConfiguration()
        if kind != nil {
            if indexPath.row < rows.count {
                let it = rows[indexPath.row]
                content.text = GetMoreCatalog.storeDisplayName(it.name)
                var detail = it.version
                if it.state == "installed" { detail += "  ·  Installed" }
                else if it.state == "update" { detail += "  ·  Update available" }
                if !it.author.isEmpty { detail += "  ·  \(it.author)" }
                content.secondaryText = detail
                cell.accessoryType = it.state == "installed" || it.state == "update" ? .checkmark : .none
            } else {
                content.text = "Install from File…"
                content.secondaryText = "An unencrypted zip or .ipg game bundle"
                cell.accessoryType = .disclosureIndicator
            }
        } else {
            let (k, title) = GetMoreCatalog.kinds[indexPath.row]
            let n = GetMoreCatalog.rows(items, kind: k).count
            content.text = title
            content.secondaryText = n == 0 && k == "game"
                ? "Catalog unreachable — Install from File… available"
                : "\(n) item\(n == 1 ? "" : "s")"
            cell.accessoryType = .disclosureIndicator
        }
        cell.contentConfiguration = content
        return cell
    }

    override func tableView(_ tableView: UITableView, didSelectRowAt indexPath: IndexPath) {
        tableView.deselectRow(at: indexPath, animated: true)
        if kind == nil {
            let (k, _) = GetMoreCatalog.kinds[indexPath.row]
            let next = GetMoreListController(items: items, kind: k)
            next.onPick = onPick
            next.onInstallFile = onInstallFile
            navigationController?.pushViewController(next, animated: true)
            return
        }
        if indexPath.row < rows.count {
            onPick?(rows[indexPath.row])
        } else if showsInstallFile {
            onInstallFile?()
        }
    }
}

/// Presents the Get More menu, asks before installing, stops the guest, writes
/// the drive, restarts and reports what happened.
final class VpodGetMoreController: NSObject, UIDocumentPickerDelegate {
    private let session: VpodSession
    private let drive: URL
    private let onRestart: () -> Void
    private weak var presenter: UIViewController?
    private weak var host: UIViewController?
    private var catalog: [GetMoreItem] = []
    private var pendingLocal: (item: GetMoreItem, file: URL)?

    init(session: VpodSession, drive: URL, onRestart: @escaping () -> Void) {
        self.session = session
        self.drive = drive
        self.onRestart = onRestart
    }

    func present(from vc: UIViewController) {
        presenter = vc
        let loading = UIAlertController(title: "Get More", message: "Loading the catalog…", preferredStyle: .alert)
        vc.present(loading, animated: true)
        DispatchQueue.global(qos: .userInitiated).async { [weak self] in
            let items = GetMoreCatalog.load(drive: self?.drive ?? URL(fileURLWithPath: "/"))
            DispatchQueue.main.async {
                guard let self else { return }
                loading.dismiss(animated: true) {
                    // Even an unreachable catalog opens the list: Games always
                    // offers Install from File… as the fallback.
                    self.catalog = items
                    let list = GetMoreListController(items: items, kind: nil)
                    list.onPick = { [weak self] item in self?.ask(item, localFile: nil) }
                    list.onInstallFile = { [weak self] in self?.pickFile() }
                    let nav = UINavigationController(rootViewController: list)
                    self.host = nav
                    vc.present(nav, animated: true)
                }
            }
        }
    }

    private func alert(_ title: String, _ text: String) {
        let a = UIAlertController(title: title, message: text, preferredStyle: .alert)
        a.addAction(UIAlertAction(title: "OK", style: .default))
        (host ?? presenter)?.present(a, animated: true)
    }

    private func pickFile() {
        let p = UIDocumentPickerViewController(forOpeningContentTypes: [.data], asCopy: true)
        p.delegate = self
        host?.present(p, animated: true)
    }

    func documentPicker(_ controller: UIDocumentPickerViewController, didPickDocumentsAt urls: [URL]) {
        guard let url = urls.first else { return }
        DispatchQueue.global(qos: .userInitiated).async { [weak self] in
            do {
                let ext = url.pathExtension.isEmpty ? "zip" : url.pathExtension
                let tmp = FileManager.default.temporaryDirectory.appendingPathComponent("vpod-game-\(UUID().uuidString).\(ext)")
                try? FileManager.default.removeItem(at: tmp)
                try FileManager.default.copyItem(at: url, to: tmp)
                let info = try GetMoreInstaller.inspectLocalFile(tmp)
                let item = GetMoreItem(kind: info.kind, id: info.id, name: info.name, version: info.version,
                                       author: "", summary: "", bytes: 0, url: "", sha256: "", requires: [])
                DispatchQueue.main.async { self?.ask(item, localFile: tmp) }
            } catch {
                DispatchQueue.main.async {
                    self?.alert("Could not install \(url.lastPathComponent)", error.localizedDescription)
                }
            }
        }
    }

    private func ask(_ item: GetMoreItem, localFile: URL?) {
        let remove = localFile == nil && item.state == "installed"
        let title = remove ? "Remove \(item.name)?" : "Install \(item.name)?"
        let body = remove ? "vPod will restart after removing it."
                          : "vPod will restart to finish installing it. Your music and settings are kept."
        let confirm = remove ? "Remove & Restart" : "Install & Restart"
        let a = UIAlertController(title: title, message: body, preferredStyle: .alert)
        a.addAction(UIAlertAction(title: confirm, style: .default) { [weak self] _ in
            self?.perform(item, remove: remove, localFile: localFile)
        })
        a.addAction(UIAlertAction(title: "Not Now", style: .cancel) { _ in
            if let localFile { try? FileManager.default.removeItem(at: localFile) }
        })
        (host ?? presenter)?.present(a, animated: true)
    }

    private func perform(_ item: GetMoreItem, remove: Bool, localFile: URL?) {
        session.stopForInstall { [weak self] ok in
            guard let self else { return }
            guard ok else {
                self.alert("Could not install \(item.name)", "The guest is still stopping. Try again in a moment.")
                return
            }
            let drive = self.drive
            let catalog = self.catalog
            let showProgress = !remove && localFile == nil
            let progressAlert = showProgress
                ? UIAlertController(title: "Installing \(item.name)", message: "Starting download…", preferredStyle: .alert)
                : nil
            if let progressAlert { (self.host ?? self.presenter)?.present(progressAlert, animated: true) }
            DispatchQueue.global(qos: .userInitiated).async {
                var failure: String?
                do {
                    if let localFile {
                        _ = try GetMoreInstaller.installLocalFile(localFile, drive: drive)
                        try? FileManager.default.removeItem(at: localFile)
                    } else if remove {
                        try GetMoreInstaller.remove(item, drive: drive)
                    } else {
                        try GetMoreInstaller.install(item, all: catalog, drive: drive) { snap in
                            DispatchQueue.main.async {
                                let detail = snap.detailText
                                progressAlert?.message = detail.isEmpty ? "\(snap.percent)%" : "\(snap.percent)% · \(detail)"
                            }
                        }
                    }
                } catch {
                    failure = error.localizedDescription
                }
                DispatchQueue.main.async {
                    let finish: () -> Void = {
                        self.host?.dismiss(animated: true) {
                            self.onRestart()
                            if let failure {
                                self.alert("Could not \(remove ? "remove" : "install") \(item.name)", failure)
                            } else if remove {
                                self.alert("Removed \(item.name)", "vPod restarted.")
                            } else {
                                self.alert("Installed \(item.name)", "vPod restarted to finish.\n\nYour music and settings are kept.")
                            }
                        }
                    }
                    if let progressAlert {
                        progressAlert.dismiss(animated: false, completion: finish)
                    } else {
                        finish()
                    }
                }
            }
        }
    }
}
