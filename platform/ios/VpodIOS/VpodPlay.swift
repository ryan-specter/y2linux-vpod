// VpodPlay.swift: vPod Play on iOS — a focused game shelf over the same
// RepriseOS guest and play-launcher extension the Mac and web hosts use.
// Games come from Reprise/Games on the drive; metadata is read from each
// installed bundle's Manifest.plist, iTunesMetaData and iTunesArtwork, with
// optional games-metadata.json supplied by the build. Add More shows one
// combined RepriseOS + click-wheel catalog. Store builds allow local game
// files only; online catalog browsing stays off.

#if canImport(UIKit) && os(iOS)
import UIKit
import UniformTypeIdentifiers

struct VpodPlayGame {
    let id: String
    let name: String
    let version: String
    let developer: String
    let released: String
    let summary: String
    let icon: UIImage?
    let splash: UIImage?

    var subtitle: String {
        [version.isEmpty ? "" : "v" + version, developer, released]
            .filter { !$0.isEmpty }.joined(separator: " · ")
    }
}

enum VpodPlayStore {
    /// Store builds present the Doom package as Freedoom (docs/BUNDLING.md).
    static func storeDisplayName(_ name: String) -> String {
        #if VPOD_STORE_BUILD
        return name.caseInsensitiveCompare("Doom") == .orderedSame ? "Freedoom" : name
        #else
        return name
        #endif
    }

    private static let atomKeys: [(String, [String])] = [
        ("name", ["\u{00A9}nam", "desc"]),
        ("artist", ["aART", "\u{00A9}ART"]),
        ("released", ["\u{00A9}day"]),
        ("summary", ["ldes", "desc", "\u{00A9}cmt"]),
    ]

    private static func u32(_ b: [UInt8], _ o: Int) -> Int {
        (Int(b[o]) << 24) | (Int(b[o + 1]) << 16) | (Int(b[o + 2]) << 8) | Int(b[o + 3])
    }

    private static func atoms(_ b: [UInt8], _ start: Int, _ end: Int) -> [(String, Int, Int)] {
        var out: [(String, Int, Int)] = []
        var p = start
        while p + 8 <= end {
            var size = u32(b, p)
            let kind = String(decoding: b[(p + 4)..<(p + 8)], as: UTF8.self)
            if size == 1 {
                guard p + 16 <= end else { break }
                let hi = UInt64(u32(b, p + 8)), lo = UInt64(u32(b, p + 12))
                size = Int((hi << 32) | lo)
            } else if size == 0 {
                size = end - p
            }
            guard size >= 8, p + size <= end else { break }
            out.append((kind, p + 8, p + size))
            p += size
        }
        return out
    }

    /// Fields of an iTunesMetaData MP4: meta > ilst > key > data (UTF-8 type 1).
    static func itunesMetaData(_ data: Data) -> [String: String] {
        let b = [UInt8](data)
        var out: [String: String] = [:]
        for (kind, a, end) in atoms(b, 0, b.count) where kind == "meta" {
            for (kind2, ilst, ilstEnd) in atoms(b, a + 4, end) where kind2 == "ilst" {
                for (key, item, itemEnd) in atoms(b, ilst, ilstEnd) {
                    for (kind3, body, bodyEnd) in atoms(b, item, itemEnd) where kind3 == "data" {
                        guard body + 8 <= bodyEnd else { continue }
                        let payload = b[(body + 8)..<bodyEnd]
                        guard let text = String(bytes: payload, encoding: .utf8)?
                            .trimmingCharacters(in: .whitespacesAndNewlines), !text.isEmpty else { continue }
                        if out[key] == nil { out[key] = text }
                    }
                }
            }
            if !out.isEmpty { break }
        }
        return out
    }

    private static func firstString(_ pairs: [(String, PValue)], _ keys: [String]) -> String {
        for key in keys {
            for (k, value) in pairs where k == key {
                switch value {
                case .string(let s):
                    let t = s.trimmingCharacters(in: .whitespacesAndNewlines)
                    if !t.isEmpty { return t }
                case .int(let n):
                    return String(n)
                default:
                    break
                }
            }
        }
        return ""
    }

    private static func localizedName(_ pairs: [(String, PValue)]) -> String {
        let direct = firstString(pairs, ["Name", "name", "CFBundleDisplayName", "CFBundleName"])
        if !direct.isEmpty { return direct }
        for (k, value) in pairs where k == "LocalizedNames" {
            if case .dict(let names) = value {
                for (_, v) in names {
                    if case .string(let s) = v {
                        let t = s.trimmingCharacters(in: .whitespacesAndNewlines)
                        if !t.isEmpty { return t }
                    }
                }
            }
        }
        return ""
    }

    private static func loadImage(_ path: String) -> UIImage? {
        guard let image = UIImage(contentsOfFile: path) else { return nil }
        return image
    }

    private static func images(in dir: URL) -> (icon: UIImage?, splash: UIImage?) {
        let fm = FileManager.default
        let root = dir.path
        var icon: UIImage?
        for name in ["iTunesArtwork", "iTunesArtwork@2x", "iTunesArtwork@3x"] {
            if let img = loadImage(root + "/" + name) { icon = img; break }
        }
        var splash: UIImage?
        let assets = dir.appendingPathComponent("assets")
        if let files = try? fm.contentsOfDirectory(atPath: assets.path) {
            for f in files.sorted() {
                let low = f.lowercased()
                guard low.hasSuffix(".png") || low.hasSuffix(".jpg") || low.hasSuffix(".jpeg") else { continue }
                if low.contains("splash") || low.contains("launch") {
                    if splash == nil { splash = loadImage(assets.path + "/" + f) }
                } else if icon == nil {
                    icon = loadImage(assets.path + "/" + f)
                }
            }
        }
        if icon == nil { icon = splash }
        if splash == nil { splash = icon }
        return (icon, splash)
    }

    /// Optional metadata bundled with the app from games/clickwheel-games/
    /// metadata.json. Installed bundles carry their own Manifest.plist and
    /// iTunesMetaData; this fills in developer/description where an older
    /// package did not preserve them.
    private static func metadataIndex() -> [String: [String: Any]] {
        let fm = FileManager.default
        let candidates = [
            Bundle.main.bundleURL.appendingPathComponent("firmware/games-metadata.json"),
            Bundle.main.resourceURL?.appendingPathComponent("firmware/games-metadata.json"),
        ].compactMap { $0 }
        for url in candidates where fm.fileExists(atPath: url.path) {
            guard let data = try? Data(contentsOf: url),
                  let root = try? JSONSerialization.jsonObject(with: data) as? [String: Any],
                  let rows = root["games"] as? [[String: Any]] else { continue }
            var out: [String: [String: Any]] = [:]
            for row in rows {
                for key in ["id", "guid", "slug"] {
                    if let s = row[key] as? String, !s.isEmpty { out[s.lowercased()] = row }
                }
                if let file = row["file"] as? String {
                    let stem = (file as NSString).deletingPathExtension.lowercased()
                    out[stem] = row
                }
            }
            if !out.isEmpty { return out }
        }
        return [:]
    }

    /// Remove a game's saved data without touching its bundle or Manifest.plist.
    static func deleteSaves(drive: URL, gameId: String) -> Int {
        guard !gameId.isEmpty, !gameId.contains("/"), !gameId.contains("..") else { return 0 }
        let fm = FileManager.default
        let candidates = [
            drive.appendingPathComponent("Reprise/Data/Games/\(gameId)"),
            drive.appendingPathComponent("Reprise/Games/\(gameId)/Saves"),
            drive.appendingPathComponent("Reprise/Games/\(gameId)/saves"),
        ]
        var removed = 0
        for dir in candidates {
            var isDir: ObjCBool = false
            guard fm.fileExists(atPath: dir.path, isDirectory: &isDir), isDir.boolValue else { continue }
            if let items = try? fm.contentsOfDirectory(atPath: dir.path) {
                for item in items {
                    if (try? fm.removeItem(at: dir.appendingPathComponent(item))) != nil { removed += 1 }
                }
            }
        }
        return removed
    }

    static func loadGames(drive: URL) -> [VpodPlayGame] {
        let fm = FileManager.default
        let root = drive.appendingPathComponent("Reprise/Games")
        guard let dirs = try? fm.contentsOfDirectory(atPath: root.path) else { return [] }
        let rich = metadataIndex()
        var out: [VpodPlayGame] = []
        for folder in dirs {
            let dir = root.appendingPathComponent(folder)
            let info = rich[folder.lowercased()]
            var isDir: ObjCBool = false
            guard fm.fileExists(atPath: dir.path, isDirectory: &isDir), isDir.boolValue else { continue }
            let manifestURL = dir.appendingPathComponent("Manifest.plist")
            guard let data = try? Data(contentsOf: manifestURL),
                  let parsed = PlistParser.parse(data), case .dict(let pairs) = parsed else { continue }
            let meta: [String: String]
            if let raw = try? Data(contentsOf: dir.appendingPathComponent("iTunesMetaData")) {
                meta = itunesMetaData(raw)
            } else {
                meta = [:]
            }
            let manifestName = localizedName(pairs)
            let metaName = meta["\u{00A9}nam"] ?? ""
            let name = !metaName.isEmpty ? metaName : (manifestName.isEmpty ? folder : manifestName)
            let version = firstString(pairs, ["Version", "CFBundleShortVersionString"])
            var developer = meta["aART"] ?? meta["\u{00A9}ART"]
                ?? firstString(pairs, ["Developer", "Publisher", "Author", "Company"])
            if developer.isEmpty {
                developer = (info?["developer"] as? String) ?? (info?["publisher"] as? String) ?? ""
            }
            var released = String((meta["\u{00A9}day"] ?? firstString(pairs, ["ReleaseDate", "Released"]))
                .prefix(10))
            if released.isEmpty { released = String(((info?["released"] as? String) ?? "").prefix(10)) }
            var summary = meta["ldes"] ?? meta["desc"] ?? meta["\u{00A9}cmt"]
                ?? firstString(pairs, ["Description", "Summary", "Subtitle"])
            if summary.isEmpty { summary = (info?["description"] as? String) ?? "" }
            let media = images(in: dir)
            let displayName = VpodPlayStore.storeDisplayName(name == folder && version.isEmpty ? folder : name)
            out.append(VpodPlayGame(id: folder, name: displayName.isEmpty ? folder : displayName,
                                    version: version, developer: developer, released: released,
                                    summary: summary, icon: media.icon, splash: media.splash))
        }
        return out.sorted { $0.name.localizedCaseInsensitiveCompare($1.name) == .orderedAscending }
    }

    private static let lastGameKey = "vpod.play.lastGame"

    static var lastGameId: String {
        get { UserDefaults.standard.string(forKey: lastGameKey) ?? "" }
        set { UserDefaults.standard.set(newValue, forKey: lastGameKey) }
    }

    /// Seed the usb-debug extension settings so Play builds boot with USB debug
    /// enabled (exact 6-byte binary records, never NUL-truncated strings).
    static func seedUsbDebug(drive: URL) {
        let fm = FileManager.default
        let dir = drive.appendingPathComponent("Reprise/Data/Extensions/usb-debug/.settings", isDirectory: true)
        try? fm.createDirectory(at: dir, withIntermediateDirectories: true)
        let onBytes = Data([0x01, 0x04, 0x01, 0x00, 0x00, 0x00])
        let offBytes = Data([0x01, 0x04, 0x00, 0x00, 0x00, 0x00])
        try? onBytes.write(to: dir.appendingPathComponent("0003"), options: .atomic)
        try? offBytes.write(to: dir.appendingPathComponent("0002"), options: .atomic)
    }

    /// Install the play-launcher RVX (when bundled) and stage the one-shot
    /// launch request the extension reads at boot. The guest must be stopped.
    static func stageLaunch(drive: URL, bundle: URL, gameId: String) throws {
        let id = gameId.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !id.isEmpty, !id.contains("/"), !id.contains("\\"), id != ".", id != ".." else {
            throw GetMoreError("That game id is not valid.")
        }
        let fm = FileManager.default
        let extDir = drive.appendingPathComponent("Reprise/Extensions")
        try fm.createDirectory(at: extDir, withIntermediateDirectories: true)
        let candidates = [
            bundle.appendingPathComponent("firmware/play-launcher.rvx"),
            Bundle.main.bundleURL.appendingPathComponent("firmware/play-launcher.rvx"),
        ]
        for src in candidates where fm.fileExists(atPath: src.path) {
            let dst = extDir.appendingPathComponent("play-launcher.rvx")
            if let old = try? Data(contentsOf: dst), let new = try? Data(contentsOf: src), old == new { break }
            try? fm.removeItem(at: dst)
            try fm.copyItem(at: src, to: dst)
            try? fm.removeItem(at: drive.appendingPathComponent("Reprise/Extensions.removed/play-launcher.rvx"))
            break
        }
        guard fm.fileExists(atPath: extDir.appendingPathComponent("play-launcher.rvx").path) else {
            throw GetMoreError("The Play Launcher extension is missing from this build.")
        }
        let reqDir = drive.appendingPathComponent("Reprise/Data/Extensions/play-launcher")
        try fm.createDirectory(at: reqDir, withIntermediateDirectories: true)
        try (id + "\n").write(to: reqDir.appendingPathComponent("request"), atomically: true, encoding: .utf8)
        seedUsbDebug(drive: drive)
        lastGameId = id
    }
}

// MARK: - vPod Play shelf

final class VpodPlayController: UITableViewController, UIDocumentPickerDelegate {
    private let session: VpodSession
    private let onRestart: () -> Void
    private var games: [VpodPlayGame] = []

    init(session: VpodSession, onRestart: @escaping () -> Void) {
        self.session = session
        self.onRestart = onRestart
        super.init(style: .insetGrouped)
    }
    required init?(coder: NSCoder) { fatalError() }

    private var storeBuild: Bool {
        #if VPOD_STORE_BUILD
        return true
        #else
        return false
        #endif
    }

    /// App Store vPod Play: RepriseOS is the hidden default guest, the
    /// RepriseOS homebrew catalog is on (install/update in-app), and
    /// click-wheel games come only from a user file.
    private var storePlayBuild: Bool {
        #if VPOD_PLAY && VPOD_STORE_BUILD
        return true
        #else
        return false
        #endif
    }

    override func viewDidLoad() {
        super.viewDidLoad()
        title = "vPod Play"
        tableView.register(UITableViewCell.self, forCellReuseIdentifier: "play-cell")
        navigationItem.rightBarButtonItem = UIBarButtonItem(barButtonSystemItem: .close, target: self, action: #selector(close))
        navigationItem.leftBarButtonItem = UIBarButtonItem(barButtonSystemItem: .add, target: self, action: #selector(addTapped))
        navigationItem.leftBarButtonItem?.accessibilityLabel = storeBuild ? "Install Game from File" : "Add More Games"
    }

    override func viewWillAppear(_ animated: Bool) {
        super.viewWillAppear(animated)
        reload()
    }

    private func reload() {
        games = VpodPlayStore.loadGames(drive: session.drive)
        tableView.reloadData()
    }

    @objc private func close() { dismiss(animated: true) }

    @objc private func addTapped() {
        if storePlayBuild { openCatalog() } else if storeBuild { pickLocalGame() } else { openCatalog() }
    }

    override func numberOfSections(in tableView: UITableView) -> Int { 2 }

    override func tableView(_ tableView: UITableView, numberOfRowsInSection section: Int) -> Int {
        if section == 0 { return max(games.count, 1) }
        if storePlayBuild { return 2 }
        return storeBuild ? 1 : 2
    }

    override func tableView(_ tableView: UITableView, titleForHeaderInSection section: Int) -> String? {
        section == 0 ? "Installed Games" : "Add Games"
    }

    override func tableView(_ tableView: UITableView, titleForFooterInSection section: Int) -> String? {
        if section == 0 && games.isEmpty {
            if storePlayBuild {
                return "Install an unencrypted game zip or .ipg file, or add a RepriseOS homebrew game below."
            }
            return storeBuild
                ? "Install an unencrypted game zip or .ipg file to start."
                : "Add a game below, or import a local zip or .ipg file."
        }
        return nil
    }

    override func tableView(_ tableView: UITableView, cellForRowAt indexPath: IndexPath) -> UITableViewCell {
        let cell = tableView.dequeueReusableCell(withIdentifier: "play-cell", for: indexPath)
        var content = cell.defaultContentConfiguration()
        if indexPath.section == 0 {
            guard !games.isEmpty else {
                content.text = "No games yet"
                content.secondaryText = "Games you install appear here with their artwork, developer and version."
                content.image = UIImage(systemName: "gamecontroller")
                cell.contentConfiguration = content
                cell.accessoryType = .none
                cell.selectionStyle = .none
                return cell
            }
            let game = games[indexPath.row]
            content.text = VpodPlayStore.storeDisplayName(game.name)
            content.secondaryText = game.subtitle + (game.summary.isEmpty ? "" : "\n" + game.summary)
            content.secondaryTextProperties.numberOfLines = 3
            if let icon = game.icon {
                content.image = icon
                content.imageProperties.maximumSize = CGSize(width: 58, height: 58)
                content.imageProperties.cornerRadius = 10
                content.imageProperties.reservedLayoutSize = CGSize(width: 58, height: 58)
            } else {
                content.image = UIImage(systemName: "gamecontroller.fill")
            }
            cell.accessoryType = .disclosureIndicator
            cell.selectionStyle = .default
            cell.accessibilityLabel = [game.name, game.developer, game.version].filter { !$0.isEmpty }.joined(separator: ", ")
        } else {
            if indexPath.row == 0 {
                content.text = "Install Game from File…"
                content.secondaryText = "An unencrypted zip or .ipg game bundle"
                content.image = UIImage(systemName: "folder.badge.plus")
            } else if storePlayBuild {
                content.text = "Homebrew Games…"
                content.secondaryText = "RepriseOS homebrew catalog — install and update in-app"
                content.image = UIImage(systemName: "square.grid.2x2")
            } else {
                content.text = "Add More Games…"
                content.secondaryText = "RepriseOS homebrew and click-wheel games in one catalog"
                content.image = UIImage(systemName: "square.grid.2x2")
            }
            cell.accessoryType = .disclosureIndicator
            cell.selectionStyle = .default
            cell.accessibilityLabel = content.text
        }
        cell.contentConfiguration = content
        return cell
    }

    override func tableView(_ tableView: UITableView, didSelectRowAt indexPath: IndexPath) {
        tableView.deselectRow(at: indexPath, animated: true)
        if indexPath.section == 0 {
            guard !games.isEmpty else { return }
            launch(games[indexPath.row])
        } else if indexPath.row == 0 {
            pickLocalGame()
        } else {
            openCatalog()
        }
    }

    override func tableView(_ tableView: UITableView,
                            trailingSwipeActionsConfigurationForRowAt indexPath: IndexPath) -> UISwipeActionsConfiguration? {
        guard indexPath.section == 0, !games.isEmpty else { return nil }
        let game = games[indexPath.row]
        let del = UIContextualAction(style: .destructive, title: "Delete Saves") { [weak self] _, _, done in
            guard let self else { done(false); return }
            let a = UIAlertController(title: "Delete saves for \(VpodPlayStore.storeDisplayName(game.name))?",
                                      message: "The game stays installed. Only its saved data is removed.",
                                      preferredStyle: .alert)
            a.addAction(UIAlertAction(title: "Delete Saves", style: .destructive) { [weak self] _ in
                guard let self else { done(false); return }
                let n = VpodPlayStore.deleteSaves(drive: self.session.drive, gameId: game.id)
                self.alert(n > 0 ? "Saves deleted" : "No saves found",
                           n > 0 ? "Removed \(n) saved item\(n == 1 ? "" : "s")." : "This game has no saved data yet.")
                done(true)
            })
            a.addAction(UIAlertAction(title: "Cancel", style: .cancel) { _ in done(false) })
            self.present(a, animated: true)
        }
        return UISwipeActionsConfiguration(actions: [del])
    }

    private func launch(_ game: VpodPlayGame) {
        guard session.firmware("reprise.bin") != nil else {
            alert("RepriseOS is not installed", "vPod Play launches games through RepriseOS. Add reprise.bin in Developer > Install Firmware Files.")
            return
        }
        do {
            try VpodPlayStore.stageLaunch(drive: session.drive, bundle: Bundle.main.bundleURL, gameId: game.id)
        } catch {
            alert("Could not start \(game.name)", error.localizedDescription)
            return
        }
        finishAndBoot()
    }

    private func finishAndBoot() {
        let go = { [weak self] in
            guard let self else { return }
            self.dismiss(animated: true) { self.onRestart() }
        }
        if session.running {
            session.stopForInstall { [weak self] ok in
                DispatchQueue.main.async {
                    if ok { go() } else { self?.alert("Could not start the game", "The guest is still stopping. Try again in a moment.") }
                }
            }
        } else {
            go()
        }
    }

    private func openCatalog() {
        let c = VpodPlayCatalogController(session: session) { [weak self] in self?.finishAndBoot() }
        navigationController?.pushViewController(c, animated: true)
    }

    private func pickLocalGame() {
        let p = UIDocumentPickerViewController(forOpeningContentTypes: [.data], asCopy: true)
        p.delegate = self
        present(p, animated: true)
    }

    func documentPicker(_ controller: UIDocumentPickerViewController, didPickDocumentsAt urls: [URL]) {
        guard let url = urls.first else { return }
        DispatchQueue.global(qos: .userInitiated).async {
            do {
                let info = try GetMoreInstaller.inspectLocalFile(url)
                DispatchQueue.main.async { [weak self] in
                    self?.askLocal(url: url, info: info)
                }
            } catch {
                DispatchQueue.main.async { [weak self] in
                    self?.alert("Could not install \(url.lastPathComponent)", error.localizedDescription)
                }
            }
        }
    }

    private func askLocal(url: URL, info: GetMoreInstaller.LocalBundle) {
        let a = UIAlertController(title: "Install \(info.name)?",
                                  message: "vPod will restart and launch the game through RepriseOS. Your music and settings are kept.",
                                  preferredStyle: .alert)
        a.addAction(UIAlertAction(title: "Install & Play", style: .default) { [weak self] _ in
            self?.installLocal(url: url, info: info)
        })
        a.addAction(UIAlertAction(title: "Not Now", style: .cancel))
        present(a, animated: true)
    }

    private func installLocal(url: URL, info: GetMoreInstaller.LocalBundle) {
        guard session.firmware("reprise.bin") != nil else {
            alert("RepriseOS is not installed", "Add reprise.bin in Developer > Install Firmware Files before launching games.")
            return
        }
        let run = { [weak self] in
            guard let self else { return }
            DispatchQueue.global(qos: .userInitiated).async {
                var failure: String?
                do {
                    _ = try GetMoreInstaller.installLocalFile(url, drive: self.session.drive)
                    try VpodPlayStore.stageLaunch(drive: self.session.drive, bundle: Bundle.main.bundleURL, gameId: info.id)
                } catch { failure = error.localizedDescription }
                DispatchQueue.main.async {
                    if let failure {
                        self.alert("Could not install \(info.name)", failure)
                        self.reload()
                    } else {
                        self.finishAndBoot()
                    }
                }
            }
        }
        if session.running {
            session.stopForInstall { ok in
                DispatchQueue.main.async {
                    if ok { run() } else { self.alert("Could not install \(info.name)", "The guest is still stopping. Try again in a moment.") }
                }
            }
        } else { run() }
    }

    private func alert(_ title: String, _ text: String) {
        let a = UIAlertController(title: title, message: text, preferredStyle: .alert)
        a.addAction(UIAlertAction(title: "OK", style: .default))
        (navigationController ?? self).present(a, animated: true)
    }
}

// MARK: - Combined RepriseOS + click-wheel game catalog

final class VpodPlayCatalogController: UITableViewController, UIDocumentPickerDelegate {
    private let session: VpodSession
    private let onLaunch: () -> Void
    private var items: [GetMoreItem] = []
    private var loading = true

    init(session: VpodSession, onLaunch: @escaping () -> Void) {
        self.session = session
        self.onLaunch = onLaunch
        super.init(style: .insetGrouped)
    }
    required init?(coder: NSCoder) { fatalError() }

    private var storePlayBuild: Bool {
        #if VPOD_PLAY && VPOD_STORE_BUILD
        return true
        #else
        return false
        #endif
    }

    override func viewDidLoad() {
        super.viewDidLoad()
        title = "Add Games"
        tableView.register(UITableViewCell.self, forCellReuseIdentifier: "catalog-cell")
        DispatchQueue.global(qos: .userInitiated).async { [weak self] in
            let loaded = GetMoreCatalog.load(drive: self?.session.drive ?? URL(fileURLWithPath: "/"))
            DispatchQueue.main.async {
                guard let self else { return }
                let allowed = self.storePlayBuild
                    ? loaded.filter { $0.kind == "game" && $0.requires.contains("homebrew") }
                    : loaded.filter { $0.kind == "clickwheel" || $0.kind == "game" }
                self.items = allowed
                    .sorted { $0.name.localizedCaseInsensitiveCompare($1.name) == .orderedAscending }
                self.loading = false
                self.tableView.reloadData()
            }
        }
    }

    override func numberOfSections(in tableView: UITableView) -> Int { 2 }

    override func tableView(_ tableView: UITableView, numberOfRowsInSection section: Int) -> Int {
        if section == 0 { return loading ? 1 : max(items.count, 1) }
        return 1
    }

    override func tableView(_ tableView: UITableView, titleForHeaderInSection section: Int) -> String? {
        section == 0 ? (storePlayBuild ? "RepriseOS Homebrew Games" : "Click-wheel and RepriseOS Games") : nil
    }

    override func tableView(_ tableView: UITableView, cellForRowAt indexPath: IndexPath) -> UITableViewCell {
        let cell = tableView.dequeueReusableCell(withIdentifier: "catalog-cell", for: indexPath)
        var content = cell.defaultContentConfiguration()
        if indexPath.section == 0 {
            if loading {
                content.text = "Loading catalog…"
                cell.selectionStyle = .none
            } else if items.isEmpty {
                content.text = "The catalog is empty"
                content.secondaryText = "Check the network connection, or install a local game file below."
                cell.selectionStyle = .none
            } else {
                let it = items[indexPath.row]
                content.text = VpodPlayStore.storeDisplayName(it.name)
                var lines = [it.version.isEmpty ? "" : it.version, it.author].filter { !$0.isEmpty }.joined(separator: " · ")
                if it.state == "installed" { lines += (lines.isEmpty ? "" : "\n") + "Installed" }
                else if it.state == "update" { lines += (lines.isEmpty ? "" : "\n") + "Update available" }
                if !it.summary.isEmpty { lines += (lines.isEmpty ? "" : "\n") + it.summary }
                content.secondaryText = lines
                content.secondaryTextProperties.numberOfLines = 3
                content.image = UIImage(systemName: it.kind == "clickwheel" ? "gamecontroller.fill" : "square.grid.2x2")
                cell.accessoryType = it.state == "installed" || it.state == "update" ? .checkmark : .disclosureIndicator
                cell.selectionStyle = .default
                cell.accessibilityLabel = [it.name, it.author, it.version].filter { !$0.isEmpty }.joined(separator: ", ")
            }
        } else {
            content.text = "Install Game from File…"
            content.secondaryText = "An unencrypted zip or .ipg game bundle"
            content.image = UIImage(systemName: "folder.badge.plus")
            cell.accessoryType = .disclosureIndicator
            cell.selectionStyle = .default
        }
        cell.contentConfiguration = content
        return cell
    }

    override func tableView(_ tableView: UITableView, didSelectRowAt indexPath: IndexPath) {
        tableView.deselectRow(at: indexPath, animated: true)
        if indexPath.section == 1 { pickLocalGame(); return }
        guard !loading, !items.isEmpty else { return }
        let item = items[indexPath.row]
        if item.state == "installed" { launch(gameId: item.id); return }
        let a = UIAlertController(title: "Install \(VpodPlayStore.storeDisplayName(item.name))?",
                                  message: "vPod will download, verify and install it, then launch the game through RepriseOS. Your music and settings are kept.",
                                  preferredStyle: .alert)
        a.addAction(UIAlertAction(title: "Install & Play", style: .default) { [weak self] _ in self?.install(item) })
        a.addAction(UIAlertAction(title: "Not Now", style: .cancel))
        present(a, animated: true)
    }

    private func install(_ item: GetMoreItem) {
        let name = VpodPlayStore.storeDisplayName(item.name)
        let run = { [weak self] in
            guard let self else { return }
            let all = self.items
            let progress = UIAlertController(title: "Installing \(name)", message: "Starting download…", preferredStyle: .alert)
            self.present(progress, animated: true)
            DispatchQueue.global(qos: .userInitiated).async {
                var failure: String?
                do {
                    try GetMoreInstaller.install(item, all: all, drive: self.session.drive) { snap in
                        DispatchQueue.main.async {
                            let detail = snap.detailText
                            progress.message = detail.isEmpty ? "\(snap.percent)%" : "\(snap.percent)% · \(detail)"
                        }
                    }
                    try VpodPlayStore.stageLaunch(drive: self.session.drive, bundle: Bundle.main.bundleURL, gameId: item.id)
                } catch { failure = error.localizedDescription }
                DispatchQueue.main.async {
                    progress.dismiss(animated: true) {
                        if let failure {
                            self.alert("Could not install \(name)", failure)
                            self.tableView.reloadData()
                        } else {
                            self.onLaunch()
                        }
                    }
                }
            }
        }
        if session.running {
            session.stopForInstall { ok in
                DispatchQueue.main.async {
                    if ok { run() } else { self.alert("Could not install \(name)", "The guest is still stopping. Try again in a moment.") }
                }
            }
        } else { run() }
    }

    private func launch(gameId: String) {
        do {
            try VpodPlayStore.stageLaunch(drive: session.drive, bundle: Bundle.main.bundleURL, gameId: gameId)
            onLaunch()
        } catch {
            alert("Could not start the game", error.localizedDescription)
        }
    }

    private func pickLocalGame() {
        let p = UIDocumentPickerViewController(forOpeningContentTypes: [.data], asCopy: true)
        p.delegate = self
        present(p, animated: true)
    }

    func documentPicker(_ controller: UIDocumentPickerViewController, didPickDocumentsAt urls: [URL]) {
        guard let url = urls.first else { return }
        DispatchQueue.global(qos: .userInitiated).async {
            do {
                let info = try GetMoreInstaller.inspectLocalFile(url)
                DispatchQueue.main.async { [weak self] in
                    let a = UIAlertController(title: "Install \(info.name)?",
                                              message: "vPod will install it and launch the game through RepriseOS.",
                                              preferredStyle: .alert)
                    a.addAction(UIAlertAction(title: "Install & Play", style: .default) { [weak self] _ in
                        self?.installLocal(url: url, info: info)
                    })
                    a.addAction(UIAlertAction(title: "Not Now", style: .cancel))
                    self?.present(a, animated: true)
                }
            } catch {
                DispatchQueue.main.async { [weak self] in self?.alert("Could not install \(url.lastPathComponent)", error.localizedDescription) }
            }
        }
    }

    private func installLocal(url: URL, info: GetMoreInstaller.LocalBundle) {
        let run = { [weak self] in
            guard let self else { return }
            DispatchQueue.global(qos: .userInitiated).async {
                var failure: String?
                do {
                    _ = try GetMoreInstaller.installLocalFile(url, drive: self.session.drive)
                    try VpodPlayStore.stageLaunch(drive: self.session.drive, bundle: Bundle.main.bundleURL, gameId: info.id)
                } catch { failure = error.localizedDescription }
                DispatchQueue.main.async {
                    if let failure { self.alert("Could not install \(info.name)", failure) }
                    else { self.onLaunch() }
                }
            }
        }
        if session.running {
            session.stopForInstall { ok in
                DispatchQueue.main.async {
                    if ok { run() } else { self.alert("Could not install \(info.name)", "The guest is still stopping. Try again in a moment.") }
                }
            }
        } else { run() }
    }

    private func alert(_ title: String, _ text: String) {
        let a = UIAlertController(title: title, message: text, preferredStyle: .alert)
        a.addAction(UIAlertAction(title: "OK", style: .default))
        (navigationController ?? self).present(a, animated: true)
    }
}

#endif
